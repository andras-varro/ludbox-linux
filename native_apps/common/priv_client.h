/* priv_client.h - the unprivileged side of the setuid helper /opt/games/arca_priv. */
#ifndef ARCA_PRIV_CLIENT_H
#define ARCA_PRIV_CLIENT_H
#include <stddef.h>

/* Runs `arca_priv argv[0] argv[1] ...` (NULL-terminated verb words).  `in` (may be NULL) goes to its
 * stdin; `password` (may be NULL) on fd 3, never argv.  stdout is captured into out (NUL-terminated,
 * truncated at out_cap-1).  Returns the helper's exit code 0..3, or -1 when it could not be run. */
int priv_run(const char *const argv[], const void *in, size_t in_len, const char *password, char *out, size_t out_cap);
/* Like priv_run, but the helper gets in_fd as stdin and out_fd as stdout (either -1 = /dev/null), so a stream of
 * any size passes without being held in memory.  The fds stay open and owned by the caller.  Returns 0..3 or -1. */
int priv_run_fds(const char *const argv[], int in_fd, int out_fd, const char *password);
/* The helper's stderr text from the last priv_run (one short line, "" when none): how a caller tells "no admin
 * password set" and "locked" from "wrong password", which all exit 2. */
const char *priv_client_last_error(void);
/* Makes config_set_system_writer() run `setting-set key value` through priv_run.  Safe to call twice. */
void priv_client_register(void);
/* Test seam: another helper path (host tests only). */
/* The helper binary this client runs, for a caller that must give it a session of its own (bt_ctl keeps
 * bluetoothctl running under it with pipes it owns, which priv_run cannot do). */
const char *priv_client_helper_path(void);
void priv_client_set_helper_path(const char *path);
#endif
