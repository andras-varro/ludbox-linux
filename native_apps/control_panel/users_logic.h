/* users_logic.h - the pure decisions of the Users page and its first-boot dialog (host-testable). */
#ifndef USERS_LOGIC_H
#define USERS_LOGIC_H
#include <stdbool.h>

typedef struct { bool valid, root_set, user_set, admin, firstboot, defpw; } UsersStatus;   /* defpw: the default user still has the image-default password */

/* Parses the helper's "root=set|locked user=... admin=on|off firstboot=yes|no ..." line; valid only when all four fields are there. */
bool users_parse_status(const char *s, UsersStatus *o);

typedef enum { FB_CHOICE_ADMIN_MODE, FB_CHOICE_ROOT_PASSWORD } FirstBootChoice;

/* The helper argv a first-boot button runs, NULL-terminated, or NULL when the choice is a password flow (the
 * page asks for the password and runs users-passwd itself). */
const char *const *users_firstboot_argv(FirstBootChoice c);

/* After a choice: the dialog is finished only when the helper now reports firstboot=no (a valid line). */
bool users_firstboot_finished(const char *status_line);

/* The Users page's "Security: off" line: no admin password is set, so whoever holds the unit may change its system
 * settings (admin mode on, or the undecided first boot, which has the same power).  False for an unreadable status. */
bool users_security_off(const UsersStatus *s);
#endif
