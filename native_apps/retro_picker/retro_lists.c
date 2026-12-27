/* retro_lists — see retro_lists.h. */
#include "retro_lists.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void rl_free(RlList *l) { free(l->e); l->e = NULL; l->n = l->cap = 0; }

static int rl_reserve(RlList *l, int n)
{
    if (n <= l->cap) return 0;
    int cap = l->cap ? l->cap * 2 : 16;
    while (cap < n) cap *= 2;
    RlEntry *e = realloc(l->e, (size_t)cap * sizeof *e);
    if (!e) return -1;
    l->e = e;
    l->cap = cap;
    return 0;
}

/* Copies only a field that fits: a cut path would name another file. */
static int fits(const char *s, size_t max) { return s[0] && strlen(s) < max; }

int rl_load(RlList *l, const char *path)
{
    l->n = 0;
    FILE *f = fopen(path, "r");
    if (!f) return 0;
    char line[RL_SYS_MAX + RL_FILE_MAX + 8];
    while (fgets(line, sizeof line, f)) {
        size_t len = strlen(line);
        if (len && line[len - 1] != '\n' && !feof(f)) {     /* over-long line: skip the rest of it */
            int c;
            while ((c = fgetc(f)) != EOF && c != '\n') {}
            continue;
        }
        line[strcspn(line, "\r\n")] = 0;
        char *tab = strchr(line, '\t');
        if (!tab) continue;
        *tab = 0;
        const char *sys = line, *file = tab + 1;
        if (!fits(sys, RL_SYS_MAX) || !fits(file, RL_FILE_MAX)) continue;
        if (rl_find(l, sys, file) >= 0) continue;            /* a hand-edited duplicate counts once */
        if (rl_reserve(l, l->n + 1) < 0) break;
        memcpy(l->e[l->n].sys, sys, strlen(sys) + 1);        /* fits() above: both fields are known to fit */
        memcpy(l->e[l->n].file, file, strlen(file) + 1);
        l->n++;
    }
    fclose(f);
    return l->n;
}

int rl_save(const RlList *l, const char *path)
{
    char tmp[RL_FILE_MAX + 8];
    if (snprintf(tmp, sizeof tmp, "%s.tmp", path) >= (int)sizeof tmp) return -1;
    FILE *f = fopen(tmp, "w");
    if (!f) return -1;
    int ok = 1;
    for (int i = 0; i < l->n; i++)
        if (fprintf(f, "%s\t%s\n", l->e[i].sys, l->e[i].file) < 0) ok = 0;
    if (fclose(f) != 0) ok = 0;
    if (!ok || rename(tmp, path) != 0) { remove(tmp); return -1; }
    return 0;
}

int rl_find(const RlList *l, const char *sys, const char *file)
{
    for (int i = 0; i < l->n; i++)
        if (!strcmp(l->e[i].sys, sys) && !strcmp(l->e[i].file, file)) return i;
    return -1;
}

void rl_remove(RlList *l, int i)
{
    if (i < 0 || i >= l->n) return;
    memmove(l->e + i, l->e + i + 1, (size_t)(l->n - i - 1) * sizeof *l->e);
    l->n--;
}

void rl_clear(RlList *l)
{
    l->n = 0;
}

int rl_toggle(RlList *l, const char *sys, const char *file)
{
    int i = rl_find(l, sys, file);
    if (i >= 0) { rl_remove(l, i); return 0; }
    if (!fits(sys, RL_SYS_MAX) || !fits(file, RL_FILE_MAX) || rl_reserve(l, l->n + 1) < 0) return -1;
    snprintf(l->e[l->n].sys, RL_SYS_MAX, "%s", sys);
    snprintf(l->e[l->n].file, RL_FILE_MAX, "%s", file);
    l->n++;
    return 1;
}

int rl_push_front(RlList *l, const char *sys, const char *file, int max)
{
    if (!fits(sys, RL_SYS_MAX) || !fits(file, RL_FILE_MAX)) return -1;
    int i = rl_find(l, sys, file);
    if (i >= 0) rl_remove(l, i);
    if (rl_reserve(l, l->n + 1) < 0) return -1;
    memmove(l->e + 1, l->e, (size_t)l->n * sizeof *l->e);
    snprintf(l->e[0].sys, RL_SYS_MAX, "%s", sys);
    snprintf(l->e[0].file, RL_FILE_MAX, "%s", file);
    l->n++;
    if (max > 0 && l->n > max) l->n = max;
    return 0;
}

/* ── search filter ──────────────────────────────────────────────────────── */

int rl_title_match(const char *title, const char *query)
{
    if (!query || !query[0]) return 1;
    if (!title) return 0;
    for (; *title; title++) {
        const char *t = title, *q = query;
        while (*q && *t && tolower((unsigned char)*t) == tolower((unsigned char)*q)) { t++; q++; }
        if (!*q) return 1;
    }
    return 0;
}

int rl_visible(const RlList *hidden, const char *sys, const char *file, int hidden_view)
{
    return (rl_find(hidden, sys, file) >= 0) == (hidden_view != 0);
}
