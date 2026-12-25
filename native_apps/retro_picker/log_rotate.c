/* See log_rotate.h. */
#include "log_rotate.h"

#include <errno.h>
#include <stdio.h>
#include <string.h>

int log_rotate(const char *log_path)
{
    char old[300];
    if (snprintf(old, sizeof old, "%s.1", log_path) >= (int)sizeof old) return -1;
    if (rename(log_path, old) == 0) return 0;
    return errno == ENOENT ? 0 : -1;
}
