/* See cpu_hold.h. */
#include "cpu_hold.h"

#include <dirent.h>
#include <stdio.h>
#include <string.h>

#define CH_MAX_POLICY 16
#define CH_GOV_LEN    32

static char root[256] = CPU_HOLD_ROOT;
static int  held;
static int  nsaved;
static char saved_dir[CH_MAX_POLICY][64];
static char saved_gov[CH_MAX_POLICY][CH_GOV_LEN];

static int read_node(const char *dir, const char *node, char *out, size_t cap)
{
    char path[400];
    snprintf(path, sizeof path, "%s/%s/%s", root, dir, node);
    FILE *f = fopen(path, "r");
    if (!f) return -1;
    if (!fgets(out, (int)cap, f)) { fclose(f); return -1; }
    fclose(f);
    out[strcspn(out, "\r\n")] = 0;
    return out[0] ? 0 : -1;
}

static int write_gov(const char *dir, const char *gov)
{
    char path[400];
    snprintf(path, sizeof path, "%s/%s/scaling_governor", root, dir);
    FILE *f = fopen(path, "w");
    if (!f) return -1;
    int rc = fputs(gov, f) < 0 ? -1 : 0;
    if (fclose(f) != 0) rc = -1;
    return rc;
}

/* Calls fn for every policy* directory name under root. */
static void each_policy(void (*fn)(const char *dir))
{
    DIR *d = opendir(root);
    if (!d) return;
    struct dirent *e;
    while ((e = readdir(d)) != NULL)
        if (!strncmp(e->d_name, "policy", 6) && strlen(e->d_name) < sizeof saved_dir[0]) fn(e->d_name);
    closedir(d);
}

static void save_and_pin(const char *dir)
{
    char gov[CH_GOV_LEN];
    if (nsaved >= CH_MAX_POLICY || read_node(dir, "scaling_governor", gov, sizeof gov) != 0) return;
    snprintf(saved_dir[nsaved], sizeof saved_dir[0], "%s", dir);
    snprintf(saved_gov[nsaved], CH_GOV_LEN, "%s", gov);
    nsaved++;
    if (strcmp(gov, "performance") != 0) write_gov(dir, "performance");
}

static void reset_one(const char *dir)
{
    char gov[CH_GOV_LEN], avail[256];
    if (read_node(dir, "scaling_governor", gov, sizeof gov) != 0 || strcmp(gov, "performance") != 0) return;
    if (read_node(dir, "scaling_available_governors", avail, sizeof avail) != 0) return;
    /* whole word match: "ondemand" sits between spaces or at either end */
    for (const char *p = avail; (p = strstr(p, "ondemand")) != NULL; p++) {
        int before = p == avail || p[-1] == ' ', after = p[8] == 0 || p[8] == ' ';
        if (before && after) { write_gov(dir, "ondemand"); return; }
    }
}

void cpu_hold_max(void)
{
    if (held) return;
    nsaved = 0;
    each_policy(save_and_pin);
    held = nsaved > 0;
}

void cpu_hold_release(void)
{
    if (!held) return;
    for (int i = 0; i < nsaved; i++) write_gov(saved_dir[i], saved_gov[i]);
    held = 0; nsaved = 0;
}

void cpu_hold_reset(void)
{
    each_policy(reset_one);
}

int cpu_hold_active(void) { return held; }

void cpu_hold_set_root(const char *dir)
{
    snprintf(root, sizeof root, "%s", dir ? dir : CPU_HOLD_ROOT);
    held = 0; nsaved = 0;
}
