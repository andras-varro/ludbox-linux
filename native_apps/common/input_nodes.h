/*
 * input_nodes — an evdev node set that rescans and closes off the main loop.
 *
 * Closing an evdev node waits for an RCU grace period (60-90 ms on a Pi 400,
 * measured) and a full input_scan() walk costs 80-154 ms there; on a game's
 * frame loop either one is several frames late and drains the audio ring.  A
 * caller owns its list of held InputNodes and its own meaning for them; this
 * file owns the helper thread:
 *
 *   - input_nodes_request() hands the helper a snapshot of the held list; the
 *     helper runs input_scan() on it (held nodes are skipped, so only NEW nodes
 *     are opened) and parks the result.
 *   - input_nodes_collect() takes that result without blocking.
 *   - input_nodes_release() hands the fd of a vanished node to the helper to close.
 *
 * Without a helper (input_nodes_start() failed or was never called) request()
 * scans on the caller's thread and release() closes there: slower, same result.
 * input_scan.c stays free of pthread; this file is the only one that needs it.
 */
#ifndef INPUT_NODES_H
#define INPUT_NODES_H

#include <pthread.h>
#include <stdbool.h>
#include "input_scan.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct InputNodeSet {
    pthread_t helper;
    pthread_mutex_t mu;
    pthread_cond_t cv;
    int cap[INPUT_KIND_COUNT];            /* per-kind caps the scan uses */
    bool inited, helper_on;
    bool quit, req, done, busy, again;    /* quit; scan requested; result waiting; request outstanding; node set changed meanwhile */
    InputNode list[INPUT_SCAN_MAX_NODES]; /* request: the held list; result: that list plus new nodes */
    int in, out;
    int closeq[INPUT_SCAN_MAX_NODES], close_n;   /* fds of dropped nodes, closed by the helper */
} InputNodeSet;

/* Zero the set and remember the per-kind caps.  The helper is not running yet. */
void input_nodes_init(InputNodeSet *s, const int cap[INPUT_KIND_COUNT]);

/* Start the helper with every signal masked.  Returns false if the thread could not be
 * created; the set then works synchronously. */
bool input_nodes_start(InputNodeSet *s);

/* Ask for a scan over a copy of nodes[0..n-1].  If one is already outstanding, remember
 * that the set changed again (input_nodes_collect reports it).  n <= INPUT_SCAN_MAX_NODES. */
void input_nodes_request(InputNodeSet *s, const InputNode *nodes, int n);

/* Non-blocking.  -1: no result yet.  Otherwise the nodes the scan added (beyond the n it
 * was given) are copied to out[0..max-1] and their count returned (nodes past max are
 * closed); *again is set when the node set changed while the scan ran, so the caller
 * requests another. */
int input_nodes_collect(InputNodeSet *s, InputNode *out, int max, bool *again);

/* The node whose fd this is has vanished: the caller forgets it now, the helper closes it. */
void input_nodes_release(InputNodeSet *s, int fd);

/* Stop the helper (pending closes still run), close the fds of a scan nobody collected. */
void input_nodes_stop(InputNodeSet *s);

#ifdef __cplusplus
}
#endif
#endif
