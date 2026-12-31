/* Archive unpack as child processes, screen-free: shared by Files and the Retro picker.
 * Two background steps polled once a frame: the member list is read and checked (fm_archive_list_safe), then the
 * extraction runs into a folder created here.  A .gz is one file with no list.  Children lead their own process
 * group so a .tgz pipe stops as a whole.  Host test: tests/fm_unpack_test.c. */
#ifndef FM_UNPACK_H
#define FM_UNPACK_H

#include <stdint.h>
#include <sys/types.h>
#include "fm_core.h"

typedef enum { FMU_RUN, FMU_DONE, FMU_FAIL } FmuState;

typedef struct FmUnpack {
    int phase;                       /* 1 listing, 2 extracting */
    pid_t pid;
    int fd;                          /* read end of the listing pipe */
    char *out; size_t len, cap;
    FmArcKind kind;
    char src[FM_PATH_MAX], dest[FM_PATH_MAX], arc_name[FM_NAME_MAX];
    char count_parent[FM_PATH_MAX], count_name[FM_NAME_MAX];
    uint32_t count_ms;
    int count_init;
    int count;                       /* files seen so far (non-.gz, about once a second) */
    long long bytes_total;           /* uncompressed bytes in the listing (0: unknown, a .gz or an all-empty archive) */
    int entries_total;               /* non-folder members in the listing */
    int pct;                         /* -1 unknown, else 0..99 while extracting (never backwards); see fmu_percent */
    char err[200];                   /* the sentence, on FMU_FAIL or a failed start */
} FmUnpack;

/* dest: full path of the NEW folder (must not exist; made here, 0755).  Returns 0, or -1 with u->err set. */
int fmu_start(FmUnpack *u, const char *src, const char *arc_name, const char *dest,
              const char *count_parent, const char *count_name);
/* Non-blocking.  On FMU_FAIL u->err holds the sentence and dest is removed; on DONE/FAIL everything is released. */
FmuState fmu_step(FmUnpack *u, uint32_t now_ms);
/* Kills the group, reaps, removes dest if extraction had begun, releases. */
void fmu_cancel(FmUnpack *u);
/* Unpack progress for a bar: by bytes written into dest against the listing, by entries when the listing gives no sizes,
 * -1 while listing or for a .gz.  Rises monotonically, 99 at most; the caller shows 100 itself on FMU_DONE. */
int fmu_percent(const FmUnpack *u);
/* The progress line under the bar, one wording for Files and the Retro picker: "42%  120 FILES SO FAR", or
 * "120 FILES SO FAR" while fmu_percent is -1.  The caller puts the archive name on the line above. */
void fmu_progress_text(const FmUnpack *u, char *buf, size_t n);
int fmu_phase(const FmUnpack *u);
FmArcKind fmu_kind(const FmUnpack *u);

#endif
