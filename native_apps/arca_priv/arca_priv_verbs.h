/* arca_priv_verbs.h - the whole command whitelist of the setuid helper, as a pure function.
 *
 * The helper (arca_priv.c) runs as root on behalf of the unprivileged app user, so everything it
 * will do is decided here from argv alone: a fixed verb table, each verb mapped to a class (who may
 * ask), a fixed absolute exec path or an in-process action, and every caller-supplied word
 * validated by pattern.  No shell anywhere.  Nothing in a manifest is trusted.
 * Kept free of I/O so the host test can feed it hostile argv and check every refusal.
 */
#ifndef ARCA_PRIV_VERBS_H
#define ARCA_PRIV_VERBS_H

#include <stddef.h>

#define PRIV_MAX_ARGS 12
#define PRIV_PATH_LEN 256
#define PRIV_STDIN_CAP 65536   /* one stdin frame, larger is refused */
#define PRIV_STREAM_MARGIN (64L * 1024 * 1024)   /* restore-system: free space always left on the destination; the stream limit is (free - this) / 2 */
#define PRIV_CALIB_CAP 4096   /* calib-save: the whole body, more is refused */

/* The Wine account of the default user.  Per-user Wine accounts later follow a name pattern; this is the
 * default user's.  uid, gid, home and groups come from the passwd and group files. */
#define ARCA_WINE_USER "wine"
/* The Wine Cellar lab: root-owned system code, the chroot tree at <lab>/root, the one launch entry. */
#define ARCA_WINE_LAB "/home/root/winlab"
#define PRIV_WINE_CMD_LEN 4096   /* wine-exec: the one command string may be longer than an ordinary word */

typedef enum { PRIV_OPEN = 0, PRIV_ADMIN, PRIV_DEBUG, PRIV_LAUNCH_CLASS, PRIV_ROOT_ONLY } PrivClass;

typedef enum {
    PRIV_REFUSE = 0,       /* unknown verb, wrong arity or a word that failed validation */
    PRIV_EXEC,             /* execve(path, argv) */
    PRIV_LAUNCH,           /* wine-launch: exec of a generated entry; the caller checks ownership first */
    PRIV_CONSOLE_GRAPHICS, /* in-process KDSETMODE KD_GRAPHICS on /dev/tty0 */
    PRIV_SETTING_SET,      /* a[0]=key a[1]=value (setting-set and remote-tap-enable) */
    PRIV_USERS_PASSWD,     /* a[0]="root" or "user"; a[1]="either": the current password may be the default user's own (not the image default); passwords on fd 3 */
    PRIV_WIFI_CTL,         /* a[0]=interface; one wpa_supplicant command on stdin */
    PRIV_WIFI_EVENTS,      /* a[0]=interface; relays wpa_supplicant unsolicited events to stdout until it is closed */
    PRIV_KILL_FOREGROUND,  /* SIGTERM then SIGKILL every process of the default user */
    PRIV_LED,              /* a[0]=0..100 */
    PRIV_ADMIN_MODE_SET,   /* a[0]="on"|"off" */
    PRIV_UPDATE_KEEP,      /* argv is arca-update keep; the helper adds --bootloader=yes|no from the install record */
    PRIV_UPDATE_APPLY,     /* a[0]=yes|no|none: written to the record first, then argv (start --backup-done ...) is exec'd */
    PRIV_SSH_APPLY,        /* a[0]=off|key|password, a[1]=prohibit-password|yes|keep */
    PRIV_SSH_KEY_ADD,      /* stdin = one authorized_keys line */
    PRIV_SSH_KEY_CLEAR,
    PRIV_TIME_SET,         /* a[0]=validated stamp "YYYY-MM-DD HH:MM[:SS]" */
    PRIV_TIMEZONE_SET,     /* a[0]=Area/City, shape-checked; the helper checks the zone file exists */
    PRIV_USB_REBIND,
    PRIV_BOOT_TARGET_SET,  /* a[0]=stem, checked against /opt/arca/apps/<stem>.app by the helper */
    PRIV_BOOT_TARGET_LAUNCHER, /* no arguments: default-app = the launcher, so a session that ends returns to it */
    PRIV_RESTORE_SYSTEM,   /* argv = arca-backup restore-system-stream <ids...>; the caller's stdin is relayed to it, bounded by the destination's free space (arca_priv.c stream_limit) */
    PRIV_BACKUP_SYSTEM,    /* argv = arca-backup export-system-stream <ids...>; its stdout (a tar) is the caller's stdout */
    PRIV_MIRROR_PASSWORD,  /* stdin = the password, one line, at most 64 characters */
    PRIV_USERS_STATUS,     /* prints one line: root, user, admin mode and first-boot state; no hashes */
    PRIV_CALIB_SAVE,       /* stdin = /etc/touch_calibration.conf (at most PRIV_CALIB_CAP, line 1 numeric); the old file is kept as .bakN */
    PRIV_WINE_EXEC,        /* root callers only: a[0]=rootdir, a[1]=command; drop to the Wine account, chroot, sh -c */
    PRIV_WINE_BOTTLE,      /* argv = arca-winlab bottle <op> ...; run as the Wine account, no chroot */
    PRIV_WINE_ADD,         /* argv = <lab>/winadd.sh size|add [--file-only] <exe> [<name>], as root; a[0]=exe, realpath-checked */
    PRIV_UPDATE_NOTICE_ACK, /* unlinks the one-shot revert notice under the update-trial directory (absent is fine) */
    PRIV_CD_MOUNT,         /* a[0]=a disc image (.iso/.udf/.bin, absolute): loop-mounted read-only, nosuid nodev, on /media/cd0 */
    PRIV_CD_UMOUNT,        /* no arguments: unmounts /media/cd0 */
    PRIV_FILE_WRITE,       /* a[0]=an absolute path of an existing regular file; stdin = its new content (at most PRIV_STDIN_CAP); atomic replace keeping owner and mode; admin class */
    PRIV_AUTH_CHECK        /* no action: succeeds only when the root password on fd 3 is right (a[1]="either": or the default user's own, never the image default); admin-mode and the first-boot state never stand in for it */
} PrivKind;

