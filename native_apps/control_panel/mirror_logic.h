/* mirror_logic.h — the pure text rules of the Screen Mirror page (mirror_page.c):
 * the password line of /opt/screen_mirror/password and the address shown to the
 * user.  libc only, no I/O.
 *
 * Host test: tests/mirror_logic_test.c.
 */
#ifndef MIRROR_LOGIC_H
#define MIRROR_LOGIC_H

#include <stdbool.h>
#include <stddef.h>

#define MIRROR_PORT   5800   /* the mirror daemon's HTTP port */
#define MIRROR_PW_MAX 8      /* a VNC password is at most 8 characters */

typedef enum {
    MIRROR_PW_OK,
    MIRROR_PW_ABSENT,       /* no password file yet */
    MIRROR_PW_UNREADABLE    /* the file cannot be read, or its first line is not a valid password */
} MirrorPwState;

/* The first line of the password file's text -> out (cap must be at least
 * MIRROR_PW_MAX + 1).  A trailing CR/LF is dropped.  Returns 0 for 1..8 printable
 * ASCII characters with no blank; otherwise -1 with out empty. */
int mirror_pw_parse(const char *text, char *out, size_t cap);

/* "HTTP://<ip>:5800" for a non-empty ip, returning 1; otherwise "NO NETWORK",
 * returning 0 (also when the address does not fit cap). */
int mirror_address(const char *ip, char *out, size_t cap);

/* What the PASSWORD row shows for a state: SET, NOT SET or UNREADABLE.  The password
 * itself is never shown. */
const char *mirror_pw_word(MirrorPwState st);

/* The status line under the switches: the mirror off (or off and without a usable
 * password), view only, or keyboard and mouse from the browser acting on the unit. */
const char *mirror_note(bool mirror_on, bool control_on, MirrorPwState st);

#endif
