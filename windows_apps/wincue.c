/*
 * wincue.c - a CD image in .bin/.cue form as an ISO for wincd (the Wine Cellar's CD drives). The cue sheet
 * names one or more BINARY files and their tracks; wincue takes the first data track and writes its user
 * data as an ISO of 2048-byte sectors, which wincd loop-mounts. Modes: MODE1/2352 (user data at byte 16
 * of a 2352-byte sector), MODE2/2352 (XA form 1: byte 24), MODE1/2048 and MODE2/2048 (already an ISO).
 * A FILE name is looked up beside the cue, case-insensitively when the exact name is missing: cue sheets
 * made on Windows often name X.BIN for a file x.bin.
 *   wincue <cue> <out.iso>    write the data track to <out.iso> (through <out.iso>.part, then rename)
 *   wincue --data-file <cue>  if the data track is a 2048-byte-sector file that starts at its first byte,
 *                             print its path (wincd mounts it as it is, nothing to copy), exit 0; exit 3
 *                             when it must be cooked; exit 1 on an error
 *   wincue --key <cue>        print "<path> <size> <mtime>" of the data track's file (the cache key input)
 */
#define _FILE_OFFSET_BITS 64
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define MAXTRACKS 99
#define BATCH 64

struct track {
    char file[4096]; /* resolved path of the track's file */
    int is_data;
    int secsize;     /* 2352 or 2048 */
    int offset;      /* user data offset in a sector */
    long long start; /* INDEX 01 in frames from the file's start */
    long long end;   /* first frame after the track in its file; -1 until known */
    int have_start;
};

/* copy "<a><sep><b>" into dst, 0 when it fits. */
static int join(char *dst, size_t n, const char *a, const char *sep, const char *b)
{
    size_t la = strlen(a), ls = strlen(sep), lb = strlen(b);
    if (la + ls + lb + 1 > n)
        return -1;
    memcpy(dst, a, la);
    memcpy(dst + la, sep, ls);
    memcpy(dst + la + ls, b, lb + 1);
    return 0;
}

static int fail(const char *fmt, const char *a)
{
    fprintf(stderr, "wincue: ");
    fprintf(stderr, fmt, a);
    fputc('\n', stderr);
    return 1;
}

/* resolve <dir>/<name>: the exact name, else a case-insensitive match in dir. */
static int resolve(const char *dir, const char *name, char *out, size_t n)
{
    DIR *d;
    struct dirent *e;
    struct stat st;
    char base[4096];
    const char *slash;

    /* a cue made on Windows may carry a backslash path */
    snprintf(base, sizeof base, "%s", name);
    for (char *p = base; *p; p++)
        if (*p == '\\')
            *p = '/';
    slash = strrchr(base, '/');
    name = slash ? slash + 1 : base;

    if (join(out, n, dir, "/", name))
        return -1;
    if (stat(out, &st) == 0 && S_ISREG(st.st_mode))
        return 0;
    d = opendir(dir);
    if (!d)
        return -1;
    while ((e = readdir(d)) != NULL) {
        if (strcasecmp(e->d_name, name) == 0) {
            if (join(out, n, dir, "/", e->d_name))
                break;
            closedir(d);
            return stat(out, &st) == 0 && S_ISREG(st.st_mode) ? 0 : -1;
        }
    }
    closedir(d);
    return -1;
}

static long long frames(const char *s)
{
    int m, sec, f;
    if (sscanf(s, "%d:%d:%d", &m, &sec, &f) != 3)
        return -1;
    return ((long long)m * 60 + sec) * 75 + f;
}

/* first word of a line, then the rest after blanks; a quoted rest loses its quotes. */
static int parse_cue(const char *cue, struct track *t, int *nt)
{
    FILE *f = fopen(cue, "r");
    char line[8192], dir[4096], curfile[4096] = "";
    int cur = -1, havefile = 0;
    char *slash;

    if (!f)
        return fail("cannot open %s", cue);
    snprintf(dir, sizeof dir, "%s", cue);
    slash = strrchr(dir, '/');
    if (slash)
        *slash = 0;
    else
        strcpy(dir, ".");
    *nt = 0;
    while (fgets(line, sizeof line, f)) {
        char *p = line, *w, *rest;
        size_t l = strlen(line);
        while (l && (line[l - 1] == '\n' || line[l - 1] == '\r' || line[l - 1] == ' '))
            line[--l] = 0;
        if ((unsigned char)p[0] == 0xEF && (unsigned char)p[1] == 0xBB && (unsigned char)p[2] == 0xBF)
            p += 3;
        while (*p == ' ' || *p == '\t')
            p++;
        w = p;
        while (*p && *p != ' ' && *p != '\t')
            p++;
        if (*p)
            *p++ = 0;
        while (*p == ' ' || *p == '\t')
            p++;
        rest = p;
        if (strcasecmp(w, "FILE") == 0) {
            char name[4096];
            if (*rest == '"') {
                char *q = strchr(rest + 1, '"');
                if (!q)
                    { fclose(f); return fail("bad FILE line in %s", cue); }
                *q = 0;
                snprintf(name, sizeof name, "%s", rest + 1);
            } else {
                char *q = rest + strcspn(rest, " \t");
                *q = 0;
                if (join(name, sizeof name, rest, "", ""))
                    { fclose(f); return fail("FILE name too long in %s", cue); }
            }
            if (resolve(dir, name, curfile, sizeof curfile) != 0) {
                fclose(f);
                return fail("no file %s beside the cue", name);
            }
            havefile = 1;
        } else if (strcasecmp(w, "TRACK") == 0) {
            char num[32], mode[32];
            if (!havefile || *nt >= MAXTRACKS || sscanf(rest, "%31s %31s", num, mode) != 2) {
                fclose(f);
                return fail("bad TRACK line in %s", cue);
            }
            cur = (*nt)++;
            memset(&t[cur], 0, sizeof t[cur]);
            snprintf(t[cur].file, sizeof t[cur].file, "%s", curfile);
            t[cur].end = -1;
            if (strcasecmp(mode, "MODE1/2352") == 0) {
                t[cur].is_data = 1; t[cur].secsize = 2352; t[cur].offset = 16;
            } else if (strcasecmp(mode, "MODE2/2352") == 0) {
                t[cur].is_data = 1; t[cur].secsize = 2352; t[cur].offset = 24;
            } else if (strcasecmp(mode, "MODE1/2048") == 0 || strcasecmp(mode, "MODE2/2048") == 0) {
                t[cur].is_data = 1; t[cur].secsize = 2048; t[cur].offset = 0;
            } else {
                t[cur].secsize = 2352; /* AUDIO and the rest */
            }
        } else if (strcasecmp(w, "INDEX") == 0 && cur >= 0) {
            int idx;
            char tm[32];
            if (sscanf(rest, "%d %31s", &idx, tm) == 2 && idx == 1) {
                t[cur].start = frames(tm);
                t[cur].have_start = t[cur].start >= 0;
            }
        }
    }
    fclose(f);
    return 0;
}