typedef struct {
    PrivKind kind;
    PrivClass cls;
    int needs_stdin;                          /* the helper reads one capped frame from stdin */
    char path[PRIV_PATH_LEN];                 /* what is exec'd (PRIV_EXEC, PRIV_LAUNCH, PRIV_UPDATE_*) */
    const char *argv[PRIV_MAX_ARGS + 1];      /* NULL-terminated; argv[0] is path */
    int no_setsid;                            /* bt-session, terminal-root, terminal-login: the caller's tty stays the controlling terminal */
    const char *a[2];                         /* validated words for the in-process kinds (point into the caller's argv) */
} PrivPlan;

/* Fill *out from the helper's own argc/argv (argv[0] is the helper).  Returns 0, or -1 with
 * out->kind == PRIV_REFUSE on any refusal. */
int priv_plan(int argc, char *const argv[], PrivPlan *out);

/* The stem rule shared by every launch target: 1..64 of [A-Za-z0-9_-], not starting with '-'. */
int priv_stem_ok(const char *s);
/* --from: /media/usb<N>[/safe components], no "..", the helper additionally realpath-checks it. */
int priv_from_ok(const char *s);
/* One wpa_supplicant control command (no trailing newline): the whitelist of verbs.md. */
int priv_wpa_cmd_ok(const char *cmd);
/* A value for a system config key: 1 when key is whitelisted and value matches its pattern. */
int priv_setting_ok(const char *key, const char *value);
/* wine-add: an absolute .exe path, no "." or ".." component, no control character; the helper realpath-checks it. */
int priv_wine_exe_ok(const char *s);
/* wine-add: a program name, 1..64 printable characters, no "/", not starting with "-" or ".". */
int priv_wine_name_ok(const char *s);
/* wine-bottle: a bottle name, 1..32 of [A-Za-z0-9 _-], not starting with "-" or a space, not ending in a space (arca-winlab valid_name). */
int priv_bottle_name_ok(const char *s);
/* cd-mount: an absolute path, no control character, no "." or ".." component, a stem before an .iso, .udf or .bin extension. */
int priv_cd_image_ok(const char *s);
/* wine-add ls: an absolute directory path, no "." or ".." component, no control character; the helper realpath-checks it. */
int priv_wine_dir_ok(const char *s);
/* file-write: an absolute path, 2..PRIV_PATH_LEN-1 characters, no "." or ".." or empty component, no control character, no trailing slash, not under /proc, /sys or /dev. */
int priv_file_write_path_ok(const char *s);

#endif
