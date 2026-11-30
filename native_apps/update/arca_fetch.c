/*
 * arca_fetch <url> <out> [min-free-MB]   download an https URL to a file (redirects followed,
 * bounded, https only; see common/http_fetch.h). Exit: 0 ok, else 10 minus the HTTP_FETCH_*
 * code (network 11, refused 12, no space 13, http status 14, io 15); 2 on usage.
 * One line on stderr says why.
 */
#include "http_fetch.h"
#include <stdio.h>
#include <stdlib.h>

int main(int argc, char **argv)
{
    if (argc < 3 || argc > 4) { fprintf(stderr, "usage: arca_fetch <https-url> <out-file> [min-free-MB]\n"); return 2; }
    long long margin = (argc == 4 ? atoll(argv[3]) : 64) * 1024 * 1024;
    char err[256] = "";
    int rc = http_fetch_file(argv[1], argv[2], margin, 20 * 60 * 1000, err, sizeof err);
    if (rc != 0) { fprintf(stderr, "arca_fetch: %s\n", err); return 10 - rc; }
    return 0;
}
