/*
 * arca_fetch --size <url>   print the byte size the final resource announces (after the redirects; the body is not read), exit as below.
 * arca_fetch <url> <out> [min-free-MB [urls-file]]   download an https URL to a file (redirects
 * followed, bounded, https only; see common/http_fetch.h). With urls-file, every URL requested (the start
 * URL, then each redirect) is written there, one per line, on success: arca-update reads the release tag out of a hop.
 * Exit: 0 ok, else 10 minus the HTTP_FETCH_*
 * code (network 11, refused 12, no space 13, http status 14, io 15); 2 on usage.
 * One line on stderr says why.
 * Env ARCA_FETCH_PROGRESS=<file>: the byte progress "<got> <total>" is kept there while the body streams (http_fetch_set_progress_file).
 */
#include "http_fetch.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int main(int argc, char **argv)
{
    if (argc == 3 && strcmp(argv[1], "--size") == 0) {
        char err[256] = "";
        long long sz = 0;
        int rc = http_fetch_size(argv[2], 60 * 1000, err, sizeof err, &sz);
        if (rc != 0) { fprintf(stderr, "arca_fetch: %s\n", err); return 10 - rc; }
        printf("%lld\n", sz);
        return 0;
    }
    if (argc < 3 || argc > 5) { fprintf(stderr, "usage: arca_fetch <https-url> <out-file> [min-free-MB [urls-file]]\n"); return 2; }
    const char *prog = getenv("ARCA_FETCH_PROGRESS");
    if (prog && *prog) http_fetch_set_progress_file(prog);
    long long margin = (argc >= 4 ? atoll(argv[3]) : 64) * 1024 * 1024;
    char err[256] = "", fin[1200] = "";
    int rc = http_fetch_file_ex(argv[1], argv[2], margin, 20 * 60 * 1000, err, sizeof err, fin, sizeof fin);
    if (rc != 0) { fprintf(stderr, "arca_fetch: %s\n", err); return 10 - rc; }
    if (argc == 5) {
        FILE *f = fopen(argv[4], "w");
        if (f) { fputs(fin, f); fclose(f); }   /* already one URL per line */
    }
    return 0;
}
