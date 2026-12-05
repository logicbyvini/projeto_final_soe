#define _GNU_SOURCE
#include "buzzer.h"

#include <errno.h>
#include <sched.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

typedef struct { int on_ms, off_ms, freq_hz; } tone_step_t;

/* ---- Padrões sonoros -----------------------------------------------------
 * Microsono: três bipes curtos e agudos + pausa curta (~0,65 s por ciclo).
 *   Cadência rápida é mais "alarmante" que um apito contínuo e não satura.
 * Sono profundo (> 1,5 s de olho fechado): sirene quase contínua alternando
 *   dois tons (no ativo: ligado ~90% do tempo).
 * Distração: bipe lento, menos agressivo.
 * Frequências (só no PASSIVO): 2-3 kHz é a ressonância típica de buzzers
 *   de 12 mm, onde eles soam mais alto.
 */
static const tone_step_t PAT_MICROSLEEP[] = { {90, 60, 2700}, {90, 60, 2700}, {90, 260, 2000} };
static const tone_step_t PAT_DEEP[]       = { {450, 50, 3000}, {450, 50, 2200} };
static const tone_step_t PAT_DISTRACT[]   = { {200, 300, 1800} };

#define N_OF(a) ((int)(sizeof(a) / sizeof((a)[0])))

static void ts_add_ns(struct timespec *t, long ns)
{
    t->tv_nsec += ns;
    while (t->tv_nsec >= 1000000000L) { t->tv_nsec -= 1000000000L; t->tv_sec++; }
}

/* Espera até ms ou até o nível mudar. Retorna 1 se o nível continua igual. */
static int wait_while_level(buzzer_t *b, int lvl, int ms)
{
    if (ms <= 0) return atomic_load(&b->level) == lvl;
    struct timespec dl;
    clock_gettime(CLOCK_MONOTONIC, &dl);
    ts_add_ns(&dl, (long)ms * 1000000L);
    pthread_mutex_lock(&b->mtx);
    while (atomic_load(&b->running) && atomic_load(&b->level) == lvl) {
        if (pthread_cond_timedwait(&b->cv, &b->mtx, &dl) == ETIMEDOUT) break;
    }
    pthread_mutex_unlock(&b->mtx);
    return atomic_load(&b->running) && atomic_load(&b->level) == lvl;
}

/* Onda quadrada por software (buzzer passivo). Aborta se o nível mudar. */
static int play_tone(buzzer_t *b, int lvl, int freq, int ms)
{
    if (freq <= 0) freq = 2700;
    const long half_ns = 500000000L / freq;
    struct timespec t, end;
    clock_gettime(CLOCK_MONOTONIC, &t);
    end = t;
    ts_add_ns(&end, (long)ms * 1000000L);
    int v = 1;
    while (atomic_load(&b->running) && atomic_load(&b->level) == lvl) {
        gpio_out_write(&b->gpio, v);
        v ^= 1;
        ts_add_ns(&t, half_ns);
        if (t.tv_sec > end.tv_sec || (t.tv_sec == end.tv_sec && t.tv_nsec >= end.tv_nsec)) break;
        clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &t, NULL);
    }
    gpio_out_write(&b->gpio, 0);
    return atomic_load(&b->running) && atomic_load(&b->level) == lvl;
}

static int play_on(buzzer_t *b, int lvl, const tone_step_t *s)
{
    if (b->kind == BUZZER_PASSIVE) return play_tone(b, lvl, s->freq_hz, s->on_ms);
    gpio_out_write(&b->gpio, 1);
    int same = wait_while_level(b, lvl, s->on_ms);
    gpio_out_write(&b->gpio, 0);
    return same;
}

