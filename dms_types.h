/*
 * dms_types.h - Tipos compartilhados entre o módulo de visão (C++) e o
 * restante do sistema (C).
 */
#ifndef DMS_TYPES_H
#define DMS_TYPES_H

#include <stdint.h>
#include <time.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Estado do olho observado em UM frame. */
typedef enum {
    EYE_UNKNOWN = 0,   /* rosto achado, mas não deu pra classificar */
    EYE_OPEN    = 1,
    EYE_CLOSED  = 2
} eye_state_t;

/* Resultado do processamento de um frame. */
typedef struct {
    int         face_found;
    int         face_profile;       /* 1 = rosto localizado pelo cascade de perfil */
    int         fx, fy, fw, fh;      /* retângulo do rosto (resolução cheia) */
    eye_state_t eye_state;
    float       ear;                 /* EAR do olho selecionado; < 0 quando indisponível */
    float       ear_close_thr;       /* limiares em uso (modo lbf) */
    float       ear_open_thr;
    float       ear_baseline;
    int         eye_side;           /* -1 desconhecido, 0 olho 36-41, 1 olho 42-47 */
    int         eyes_detected;       /* modo haar: 0..2 olhos achados */
    int         head_turned;         /* modo lbf: cabeça virada (yaw) */
    float       yaw_ratio;
    int         calibrating;         /* modo lbf: ainda calibrando o EAR base */
    float       proc_ms;             /* tempo gasto no frame */
} vision_result_t;

/* Relógio monotônico em ms (não sofre com ajuste de hora do NTP). */
static inline int64_t dms_now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

#ifdef __cplusplus
}
#endif

#endif /* DMS_TYPES_H */
