/* input_nodes — see input_nodes.h. */
#include "input_nodes.h"
#include <signal.h>
#include <string.h>
#include <unistd.h>

#define MAXN INPUT_SCAN_MAX_NODES

static void *helper_main(void *arg)
{
    InputNodeSet *s = arg;
    pthread_mutex_lock(&s->mu);
    for (;;) {
        while (!s->quit && !s->req && !s->close_n) pthread_cond_wait(&s->cv, &s->mu);
        while (s->close_n) { int fd = s->closeq[--s->close_n]; pthread_mutex_unlock(&s->mu); close(fd); pthread_mutex_lock(&s->mu); }
        if (s->req && s->quit) s->req = false;     /* quitting: a requested scan is skipped, pending closes still run */
        if (s->req) {
            InputNode l[MAXN]; int n = s->in;
            memcpy(l, s->list, sizeof l); s->req = false;
            pthread_mutex_unlock(&s->mu);
            n = input_scan(l, n, MAXN, s->cap);
            pthread_mutex_lock(&s->mu);
            memcpy(s->list, l, sizeof l); s->out = n; s->done = true;
        }
        if (s->quit && !s->req && !s->close_n) break;
    }
    pthread_mutex_unlock(&s->mu);
    return NULL;
}

void input_nodes_init(InputNodeSet *s, const int cap[INPUT_KIND_COUNT])
{
    memset(s, 0, sizeof *s);
    pthread_mutex_init(&s->mu, NULL);
    pthread_cond_init(&s->cv, NULL);
    memcpy(s->cap, cap, sizeof s->cap);
    s->inited = true;
}

bool input_nodes_start(InputNodeSet *s)
{
    if (!s->inited || s->helper_on) return s->helper_on;
    /* The helper starts with every signal masked, so SIGINT/SIGTERM/SIGHUP reach the main thread only. */
    sigset_t all, old;
    sigfillset(&all);
    pthread_sigmask(SIG_SETMASK, &all, &old);
    s->quit = false;
    s->helper_on = pthread_create(&s->helper, NULL, helper_main, s) == 0;
    pthread_sigmask(SIG_SETMASK, &old, NULL);
    return s->helper_on;
}

void input_nodes_request(InputNodeSet *s, const InputNode *nodes, int n)
{
    if (n > MAXN) n = MAXN;
    if (!s->helper_on) {                           /* synchronous fallback: same result, on this thread */
        memcpy(s->list, nodes, (size_t)n * sizeof *nodes); s->in = n;
        s->out = input_scan(s->list, n, MAXN, s->cap);
        s->done = s->busy = true; s->again = false;
        return;
    }
    pthread_mutex_lock(&s->mu);
    if (s->busy) s->again = true;
    else {
        memcpy(s->list, nodes, (size_t)n * sizeof *nodes); s->in = n;
        s->req = s->busy = true; s->done = false; s->again = false;
        pthread_cond_signal(&s->cv);
    }
    pthread_mutex_unlock(&s->mu);
}

int input_nodes_collect(InputNodeSet *s, InputNode *out, int max, bool *again)
{
    if (!s->inited) return -1;
    pthread_mutex_lock(&s->mu);
    if (!s->done) { pthread_mutex_unlock(&s->mu); return -1; }
    int added = 0;
    for (int k = s->in; k < s->out; k++) {
        if (added < max) out[added++] = s->list[k];
        else close(s->list[k].fd);                 /* the caller's list is full */
    }
    if (again) *again = s->again;
    s->done = s->busy = s->again = false;
    pthread_mutex_unlock(&s->mu);
    return added;
}

void input_nodes_release(InputNodeSet *s, int fd)
{
    if (fd < 0) return;
    if (s->helper_on) {
        pthread_mutex_lock(&s->mu);
        if (s->close_n < MAXN) {
            s->closeq[s->close_n++] = fd;
            pthread_cond_signal(&s->cv);
            pthread_mutex_unlock(&s->mu);
            return;
        }
        pthread_mutex_unlock(&s->mu);              /* queue full: close here */
    }
    close(fd);
}

void input_nodes_stop(InputNodeSet *s)
{
    if (!s->inited) return;
    if (s->helper_on) {
        pthread_mutex_lock(&s->mu); s->quit = true; pthread_cond_signal(&s->cv); pthread_mutex_unlock(&s->mu);
        pthread_join(s->helper, NULL); s->helper_on = false;
    }
    if (s->done) for (int k = s->in; k < s->out; k++) close(s->list[k].fd);   /* a scan nobody collected */
    s->done = s->busy = s->again = false;
}
