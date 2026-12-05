/*
 * drowsiness.c - Máquina de estados de fadiga.
 *
 *   AWAKE ──(fechado >= close_ms)──────────────► MICROSLEEP  (buzzer ON)
 *     ▲                                             │
 *     └──(aberto >= open_confirm_ms e N frames)─────┘          (buzzer OFF)
 *
 *   AWAKE ──(sem rosto/virado >= distraction_ms)─► DISTRACTED (opcional)
 *
 * Regras que evitam alarme falso / perda de evento:
 *   - Piscada (100-300 ms) nunca chega a close_ms.
 *   - Um frame "aberto" espúrio no meio de um fechamento NÃO zera a contagem;
 *     só open_reset_frames frames abertos seguidos zeram.
 *   - Rosto sumir NÃO conta como olho fechado (motorista olhando o retrovisor),
 *     EXCETO logo depois de um fechamento (cabeça tombando no microsono):
 *     até face_lost_grace_ms a contagem continua.
 *   - Durante o alarme, perder o rosto NÃO desliga o buzzer. Só olho aberto
 *     confirmado desliga (RF07).
 */
#include "drowsiness.h"
#include <string.h>

void dms_params_default(dms_params_t *p)
{
    p->close_ms            = 2000;
    p->deep_ms             = 2000;
    p->open_reset_frames   = 2;
    p->min_closed_ratio    = 0.85f;
    p->open_confirm_ms     = 450;
    p->open_confirm_frames = 3;
    p->face_lost_grace_ms  = 400;
    p->distraction_enabled = 0;
    p->distraction_ms      = 2000;
}

static void reset_tracking(dms_fsm_t *f)
{
    f->closed_start = -1;
    f->last_closed_t = -1;
    f->open_run = 0;
    f->open_run_start = -1;
    f->closed_frames = 0;
    f->glitch_frames = 0;
    f->away_start = -1;
    f->present_run = 0;
    f->present_run_start = -1;
    f->min_ear = -1.f;
}

void dms_fsm_init(dms_fsm_t *f, const dms_params_t *p)
{
    memset(f, 0, sizeof(*f));
    f->p = *p;
    f->state = DMS_AWAKE;
    f->episode_start = -1;
    reset_tracking(f);
}

static void track_min_ear(dms_fsm_t *f, float ear)
{
    if (ear < 0.f) return;
    if (f->min_ear < 0.f || ear < f->min_ear) f->min_ear = ear;
}

static void emit(dms_event_t *ev, int *n, dms_event_type_t type, int64_t t,
                 int64_t since, unsigned count, float ear)
{
    if (*n >= 2) return;
    ev[*n].type = type;
    ev[*n].t_ms = t;
    ev[*n].duration_s = since >= 0 ? (float)(t - since) / 1000.f : 0.f;
    ev[*n].count = count;
    ev[*n].ear = ear;
    (*n)++;
}

