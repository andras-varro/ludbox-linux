/* growstack.c - native LD_PRELOAD for box86: grow the main thread's stack mapping before the emulated
 * Wine starts. Wine's 32-bit mmap_init reserves the address space up to the next 256 MB boundary above
 * its own stack pointer; under box86 that pointer is on the emulated stack, so the native stack can no
 * longer grow into the reserved range, and native code with deep stacks (LLVM in llvmpipe) faults on
 * PROT_NONE pages. Touching the pages first makes the kernel extend the stack mapping while it still can.
 *
 * GROWSTACK_MB sets the depth (default 24, 0 disables); it is capped one megabyte below RLIMIT_STACK.
 * Build: gcc -O2 -Wall -shared -fPIC -o growstack.so growstack.c
 */
#include <stdlib.h>
#include <sys/resource.h>

#define PAGE 4096UL

static void touch(volatile char *top, unsigned long bytes)
{
    unsigned long off;

    for (off = PAGE; off < bytes; off += PAGE) {
        top[-(long)off] = 0;
    }
}

__attribute__((constructor)) static void growstack(void)
{
    const char *env = getenv("GROWSTACK_MB");
    unsigned long mb = env ? strtoul(env, NULL, 10) : 24;
    struct rlimit rl;
    volatile char here;
    unsigned long bytes;

    if (mb == 0) {
        return;
    }
    bytes = mb << 20;
    if (getrlimit(RLIMIT_STACK, &rl) == 0 && rl.rlim_cur != RLIM_INFINITY && bytes + (1UL << 20) > rl.rlim_cur) {
        bytes = rl.rlim_cur - (1UL << 20);
    }
    touch(&here, bytes);
}
