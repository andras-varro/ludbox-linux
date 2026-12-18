#ifndef ARCA_PRIV_PATH_H
#define ARCA_PRIV_PATH_H

/* The setuid-root helper an unprivileged app calls for the few things that
 * need root (launching a root-only app, power, the update commands).  Its verbs
 * take fixed arguments and no shell: `launch <stem>`, `power off|reboot`,
 * `update status`, `update keep [--bootloader=yes|no]`.  The one place the
 * path is written. */
#define ARCA_PRIV_PATH "/opt/games/arca_priv"

#endif
