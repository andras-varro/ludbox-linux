/* Keeps the previous game run's log: the picker's last.log is moved to last.log.1 before the next run truncates it. */
#ifndef LOG_ROTATE_H
#define LOG_ROTATE_H

/* Renames `log_path` to `log_path` + ".1", replacing any older ".1".  A missing `log_path` is not an error.
 * Returns 0 on success or when there was nothing to rotate, -1 when the rename failed or the name does not fit. */
int log_rotate(const char *log_path);

#endif
