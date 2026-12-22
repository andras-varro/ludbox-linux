#include "unpack_hint.h"

#include <string.h>
#include <strings.h>

int unpack_hint(const char *exts, const char *name)
{
    if (!exts || !name) return 0;
    const char *dot = strrchr(name, '.');
    if (!dot || !dot[1]) return 0;
    const char *ext = dot + 1;
    size_t dl = strlen(ext);
    int archive = (dl == 3 && (!strncasecmp(ext, "zip", 3) || !strncasecmp(ext, "rar", 3))) || (dl == 2 && !strncasecmp(ext, "7z", 2));
    if (!archive) return 0;
    for (const char *p = exts; *p; ) {
        size_t n = strcspn(p, ",");
        if (n == dl && !strncasecmp(p, ext, n)) return 0;   /* the system lists it: playable */
        p += n;
        if (*p) p++;
    }
    return 1;
}
