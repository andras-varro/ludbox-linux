/* cpu_hold: hold the CPU at its maximum clock while one app runs.
 *
 * cpu_hold_max() saves each cpufreq policy's scaling_governor and writes "performance";
 * cpu_hold_release() writes the saved ones back; cpu_hold_reset() is for a launcher's
 * start: if a policy is left on "performance" (a launcher killed or a power cut while
 * held) it is put back on "ondemand", when that governor is available.
 * Every call is a silent no-op when there is no cpufreq directory (the RW20 may have none).
 * Linked by app_launcher and retro only.  Host test: tests/cpu_hold_test.c. */
#ifndef CPU_HOLD_H
#define CPU_HOLD_H

#define CPU_HOLD_ROOT "/sys/devices/system/cpu/cpufreq"

void cpu_hold_max(void);        /* a second call while held changes nothing */
void cpu_hold_release(void);    /* no-op when not held */
void cpu_hold_reset(void);
int  cpu_hold_active(void);

/* Test seam: the directory holding policy*; NULL restores CPU_HOLD_ROOT.  Drops any held state. */
void cpu_hold_set_root(const char *dir);

#endif