/* the first data track, its end in its file (the next track of the same file, else the file's end). */
static int find_data(const char *cue, struct track *t, int *nt, struct track **out, long long *size)
{
    struct stat st;
    int i, d = -1;

    if (parse_cue(cue, t, nt))
        return 1;
    for (i = 0; i < *nt; i++)
        if (t[i].is_data) {
            d = i;
            break;
        }
    if (d < 0)
        return fail("no data track in %s", cue);
    if (!t[d].have_start)
        return fail("no INDEX 01 for the data track in %s", cue);
    if (stat(t[d].file, &st) != 0)
        return fail("cannot stat %s", t[d].file);
    if (st.st_size % t[d].secsize != 0)
        return fail("size of %s is not a multiple of the sector size", t[d].file);
    t[d].end = st.st_size / t[d].secsize;
    for (i = d + 1; i < *nt; i++)
        if (strcmp(t[i].file, t[d].file) == 0 && t[i].have_start) {
            /* a following track's INDEX 01 is in 2352-byte frames of the same file */
            long long e = t[i].start;
            if (e < t[d].end && e > t[d].start)
                t[d].end = e;
            break;
        }
    if (t[d].start >= t[d].end)
        return fail("empty data track in %s", cue);
    *out = &t[d];
    *size = st.st_size;
    return 0;
}

int main(int argc, char **argv)
{
    static struct track tr[MAXTRACKS];
    struct track *d = NULL;
    long long size, n;
    int nt = 0, mode = 0;
    const char *cue, *outp = NULL;
    char part[4200];
    unsigned char *buf;
    FILE *in, *out;

    if (argc == 3 && strcmp(argv[1], "--data-file") == 0) {
        mode = 1; cue = argv[2];
    } else if (argc == 3 && strcmp(argv[1], "--key") == 0) {
        mode = 2; cue = argv[2];
    } else if (argc == 3 && argv[1][0] != '-') {
        cue = argv[1]; outp = argv[2];
    } else {
        fprintf(stderr, "usage: wincue <cue> <out.iso> | --data-file <cue> | --key <cue>\n");
        return 2;
    }
    if (find_data(cue, tr, &nt, &d, &size))
        return 1;
    if (mode == 1) {
        if (d->secsize == 2048 && d->start == 0) {
            printf("%s\n", d->file);
            return 0;
        }
        return 3;
    }
    if (mode == 2) {
        struct stat st;
        stat(d->file, &st);
        printf("%s %lld %lld\n", d->file, (long long)st.st_size, (long long)st.st_mtime);
        return 0;
    }
    buf = malloc((size_t)d->secsize * BATCH);
    in = fopen(d->file, "rb");
    if (!buf || !in)
        return fail("cannot read %s", d->file);
    snprintf(part, sizeof part, "%s.part", outp);
    out = fopen(part, "wb");
    if (!out)
        return fail("cannot write %s", part);
    if (fseeko(in, (off_t)(d->start * d->secsize), SEEK_SET) != 0)
        return fail("cannot seek in %s", d->file);
    for (n = d->end - d->start; n > 0;) {
        size_t want = n < BATCH ? (size_t)n : BATCH, i;
        if (fread(buf, d->secsize, want, in) != want) {
            fclose(out); unlink(part);
            return fail("short read of %s", d->file);
        }
        for (i = 0; i < want; i++)
            if (fwrite(buf + i * d->secsize + d->offset, 2048, 1, out) != 1) {
                fclose(out); unlink(part);
                return fail("cannot write %s", part);
            }
        n -= (long long)want;
    }
    fclose(in);
    if (fclose(out) != 0 || rename(part, outp) != 0) {
        unlink(part);
        return fail("cannot finish %s", outp);
    }
    return 0;
}