static void *buzzer_thread(void *arg)
{
    buzzer_t *b = (buzzer_t *)arg;
    while (atomic_load(&b->running)) {
        int lvl = atomic_load(&b->level);
        if (lvl == ALARM_OFF) {
            gpio_out_write(&b->gpio, 0);
            pthread_mutex_lock(&b->mtx);
            while (atomic_load(&b->running) && atomic_load(&b->level) == ALARM_OFF)
                pthread_cond_wait(&b->cv, &b->mtx);
            pthread_mutex_unlock(&b->mtx);
            continue;
        }
        const tone_step_t *pat; int n;
        switch (lvl) {
        case ALARM_DEEP:     pat = PAT_DEEP;       n = N_OF(PAT_DEEP);       break;
        case ALARM_DISTRACT: pat = PAT_DISTRACT;   n = N_OF(PAT_DISTRACT);   break;
        default:             pat = PAT_MICROSLEEP; n = N_OF(PAT_MICROSLEEP); break;
        }
        for (int i = 0; i < n; i++) {
            if (!play_on(b, lvl, &pat[i])) break;              /* nível mudou */
            if (!wait_while_level(b, lvl, pat[i].off_ms)) break;
        }
    }
    gpio_out_write(&b->gpio, 0);
    return NULL;
}

int buzzer_start(buzzer_t *b, int pin, buzzer_kind_t kind, int simulate, int rt_prio)
{
    memset(b, 0, sizeof(*b));
    b->kind = kind;
    if (gpio_out_open(&b->gpio, pin, simulate) != 0) return -1;
    atomic_init(&b->level, ALARM_OFF);
    atomic_init(&b->running, 1);

    pthread_condattr_t ca;
    pthread_condattr_init(&ca);
    pthread_condattr_setclock(&ca, CLOCK_MONOTONIC);
    pthread_cond_init(&b->cv, &ca);
    pthread_condattr_destroy(&ca);
    pthread_mutex_init(&b->mtx, NULL);

    if (pthread_create(&b->th, NULL, buzzer_thread, b) != 0) {
        gpio_out_close(&b->gpio);
        return -1;
    }
    b->started = 1;
    pthread_setname_np(b->th, "gpio_thread");
    if (rt_prio > 0) {
        struct sched_param sp = { .sched_priority = rt_prio };
        int e = pthread_setschedparam(b->th, SCHED_FIFO, &sp);
        if (e) fprintf(stderr, "[buzzer] sem SCHED_FIFO (%s) - segue com prioridade normal\n", strerror(e));
        else   fprintf(stderr, "[buzzer] gpio_thread em SCHED_FIFO prio %d\n", rt_prio);
    }
    fprintf(stderr, "[buzzer] pronto: GPIO%d, buzzer %s\n", pin,
            kind == BUZZER_PASSIVE ? "PASSIVO (tom por software)" : "ATIVO (liga/desliga)");
    return 0;
}

void buzzer_set_level(buzzer_t *b, int level)
{
    if (!b->started) return;
    if (atomic_load(&b->level) == level) return;
    pthread_mutex_lock(&b->mtx);
    atomic_store(&b->level, level);
    pthread_cond_broadcast(&b->cv);
    pthread_mutex_unlock(&b->mtx);
    if (b->gpio.sim)
        fprintf(stderr, "[buzzer] nível -> %d (%s)\n", level,
                level == ALARM_OFF ? "silêncio" : level == ALARM_MICROSLEEP ? "microsono" :
                level == ALARM_DEEP ? "sono profundo" : "distração");
}

void buzzer_beep_once(buzzer_t *b, int ms)
{
    tone_step_t s = { ms, 0, 2700 };
    if (b->kind == BUZZER_PASSIVE) {
        const long half_ns = 500000000L / s.freq_hz;
        struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t);
        long cycles = (long)ms * s.freq_hz / 1000;
        for (long i = 0; i < 2 * cycles; i++) {
            gpio_out_write(&b->gpio, (int)(i & 1) ^ 1);
            ts_add_ns(&t, half_ns);
            clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &t, NULL);
        }
    } else {
        gpio_out_write(&b->gpio, 1);
        struct timespec d = { ms / 1000, (long)(ms % 1000) * 1000000L };
        nanosleep(&d, NULL);
    }
    gpio_out_write(&b->gpio, 0);
}

void buzzer_stop(buzzer_t *b)
{
    if (!b->started) return;
    pthread_mutex_lock(&b->mtx);
    atomic_store(&b->level, ALARM_OFF);
    atomic_store(&b->running, 0);
    pthread_cond_broadcast(&b->cv);
    pthread_mutex_unlock(&b->mtx);
    pthread_join(b->th, NULL);
    gpio_out_write(&b->gpio, 0);
    gpio_out_close(&b->gpio);
    pthread_cond_destroy(&b->cv);
    pthread_mutex_destroy(&b->mtx);
    b->started = 0;
}
