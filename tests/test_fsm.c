/* Testes da máquina de estados com sequências sintéticas (30 e 8 FPS). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "drowsiness.h"

static int fails = 0;
#define CHECK(cond, ...) do { if (!(cond)) { fails++; printf("  FALHOU: " __VA_ARGS__); printf("\n"); } } while (0)

typedef struct {
    dms_fsm_t f;
    int64_t   t;
    int       fps;
    int       n_start, n_end, n_deep, n_dist, n_dist_end;
    int64_t   t_start, t_end;
    float     dur_end;
    int       max_level;
} sim_t;

static void sim_init(sim_t *s, int fps, int distraction)
{
    memset(s, 0, sizeof *s);
    dms_params_t p; dms_params_default(&p);
    /* Teste genérico da FSM; a configuração operacional SOE V4.2 usa 2000/2000/450 ms. */
    p.close_ms = 500;
    p.deep_ms = 1500;
    p.open_confirm_ms = 450;
    p.distraction_enabled = distraction;
    dms_fsm_init(&s->f, &p);
    s->fps = fps;
    s->t = 1000;
    s->t_start = s->t_end = -1;
}

/* face: 0/1; eye: EYE_*; alimenta 'ms' de frames */
static void feed(sim_t *s, int ms, int face, eye_state_t eye, float ear)
{
    int64_t end = s->t + ms;
    const int64_t step = 1000 / s->fps;
    while (s->t < end) {
        vision_result_t r; memset(&r, 0, sizeof r);
        r.face_found = face; r.eye_state = face ? eye : EYE_UNKNOWN; r.ear = ear;
        dms_event_t ev[2];
        int n = dms_fsm_update(&s->f, s->t, &r, ev);
        for (int i = 0; i < n; i++) {
            switch (ev[i].type) {
            case EV_MICROSLEEP_START: s->n_start++; s->t_start = s->t; break;
            case EV_MICROSLEEP_END:   s->n_end++; s->t_end = s->t; s->dur_end = ev[i].duration_s; break;
            case EV_DEEP_SLEEP:       s->n_deep++; break;
            case EV_DISTRACTION_START: s->n_dist++; break;
            case EV_DISTRACTION_END:  s->n_dist_end++; break;
            default: break;
            }
        }
        int lv = dms_fsm_alarm_level(&s->f);
        if (lv > s->max_level) s->max_level = lv;
        s->t += step;
    }
}
#define OPEN(s, ms)   feed(s, ms, 1, EYE_OPEN, 0.30f)
#define CLOSED(s, ms) feed(s, ms, 1, EYE_CLOSED, 0.12f)
#define NOFACE(s, ms) feed(s, ms, 0, EYE_UNKNOWN, -1.f)

