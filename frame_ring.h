/*
 * frame_ring.h - Buffer circular de frames em tons de cinza (produtor-consumidor).
 *
 * capture_thread (produtor) escreve sempre; se o buffer encher, o frame mais
 * antigo é sobrescrito (drop). processing_thread (consumidor) pega SEMPRE o
 * frame mais recente e descarta os anteriores: latência mínima (RNF01) em vez
 * de processar fila velha quando a CPU não dá conta de 30 FPS.
 */
#ifndef FRAME_RING_H
#define FRAME_RING_H

#include <pthread.h>
#include <stdint.h>

#define FRAME_RING_SLOTS 4

typedef struct {
    uint8_t        *slot[FRAME_RING_SLOTS];
    int64_t         ts[FRAME_RING_SLOTS];
    uint64_t        seq[FRAME_RING_SLOTS];
    int             w, h;
    uint64_t        write_seq;     /* nº do último frame escrito */
    uint64_t        read_seq;      /* nº do último frame consumido */
    uint64_t        dropped;
    int             closed;
    pthread_mutex_t mtx;
    pthread_cond_t  cv;
} frame_ring_t;

int  frame_ring_init(frame_ring_t *r, int w, int h);
void frame_ring_push(frame_ring_t *r, const uint8_t *gray, int64_t t_ms);
/* Copia o frame mais novo para dst. Retorna 1 = ok, 0 = timeout, -1 = fechado. */
int  frame_ring_pop_latest(frame_ring_t *r, uint8_t *dst, int64_t *t_ms, int timeout_ms);
void frame_ring_close(frame_ring_t *r);
void frame_ring_destroy(frame_ring_t *r);

#endif
