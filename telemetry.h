/*
 * telemetry.h - server_comm_thread (RF08, RF09, RNF03).
 *
 * - Todo evento vira uma linha JSON gravada no log local (JSON Lines).
 * - Se houver servidor configurado, a mesma linha é enviada por TCP
 *   (uma linha JSON terminada em '\n' por evento).
 * - Sem rede: eventos ficam numa fila em RAM e são reenviados quando a
 *   conexão voltar. Nada disso roda nas threads de captura/visão/alarme:
 *   telemetry_push() só copia o evento e sinaliza (nunca bloqueia em rede).
 */
#ifndef TELEMETRY_H
#define TELEMETRY_H

#include "drowsiness.h"

typedef struct {
    char device_id[32];
    char host[128];            /* vazio = só log local */
    int  port;
    char log_path[256];        /* vazio = sem log local */
    char method[8];            /* "haar" | "lbf" */
} telemetry_config_t;

int  telemetry_start(const telemetry_config_t *cfg);
void telemetry_push(const dms_event_t *ev, int buzzer_on);
void telemetry_stop(void);     /* tenta esvaziar a fila por até ~1 s */
unsigned telemetry_pending(void);

#endif