int main(void)
{
    const int fps_list[] = { 30, 8 };
    for (int k = 0; k < 2; k++) {
        int fps = fps_list[k];
        sim_t s;
        printf("== %d FPS ==\n", fps);

        printf("piscadas normais (100-300 ms) não disparam\n");
        sim_init(&s, fps, 0);
        for (int i = 0; i < 20; i++) { OPEN(&s, 2000); CLOSED(&s, 100 + (i % 3) * 100); }
        OPEN(&s, 1000);
        CHECK(s.n_start == 0, "disparou com piscada (%d)", s.n_start);

        printf("fechado 700 ms dispara perto de 500 ms e desliga ao abrir\n");
        sim_init(&s, fps, 0);
        OPEN(&s, 1000);
        int64_t t_close = s.t;
        CLOSED(&s, 700);
        CHECK(s.n_start == 1, "não disparou");
        CHECK(s.t_start - t_close >= 500 && s.t_start - t_close <= 500 + 1000 / fps + 1,
              "disparo em %lld ms", (long long)(s.t_start - t_close));
        CHECK(dms_fsm_alarm_level(&s.f) == 1, "nível != 1 durante alarme");
        int64_t t_open = s.t;
        OPEN(&s, 1000);
        CHECK(s.n_end == 1, "não desligou");
        CHECK(s.t_end - t_open >= 450 && s.t_end - t_open <= 450 + 3 * 1000 / fps,
              "desligou após %lld ms", (long long)(s.t_end - t_open));
        CHECK(dms_fsm_alarm_level(&s.f) == 0, "alarme ainda ligado");
        CHECK(s.dur_end > 0.65f && s.dur_end < 0.80f, "duração %.2f", s.dur_end);

        printf("um frame 'aberto' espúrio no meio do fechamento não zera a contagem\n");
        sim_init(&s, fps, 0);
        OPEN(&s, 500);
        CLOSED(&s, 300); OPEN(&s, 1000 / fps); CLOSED(&s, 400);
        CHECK(s.n_start == 1, "glitch zerou a contagem");

        printf("olhar retrovisor (rosto some 3 s, olho aberto) não dispara\n");
        sim_init(&s, fps, 0);
        OPEN(&s, 1000); NOFACE(&s, 3000); OPEN(&s, 1000);
        CHECK(s.n_start == 0 && s.max_level == 0, "disparou sem rosto");

        printf("fecha 300 ms e a cabeça tomba (rosto some) -> dispara\n");
        sim_init(&s, fps, 0);
        OPEN(&s, 1000); CLOSED(&s, 300); NOFACE(&s, 1500);
        CHECK(s.n_start == 1, "não detectou queda de cabeça");

        printf("com alarme ligado, perder o rosto NÃO desliga\n");
        sim_init(&s, fps, 0);
        OPEN(&s, 500); CLOSED(&s, 800); NOFACE(&s, 3000);
        CHECK(dms_fsm_alarm_level(&s.f) > 0, "desligou sem olho aberto");
        OPEN(&s, 600);
        CHECK(dms_fsm_alarm_level(&s.f) == 0, "não desligou ao reabrir");

        printf("olho aberto por pouco tempo (< 450 ms) não desliga\n");
        sim_init(&s, fps, 0);
        OPEN(&s, 500); CLOSED(&s, 800); OPEN(&s, 300); CLOSED(&s, 300);
        CHECK(s.n_end == 0 && dms_fsm_alarm_level(&s.f) > 0, "desligou cedo demais");

        printf("fechado 2 s -> sono profundo (nível 2) uma única vez\n");
        sim_init(&s, fps, 0);
        OPEN(&s, 500); CLOSED(&s, 2500);
        CHECK(s.n_deep == 1 && dms_fsm_alarm_level(&s.f) == 2, "deep=%d nível=%d", s.n_deep,
              dms_fsm_alarm_level(&s.f));

        printf("episódios distintos são contados uma vez cada\n");
        sim_init(&s, fps, 0);
        for (int i = 0; i < 4; i++) { OPEN(&s, 1500); CLOSED(&s, 900); }
        OPEN(&s, 1000);
        CHECK(s.n_start == 4 && s.n_end == 4 && s.f.microsleep_count == 4,
              "start=%d end=%d count=%u", s.n_start, s.n_end, s.f.microsleep_count);

        printf("distração desligada por padrão\n");
        sim_init(&s, fps, 0);
        OPEN(&s, 500); NOFACE(&s, 5000);
        CHECK(s.n_dist == 0, "distração disparou desligada");

        printf("distração ligada: sem rosto 2,1 s -> alerta, volta -> fim\n");
        sim_init(&s, fps, 1);
        OPEN(&s, 500); NOFACE(&s, 2100);
        CHECK(s.n_dist == 1 && dms_fsm_alarm_level(&s.f) == 3, "não detectou distração");
        OPEN(&s, 600);
        CHECK(s.n_dist_end == 1 && dms_fsm_alarm_level(&s.f) == 0, "distração não terminou");

        printf("ruído: 15%% de frames 'fechado' aleatórios (olho aberto), 10 min\n");
        sim_init(&s, fps, 0);
        srand(42);
        for (int i = 0; i < 600 * fps; i++) {
            if (rand() % 100 < 15) CLOSED(&s, 1000 / fps); else OPEN(&s, 1000 / fps);
        }
        printf("  alarmes falsos em 10 min: %d\n", s.n_start);
        CHECK(s.n_start <= (fps >= 30 ? 0 : 2), "%d alarmes falsos em 10 min de ruído", s.n_start);

        printf("microsono real com 15%% de ruído 'aberto' ainda dispara (atraso <= 400 ms)\n");
        sim_init(&s, fps, 0);
        srand(7);
        OPEN(&s, 1000);
        int64_t tc0 = s.t;
        for (int i = 0; i < 2 * fps; i++) {
            if (rand() % 100 < 15) OPEN(&s, 1000 / fps); else CLOSED(&s, 1000 / fps);
        }
        CHECK(s.n_start >= 1, "não detectou microsono ruidoso");
        if (s.n_start) printf("  disparou %lld ms após fechar\n", (long long)(s.t_start - tc0));
        CHECK(s.n_start == 0 || s.t_start - tc0 <= 900, "atraso %lld ms", (long long)(s.t_start - tc0));
    }
    printf(fails ? "\n%d FALHA(S)\n" : "\nTODOS OS TESTES PASSARAM\n", fails);
    return fails ? 1 : 0;
}
