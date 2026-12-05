#include "frame_ring.h"

#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

int frame_ring_init(frame_ring_t *r, int w, int h)
{
    memset(r, 0, sizeof(*r));
    r->w = w; r->h = h;
    for (int i = 0; i < FRAME_RING_SLOTS; i++) {
        r->slot[i] = (uint8_t *)malloc((size_t)w * h);
        if (!r->slot[i]) return -1;
    }
    pthread_condattr_t ca;
    pthread_condattr_init(&ca);
    pthread_condattr_setclock(&ca, CLOCK_MONOTONIC);
    pthread_cond_init(&r->cv, &ca);
    pthread_condattr_destroy(&ca);
    pthread_mutex_init(&r->mtx, NULL);
    return 0;
}

void frame_ring_push(frame_ring_t *r, const uint8_t *gray, int64_t t_ms)
{
    pthread_mutex_lock(&r->mtx);
    uint64_t s = r->write_seq + 1;
    int i = (int)(s % FRAME_RING_SLOTS);
    memcpy(r->slot[i], gray, (size_t)r->w * r->h);
    r->ts[i] = t_ms;
    r->seq[i] = s;
    r->write_seq = s;
    pthread_cond_signal(&r->cv);
    pthread_mutex_unlock(&r->mtx);
}

int frame_ring_pop_latest(frame_ring_t *r, uint8_t *dst, int64_t *t_ms, int timeout_ms)
{
    struct timespec dl;
    clock_gettime(CLOCK_MONOTONIC, &dl);
    dl.tv_sec += timeout_ms / 1000;
    dl.tv_nsec += (long)(timeout_ms % 1000) * 1000000L;
    if (dl.tv_nsec >= 1000000000L) { dl.tv_nsec -= 1000000000L; dl.tv_sec++; }

    pthread_mutex_lock(&r->mtx);
    while (!r->closed && r->write_seq == r->read_seq) {
        if (pthread_cond_timedwait(&r->cv, &r->mtx, &dl) == ETIMEDOUT) {
            pthread_mutex_unlock(&r->mtx);
            return 0;
        }
    }
    if (r->closed) { pthread_mutex_unlock(&r->mtx); return -1; }
    uint64_t s = r->write_seq;
    int i = (int)(s % FRAME_RING_SLOTS);
    memcpy(dst, r->slot[i], (size_t)r->w * r->h);
    *t_ms = r->ts[i];
    if (s > r->read_seq + 1) r->dropped += s - r->read_seq - 1;
    r->read_seq = s;
    pthread_mutex_unlock(&r->mtx);
    return 1;
}

void frame_ring_close(frame_ring_t *r)
{
    pthread_mutex_lock(&r->mtx);
    r->closed = 1;
    pthread_cond_broadcast(&r->cv);
    pthread_mutex_unlock(&r->mtx);
}

void frame_ring_destroy(frame_ring_t *r)
{
    for (int i = 0; i < FRAME_RING_SLOTS; i++) free(r->slot[i]);
    pthread_cond_destroy(&r->cv);
    pthread_mutex_destroy(&r->mtx);
}
