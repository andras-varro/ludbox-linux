/* noaffinity.c - native LD_PRELOAD for box86: ignore CPU affinity requests. wineserver applies a program's
 * SetProcessAffinityMask with sched_setaffinity on every thread of that program, so a program that pins
 * itself to one CPU (as some patches of that era do, against multi-core trouble) also pins wined3d's
 * command-stream thread and Wine's sound mixer to that core, and all three emulated threads share it.
 *
 * Build: gcc -O2 -Wall -shared -fPIC -o noaffinity.so noaffinity.c
 */
#define _GNU_SOURCE
#include <sched.h>
#include <sys/types.h>

int sched_setaffinity(pid_t pid, size_t size, const cpu_set_t *set)
{
    (void)pid;
    (void)size;
    (void)set;
    return 0;
}
