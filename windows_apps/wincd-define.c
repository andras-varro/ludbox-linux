/* wincd-define.c - built as /usr/local/lib/wincd-define.exe in the lab chroot: has Wine's mount manager define
 * a CD drive again, so that it reads the volume label and serial of the disc now in the drive (wincd insert).
 *   wincd-define <letter> <mount point> <device>
 */
#include <windows.h>
#include <winioctl.h>
#include <stdio.h>
#include <string.h>

/* Wine's include/ddk/mountmgr.h */
#define IOCTL_MOUNTMGR_DEFINE_UNIX_DRIVE \
    CTL_CODE('m', 32, METHOD_BUFFERED, FILE_READ_ACCESS | FILE_WRITE_ACCESS)

struct mountmgr_unix_drive {
    ULONG size;
    ULONG type;
    ULONG fs_type;
    DWORD serial;
    ULONGLONG unix_dev;
    WCHAR letter;
    USHORT mount_point_offset;
    USHORT device_offset;
    USHORT label_offset;
};

int main(int argc, char **argv)
{
    char buf[1024];
    struct mountmgr_unix_drive *drive = (struct mountmgr_unix_drive *)buf;
    size_t mount_len, device_len, size;
    HANDLE mgr;
    DWORD returned;
    BOOL ok;

    if (argc != 4 || strlen(argv[1]) != 1) {
        fprintf(stderr, "usage: wincd-define <letter> <mount point> <device>\n");
        return 2;
    }
    mount_len = strlen(argv[2]) + 1;
    device_len = strlen(argv[3]) + 1;
    size = sizeof(*drive) + mount_len + device_len;
    if (size > sizeof(buf)) {
        fprintf(stderr, "wincd-define: paths too long\n");
        return 2;
    }
    memset(drive, 0, sizeof(*drive));
    drive->size = (ULONG)size;
    drive->type = DRIVE_CDROM;
    drive->letter = (WCHAR)argv[1][0];
    drive->mount_point_offset = (USHORT)sizeof(*drive);
    drive->device_offset = (USHORT)(sizeof(*drive) + mount_len);
    memcpy(buf + drive->mount_point_offset, argv[2], mount_len);
    memcpy(buf + drive->device_offset, argv[3], device_len);

    mgr = CreateFileW(L"\\\\.\\MountPointManager", GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
                      NULL, OPEN_EXISTING, 0, NULL);
    if (mgr == INVALID_HANDLE_VALUE) {
        fprintf(stderr, "wincd-define: no mount manager (error %lu)\n", GetLastError());
        return 1;
    }
    ok = DeviceIoControl(mgr, IOCTL_MOUNTMGR_DEFINE_UNIX_DRIVE, buf, (DWORD)size, NULL, 0, &returned, NULL);
    if (!ok) {
        fprintf(stderr, "wincd-define: %s: not defined (error %lu)\n", argv[1], GetLastError());
    }
    CloseHandle(mgr);
    return ok ? 0 : 1;
}