int dms_fsm_update(dms_fsm_t *f, int64_t t, const vision_result_t *r, dms_event_t ev[2])
{
    int n = 0;
    const int face   = r->face_found;
    const int open   = face && r->eye_state == EYE_OPEN;
    const int closed = face && r->eye_state == EYE_CLOSED;
    const int away   = !face || r->head_turned;

    /* ---------------- MICROSLEEP: esperando o motorista acordar ---------- */
    if (f->state == DMS_MICROSLEEP) {
        if (!f->deep_sent && t - f->episode_start >= f->p.deep_ms) {
            f->deep_sent = 1;
            emit(ev, &n, EV_DEEP_SLEEP, t, f->episode_start, f->microsleep_count, f->min_ear);
        }
        if (open) {
            if (f->open_run == 0) f->open_run_start = t;
            f->open_run++;
            if (f->open_run >= f->p.open_confirm_frames &&
                t - f->open_run_start >= f->p.open_confirm_ms) {
                /* duração = do início do fechamento até o olho reabrir */
                emit(ev, &n, EV_MICROSLEEP_END, f->open_run_start, f->episode_start,
                     f->microsleep_count, f->min_ear);
                ev[n - 1].t_ms = t;
                f->state = DMS_AWAKE;
                f->episode_start = -1;
                reset_tracking(f);
            }
        } else {
            f->open_run = 0;              /* fechado, incerto ou sem rosto */
            if (closed) track_min_ear(f, r->ear);
        }
        return n;
    }

    /* ---------------- contagem do fechamento (AWAKE e DISTRACTED) -------- */
    if (closed) {
        if (f->closed_start < 0) {
            f->closed_start = t; f->min_ear = -1.f;
            f->closed_frames = 0; f->glitch_frames = 0;
        }
        f->last_closed_t = t;
        f->open_run = 0;
        f->closed_frames++;
        track_min_ear(f, r->ear);
    } else if (open) {
        f->open_run++;
        if (f->closed_start >= 0) f->glitch_frames++;
        if (f->open_run >= f->p.open_reset_frames) f->closed_start = -1;
    } else if (f->closed_start >= 0 && t - f->last_closed_t > f->p.face_lost_grace_ms) {
        f->closed_start = -1;             /* sumiu tempo demais: não é microsono */
        f->open_run = 0;
    }
    /* frames sem rosto (dentro da tolerância) não entram na proporção:
     * só frames "aberto" isolados penalizam o episódio */
    const int ratio_ok = f->closed_frames >=
        f->p.min_closed_ratio * (float)(f->closed_frames + f->glitch_frames);

    if (f->closed_start >= 0 && t - f->closed_start >= f->p.close_ms && ratio_ok) {
        if (f->state == DMS_DISTRACTED)
            emit(ev, &n, EV_DISTRACTION_END, t, f->episode_start, f->distraction_count, -1.f);
        f->state = DMS_MICROSLEEP;
        f->episode_start = f->closed_start;
        f->deep_sent = 0;
        f->open_run = 0;
        f->microsleep_count++;
        emit(ev, &n, EV_MICROSLEEP_START, t, f->closed_start, f->microsleep_count, f->min_ear);
        if (f->p.deep_ms <= f->p.close_ms) {
            f->deep_sent = 1;
            emit(ev, &n, EV_DEEP_SLEEP, t, f->closed_start, f->microsleep_count, f->min_ear);
        }
        return n;
    }

    /* ---------------- distração (RF05, opcional) ------------------------- */
    if (f->state == DMS_AWAKE) {
        if (f->p.distraction_enabled && away && f->closed_start < 0) {
            if (f->away_start < 0) f->away_start = t;
            if (t - f->away_start >= f->p.distraction_ms) {
                f->state = DMS_DISTRACTED;
                f->episode_start = f->away_start;
                f->distraction_count++;
                f->present_run = 0;
                emit(ev, &n, EV_DISTRACTION_START, t, f->away_start, f->distraction_count, -1.f);
            }
        } else {
            f->away_start = -1;
        }
    } else if (f->state == DMS_DISTRACTED) {
        if (!away) {
            if (f->present_run == 0) f->present_run_start = t;
            f->present_run++;
            if (f->present_run >= f->p.open_confirm_frames &&
                t - f->present_run_start >= f->p.open_confirm_ms) {
                emit(ev, &n, EV_DISTRACTION_END, t, f->episode_start, f->distraction_count, -1.f);
                f->state = DMS_AWAKE;
                f->episode_start = -1;
                f->away_start = -1;
                f->present_run = 0;
            }
        } else {
            f->present_run = 0;
        }
    }
    return n;
}

int dms_fsm_alarm_level(const dms_fsm_t *f)
{
    switch (f->state) {
    case DMS_MICROSLEEP: return f->deep_sent ? 2 : 1;
    case DMS_DISTRACTED: return 3;
    default:             return 0;
    }
}

const char *dms_event_name(dms_event_type_t t)
{
    switch (t) {
    case EV_MICROSLEEP_START:  return "MICROSONO";
    case EV_DEEP_SLEEP:        return "SONO_PROFUNDO";
    case EV_MICROSLEEP_END:    return "MICROSONO_FIM";
    case EV_DISTRACTION_START: return "DISTRACAO";
    case EV_DISTRACTION_END:   return "DISTRACAO_FIM";
    default:                   return "NENHUM";
    }
}

const char *dms_state_name(dms_state_t s)
{
    switch (s) {
    case DMS_MICROSLEEP: return "MICROSONO";
    case DMS_DISTRACTED: return "DISTRACAO";
    default:             return "ALERTA";
    }
}
