#ifndef GPU_CAP_H
#define GPU_CAP_H
#include <stdbool.h>

/* Capability checks for the systems and cores that need more than the CPU. A .sys file says what it needs
 * with `requires=<value>` (native_apps/retro_picker/retro_picker.c); the picker hides a system whose value
 * is false or unknown, and retro_hw.c refuses SET_HW_RENDER the same way.  This is the one extension point:
 * `gles3` (OpenGL ES 3 through the V3D render node) is used by the N64 core and by later GL cores such as
 * Dreamcast; a different need, such as WINE, adds its own value and its own function here, never a board test. */

/* True when /dev/dri/renderD128 opens and its DRM driver is "v3d".  Cached after the first call. */
bool gpu_cap_gles3(void);

#endif
