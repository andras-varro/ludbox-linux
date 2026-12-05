/* arca_tryboot: restart into the Raspberry Pi firmware's one-shot tryboot trial.
 * Same effect as `reboot '0 tryboot'` (BusyBox reboot cannot pass an argument). */
#include <stdio.h>
#include <unistd.h>
#include <sys/reboot.h>
#include <sys/syscall.h>
#include <linux/reboot.h>

int main(void)
{
    sync();
    syscall(SYS_reboot, LINUX_REBOOT_MAGIC1, LINUX_REBOOT_MAGIC2,
            LINUX_REBOOT_CMD_RESTART2, "0 tryboot");
    perror("arca_tryboot: reboot");
    return 1;
}
