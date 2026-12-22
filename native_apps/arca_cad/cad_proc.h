/* cad_proc.h: which processes the Ctrl+Alt+Del screen freezes and which Enter closes.  Reads a /proc tree given as a
 * parameter, so a host test points it at a fixture; the choices themselves are pure functions of the list. */
#ifndef CAD_PROC_H
#define CAD_PROC_H
#include <sys/types.h>

#define CAD_MAX_PROCS 1024
#define CAD_LAUNCHER_EXE "/opt/arca/app_launcher"
#define CAD_UID_NONE ((long)-1)

typedef struct { int pid, ppid; long uid; char state; char comm[32]; char exe[256]; } CadProc;

/* Read root/<pid>/status (Name, State, PPid, real Uid) and the root/<pid>/exe link.  Returns the count (<= max). */
int cad_proc_list(const char *root, CadProc *out, int max);

/* The freeze set: every process of user_uid or wine_uid (CAD_UID_NONE: no such user) and every "Xorg", never self
 * and never another uid-0 process.  Already-stopped ones are included (Esc resumes them too).  Returns the count. */
int cad_freeze_set(const CadProc *p, int n, long user_uid, long wine_uid, int self, int *pids, int max);
int cad_has_comm(const CadProc *p, int n, const char *comm);

typedef enum { CAD_TARGET_TREE = 0, CAD_TARGET_USER } CadTargetMode;
/* What Enter closes.  The launcher is the process with exe CAD_LAUNCHER_EXE owned by user_uid.  With children:
 * its whole descendant tree, any uid (CAD_TARGET_TREE).  Without children, or no launcher: every process of user_uid
 * (CAD_TARGET_USER; the respawn loop restarts the boot target).  *main_pid is the process the screen names
 * (the launcher's first child; else the launcher; else the oldest user process whose parent is not the user's), 0 if none. */
int cad_enter_targets(const CadProc *p, int n, long user_uid, int self, CadTargetMode *mode, int *main_pid, int *pids, int max);

/* The name= of the manifest in appdir (*.app) whose exec= first word equals exe; else the basename of exe.  out gets it. */
void cad_app_name(const char *appdir, const char *exe, char *out, int len);
#endif
