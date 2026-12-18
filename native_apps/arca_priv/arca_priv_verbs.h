/* arca_priv_verbs.h — the whole command whitelist of the setuid helper, as a pure function.
 *
 * The helper (arca_priv.c) runs as root on behalf of the unprivileged app user, so everything it
 * will do is decided here from argv alone: a fixed verb table, each verb mapped to a fixed argv of
 * an absolute path, with no shell anywhere and every caller-supplied word validated by pattern.
 * Nothing in a manifest is trusted: `launch <stem>` maps the stem through the table below, never
 * through the manifest's exec= line.
 * `launch control_panel [<page>]` and `launch control_panel apps --grid DIR LIST` take the page
 * and grid words from fixed tables, never as free strings.
 *
 * Kept free of I/O so the host test can feed it hostile argv and check every refusal.
 */
#ifndef ARCA_PRIV_VERBS_H
#define ARCA_PRIV_VERBS_H

#include <stddef.h>

#define PRIV_MAX_ARGS 6
#define PRIV_PATH_LEN 256

typedef enum {
    PRIV_REFUSE = 0,       /* unknown verb, wrong arity or a word that failed validation */
    PRIV_CONSOLE_GRAPHICS, /* in-process KDSETMODE KD_GRAPHICS on /dev/tty0; no exec */
    PRIV_EXEC,             /* execv(argv[0], argv) */
    PRIV_LAUNCH            /* execv of a root app; the caller checks the file's ownership first */
} PrivKind;

typedef struct {
    PrivKind kind;
    char path[PRIV_PATH_LEN];                 /* what is exec'd (PRIV_EXEC, PRIV_LAUNCH) */
    const char *argv[PRIV_MAX_ARGS + 1];      /* NULL-terminated; argv[0] is path */
} PrivPlan;

/* Fill *out from the helper's own argc/argv (argv[0] is the helper).  Returns 0 and sets
 * out->kind on success; returns -1 with out->kind == PRIV_REFUSE on any refusal. */
int priv_plan(int argc, char *const argv[], PrivPlan *out);

/* The stem rule shared by every launch target: 1..64 of [A-Za-z0-9_-], not starting with '-'. */
int priv_stem_ok(const char *s);

#endif
