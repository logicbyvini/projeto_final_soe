/*
 * drowsiness.h - Máquina de estados de fadiga (C puro, sem OpenCV, testável).
 *
 * Toda a decisão é por TEMPO (ms do relógio monotônico de captura), não por
 * contagem de frames: na Pi 3 o FPS real oscila, e "15 frames" só é 500 ms
 * se estiver a 30 FPS cravado.
 */
#ifndef DROWSINESS_H
#define DROWSINESS_H

#include <stdint.h>
#include "dms_types.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    DMS_AWAKE = 0,
    DMS_MICROSLEEP,
    DMS_DISTRACTED
} dms_state_t;

typedef enum {
    EV_NONE = 0,
    EV_MICROSLEEP_START,   /* olho fechado >= close_ms  -> buzzer liga  */
    EV_DEEP_SLEEP,         /* fechado >= deep_ms        -> alerta crítico */
    EV_MICROSLEEP_END,     /* olho aberto confirmado    -> buzzer desliga */
    EV_DISTRACTION_START,
    EV_DISTRACTION_END
} dms_event_type_t;

typedef struct {
    int close_ms;             /* RF04: 2.000 ms                                    */
    int deep_ms;              /* PC1: 2.000 ms = sono profundo (alerta crítico)   */
    int open_reset_frames;    /* frames ABERTOS seguidos que zeram a contagem    */
    float min_closed_ratio;   /* fração mínima de frames fechados no episódio    */
    int open_confirm_ms;      /* RF07: 450 ms de olho aberto p/ desligar o alarme */
    int open_confirm_frames;
    int face_lost_grace_ms;   /* rosto some logo após fechar (cabeça tomba)      */
    int distraction_enabled;  /* RF05 (desligado por padrão)                     */
    int distraction_ms;       /* RF05: 2 s                                       */
} dms_params_t;

typedef struct {
    dms_event_type_t type;
    int64_t  t_ms;
    float    duration_s;      /* duração do fechamento / distração até agora    */
    unsigned count;           /* nº de episódios distintos daquele tipo         */
    float    ear;             /* menor EAR do episódio (<0 se indisponível)     */
} dms_event_t;

typedef struct {
    dms_params_t p;
    dms_state_t  state;

    int64_t closed_start;     /* início do fechamento atual (-1 = nenhum) */
    int64_t last_closed_t;
    int     open_run;         /* frames abertos consecutivos */
    int     closed_frames;    /* frames fechados no fechamento atual */
    int     glitch_frames;    /* frames 'aberto' isolados dentro dele */
    int64_t open_run_start;

    int64_t away_start;       /* rosto ausente/virado desde (-1 = não)     */
    int     present_run;
    int64_t present_run_start;

    int64_t episode_start;
    int     deep_sent;
    float   min_ear;

    unsigned microsleep_count;
    unsigned distraction_count;
} dms_fsm_t;

void dms_params_default(dms_params_t *p);
void dms_fsm_init(dms_fsm_t *f, const dms_params_t *p);

/* Alimenta um frame. Escreve até 2 eventos em ev[] e retorna quantos. */
int  dms_fsm_update(dms_fsm_t *f, int64_t t_ms, const vision_result_t *r,
                    dms_event_t ev[2]);

/* 0 = silêncio, 1 = microsono, 2 = sono profundo, 3 = distração */
int  dms_fsm_alarm_level(const dms_fsm_t *f);

const char *dms_event_name(dms_event_type_t t);
const char *dms_state_name(dms_state_t s);

#ifdef __cplusplus
}
#endif

#endif /* DROWSINESS_H */
