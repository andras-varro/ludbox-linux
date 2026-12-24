/* kms_probe.h - the KMS display as sysfs describes it: which card and HDMI
 * connector, the connector's modes, and where a surface lands on a mode.
 *
 * Pure C over files only (no ioctl, no framebuffer types), so host tests drive
 * it against a fake sysfs tree and the Display page links it on its own.
 * sysroot is "" on the device; a test passes a temporary directory. */
#ifndef KMS_PROBE_H
#define KMS_PROBE_H

typedef struct { int w, h; } KmsSize;

#define KMS_MODES_MAX 32

/* One HDMI connector: name as sysfs shows it without the "cardN-" prefix. */
typedef struct { char name[16]; int connected; } KmsConn;

/* The display to drive.  want is NULL, "", "auto" or a connector name such as
 * "HDMI-A-2"; a named connector is taken only when its status reads
 * "connected".  Otherwise the first HDMI connector (sorted by name) that is
 * connected, else the first HDMI connector.  On success returns 0 and fills
 * card = "/dev/dri/cardN" (never prefixed by sysroot) and
 * conn = "<sysroot>/sys/class/drm/cardN-HDMI-A-M".  Returns -1 when no
 * <sysroot>/sys/class/drm/card*-HDMI-* exists (the fbdev path). */
int kms_probe(const char *sysroot, const char *want, char *card, int card_len,
              char *conn, int conn_len);

/* The HDMI connectors of the card kms_probe() uses, sorted by name.  Returns
 * the count (0..max). */
int kms_connectors_read(const char *sysroot, KmsConn *out, int max);

/* <conn>/modes ("1920x1080" per line; an entry with a suffix such as
 * "1920x1080i" is skipped), without repeats, in file order.  Returns the
 * count (0..max). */
int kms_modes_read(const char *conn, KmsSize *out, int max);

/* "auto" -> 0 with w = h = 0; "WxH" (positive integers) -> 0; anything
 * else -> -1. */
int kms_mode_parse(const char *s, KmsSize *out);

/* Plane destination rect for a sw x sh surface on an mw x mh mode: fill = the
 * whole mode; fit = the largest rect with the surface's aspect, centred, with
 * x, y, w and h even. */
void kms_fit_rect(int sw, int sh, int mw, int mh, int fill, int *x, int *y, int *w, int *h);

/* 1 when an fbdev fix.id names the kernel's DRM fbdev emulation ("<driver>drmfb", e.g. "vc4drmfb"):
 * /dev/fb0 is then on screen only while the emulation's own buffer is on the plane. */
int kms_fbdev_emulated(const char *fix_id);

/* What a KMS app does on SIGCONT (a Ctrl+Alt+Del screen may have put the fbdev emulation on its plane):
 * re-put its own buffer now, later (another call into the KMS layer is running: it re-puts on its way
 * out), or nothing (not the master, a forked child, or no buffer shown yet). */
enum { KMS_RESUME_SKIP, KMS_RESUME_NOW, KMS_RESUME_DEFER };
int kms_resume_action(int master, int same_pid, int has_buf, int busy);

#endif
