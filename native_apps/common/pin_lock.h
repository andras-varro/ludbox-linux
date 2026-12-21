/* pin_lock.h - the wrong-PIN lockout as pure logic on a wall-clock time (seconds), header-only.
 *
 * PIN_LOCK_TRIES wrong tries in a row lock the PIN for PIN_LOCK_SECONDS.  When the lock starts the failure count
 * goes back to zero, so after the wait the person gets a fresh PIN_LOCK_TRIES (a patient guesser is limited to
 * PIN_LOCK_TRIES per PIN_LOCK_SECONDS, about 480 an hour).  A right PIN clears everything.
 *
 * The clock can be set backward (a unit without a battery clock boots in the past, or someone changes it).  A lock
 * that would then outlast PIN_LOCK_SECONDS is clamped to it, so a jump can never lock a PIN for hours or years;
 * the cost is that winding the clock back restarts the wait, never shortens it below one full period.
 * Persistence is profiles.h (pin_fails + pin_locked_until in profile.conf, parent.lock for the parent PIN). */
#ifndef ARCA_PIN_LOCK_H
#define ARCA_PIN_LOCK_H

#define PIN_LOCK_TRIES 5
#define PIN_LOCK_SECONDS 60

typedef struct {
    int fails;            /* wrong tries since the last success or lock */
    long locked_until;    /* wall-clock seconds; 0 = not locked */
} PinLock;

/* Seconds left of the lock, 0 when none.  A locked_until beyond now + PIN_LOCK_SECONDS is a backward clock jump:
 * reported as a full PIN_LOCK_SECONDS. */
static inline long pin_lock_remaining(const PinLock *l, long now)
{
    if (l->locked_until <= now) return 0;
    long left = l->locked_until - now;
    return left > PIN_LOCK_SECONDS ? PIN_LOCK_SECONDS : left;
}

static inline int pin_lock_blocked(const PinLock *l, long now) { return pin_lock_remaining(l, now) > 0; }

/* Clamps a lock that lies further ahead than one period (see above); call after loading. */
static inline void pin_lock_normalize(PinLock *l, long now)
{
    if (l->locked_until > now + PIN_LOCK_SECONDS) l->locked_until = now + PIN_LOCK_SECONDS;
}

static inline void pin_lock_record_failure(PinLock *l, long now)
{
    l->fails++;
    if (l->fails >= PIN_LOCK_TRIES) { l->locked_until = now + PIN_LOCK_SECONDS; l->fails = 0; }
}

static inline void pin_lock_clear(PinLock *l) { l->fails = 0; l->locked_until = 0; }

/* Tries left before the next lock (PIN_LOCK_TRIES when none was used). */
static inline int pin_lock_tries_left(const PinLock *l) { return PIN_LOCK_TRIES - l->fails; }
#endif
