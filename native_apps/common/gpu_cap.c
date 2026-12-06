#include "gpu_cap.h"

#include <fcntl.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

/* DRM_IOCTL_VERSION and struct drm_version come from the kernel uapi header drm/drm.h (present in the
 * cross toolchain's sysroot). No libdrm: one ioctl on the render node is all the check needs. */
#include <drm/drm.h>

bool gpu_cap_gles3(void)
{
    static int cached = -1;
    if (cached >= 0) return cached != 0;
    cached = 0;
    int fd = open("/dev/dri/renderD128", O_RDWR | O_CLOEXEC);
    if (fd < 0) return false;
    char name[32] = "";
    struct drm_version v;
    memset(&v, 0, sizeof v);
    v.name = name;
    v.name_len = sizeof name - 1;      /* the kernel copies at most name_len bytes and reports the full length */
    if (ioctl(fd, DRM_IOCTL_VERSION, &v) == 0 && v.name_len == 3 && memcmp(name, "v3d", 3) == 0)
        cached = 1;
    close(fd);
    return cached != 0;
}
