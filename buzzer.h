/*
 * buzzer.h - Thread de atuação (gpio_thread). Gera os padrões sonoros do
 * alarme no GPIO17 -> 1 kΩ -> BC547 -> buzzer 5 V.
 *
 * Dois tipos de buzzer:
 *   ACTIVE  : tem oscilador interno; apita sozinho com nível alto DC.
 *             O "som" é feito ligando/desligando (cadência dos bipes).
 *   PASSIVE : é só um transdutor; precisa de onda quadrada na frequência
 *             do tom. A thread gera o tom por software nos registradores.
 * Teste rápido: ligue o buzzer direto em 5 V. Se apitar, é ATIVO.
 */
#ifndef BUZZER_H
#define BUZZER_H

#include <pthread.h>
#include <stdatomic.h>
#include "gpio_rpi.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum { BUZZER_ACTIVE = 0, BUZZER_PASSIVE = 1 } buzzer_kind_t;

enum {
    ALARM_OFF        = 0,
    ALARM_MICROSLEEP = 1,  /* bi-bi-biiip rápido e repetido      */
    ALARM_DEEP       = 2,  /* sirene quase contínua (> 1,5 s)    */
    ALARM_DISTRACT   = 3   /* bipe lento                          */
};

typedef struct {
    gpio_out_t      gpio;
    buzzer_kind_t   kind;
    pthread_t       th;
    pthread_mutex_t mtx;
    pthread_cond_t  cv;
    atomic_int      level;
    atomic_int      running;
    int             started;
} buzzer_t;

int  buzzer_start(buzzer_t *b, int bcm_pin, buzzer_kind_t kind, int simulate, int rt_prio);
void buzzer_set_level(buzzer_t *b, int level);     /* não bloqueia */
void buzzer_beep_once(buzzer_t *b, int ms);         /* autoteste, chamar antes do alarme */
void buzzer_stop(buzzer_t *b);                      /* desliga e libera GPIO */

#ifdef __cplusplus
}
#endif

#endif
