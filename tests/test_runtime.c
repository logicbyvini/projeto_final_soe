/* Testes de runtime: buzzer (GPIO simulado), buffer circular e telemetria
 * com servidor TCP que fica fora do ar e depois volta. */
#define _GNU_SOURCE
#include <arpa/inet.h>
#include <netinet/in.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#include "buzzer.h"
#include "frame_ring.h"
#include "telemetry.h"

static int fails = 0;
#define CHECK(cond, ...) do { if (!(cond)) { fails++; printf("  FALHOU: " __VA_ARGS__); printf("\n"); } } while (0)

static void msleep(int ms) { usleep(ms * 1000); }

static int count_edges(buzzer_t *b, int ms, int *on_ms)
{
    int edges = 0, prev = b->gpio.level, on = 0;
    for (int i = 0; i < ms; i++) {
        int l = b->gpio.level;
        if (l && !prev) edges++;
        on += l;
        prev = l;
        msleep(1);
    }
    if (on_ms) *on_ms = on;
    return edges;
}

/* ---------------------------------------------------------------------- */
static int srv_port = 0;
static int srv_lines = 0;
static char srv_last[4096];

static void *server_thread(void *arg)
{
    int ls = *(int *)arg;
    int c = accept(ls, NULL, NULL);
    if (c < 0) return NULL;
    char buf[4096]; size_t used = 0;
    for (;;) {
        ssize_t k = recv(c, buf + used, sizeof buf - 1 - used, 0);
        if (k <= 0) break;
        used += (size_t)k; buf[used] = 0;
        char *nl;
        while ((nl = strchr(buf, '\n'))) {
            *nl = 0;
            snprintf(srv_last, sizeof srv_last, "%s", buf);
            __atomic_add_fetch(&srv_lines, 1, __ATOMIC_SEQ_CST);
            memmove(buf, nl + 1, used - (size_t)(nl + 1 - buf) + 1);
            used -= (size_t)(nl + 1 - buf);
        }
    }
    close(c);
    return NULL;
}

int main(void)
{
    /* ---- buzzer --------------------------------------------------------- */
    printf("buzzer ativo: padrões e latência de liga/desliga\n");
    buzzer_t b;
    CHECK(buzzer_start(&b, 17, BUZZER_ACTIVE, 1, 0) == 0, "buzzer_start");
    CHECK(count_edges(&b, 300, NULL) == 0, "apitou em silêncio");

    int64_t t0 = dms_now_ms();
    buzzer_set_level(&b, ALARM_MICROSLEEP);
    int waited = 0;
    while (!b.gpio.level && waited < 50) { msleep(1); waited++; }
    printf("  latência set_level -> GPIO alto: ~%d ms\n", (int)(dms_now_ms() - t0));
    CHECK(waited < 10, "GPIO demorou %d ms para subir", waited);
    int on1; int e1 = count_edges(&b, 1300, &on1);
    printf("  microsono: %d bipes em 1,3 s, ligado %d ms\n", e1, on1);
    CHECK(e1 >= 5 && e1 <= 7, "esperava ~6 bipes, veio %d", e1);

    buzzer_set_level(&b, ALARM_DEEP);
    int on2; int e2 = count_edges(&b, 1000, &on2);
    printf("  sono profundo: %d pulsos em 1 s, ligado %d ms\n", e2, on2);
    CHECK(on2 > 750, "sirene deveria ficar ligada ~90%% (ficou %d ms)", on2);

    buzzer_set_level(&b, ALARM_OFF);
    waited = 0;
    while (b.gpio.level && waited < 50) { msleep(1); waited++; }
    CHECK(waited < 10, "GPIO demorou %d ms para descer", waited);
    CHECK(count_edges(&b, 300, NULL) == 0, "continuou apitando após OFF");
    buzzer_stop(&b);

    printf("buzzer passivo: tom por software\n");
    CHECK(buzzer_start(&b, 17, BUZZER_PASSIVE, 1, 0) == 0, "buzzer_start passivo");
    buzzer_set_level(&b, ALARM_DEEP);
    int on3; int e3 = count_edges(&b, 200, &on3);
    printf("  bordas vistas em 200 ms (amostragem 1 ms, tom ~2-3 kHz): %d\n", e3);
    CHECK(e3 > 20, "sem oscilação no modo passivo");
    buzzer_set_level(&b, ALARM_OFF);
    msleep(20);
    CHECK(b.gpio.level == 0, "GPIO ficou alto");
    buzzer_stop(&b);

    /* ---- buffer circular ------------------------------------------------- */
    printf("frame_ring: consumidor pega sempre o mais novo\n");
    frame_ring_t r;
    frame_ring_init(&r, 4, 2);
    uint8_t f[8], out[8]; int64_t ts;
    for (int i = 1; i <= 10; i++) { memset(f, i, 8); frame_ring_push(&r, f, i); }
    CHECK(frame_ring_pop_latest(&r, out, &ts, 10) == 1 && out[0] == 10 && ts == 10, "não pegou o mais novo");
    CHECK(r.dropped == 9, "descartados=%llu", (unsigned long long)r.dropped);
    CHECK(frame_ring_pop_latest(&r, out, &ts, 20) == 0, "deveria dar timeout");
    frame_ring_close(&r);
    CHECK(frame_ring_pop_latest(&r, out, &ts, 20) == -1, "close não acordou");
    frame_ring_destroy(&r);

    /* ---- telemetria ------------------------------------------------------ */
    printf("telemetria: servidor fora do ar -> fila -> servidor volta -> entrega\n");
    int ls = socket(AF_INET, SOCK_STREAM, 0);
    int one = 1; setsockopt(ls, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    struct sockaddr_in a = { .sin_family = AF_INET, .sin_addr.s_addr = htonl(INADDR_LOOPBACK) };
    bind(ls, (struct sockaddr *)&a, sizeof a);
    socklen_t al = sizeof a; getsockname(ls, (struct sockaddr *)&a, &al);
    srv_port = ntohs(a.sin_port);       /* porta reservada, mas ainda sem listen() */

    telemetry_config_t tc; memset(&tc, 0, sizeof tc);
    snprintf(tc.device_id, sizeof tc.device_id, "DMS_TESTE");
    snprintf(tc.host, sizeof tc.host, "127.0.0.1");
    tc.port = srv_port;
    snprintf(tc.log_path, sizeof tc.log_path, "/tmp/dms_test_log.jsonl");
    snprintf(tc.method, sizeof tc.method, "lbf");
    unlink(tc.log_path);
    telemetry_start(&tc);

    int64_t tp = dms_now_ms();
    for (unsigned i = 1; i <= 3; i++) {
        dms_event_t ev = { EV_MICROSLEEP_START, 0, 0.5f + i * 0.1f, i, 0.12f };
        telemetry_push(&ev, 1);
    }
    CHECK(dms_now_ms() - tp < 5, "telemetry_push bloqueou");
    msleep(1500);
    CHECK(telemetry_pending() == 3, "pendentes=%u (esperava 3 com servidor fora)", telemetry_pending());

    listen(ls, 1);
    pthread_t st; pthread_create(&st, NULL, server_thread, &ls);
    for (int i = 0; i < 80 && __atomic_load_n(&srv_lines, __ATOMIC_SEQ_CST) < 3; i++) msleep(100);
    CHECK(srv_lines == 3, "servidor recebeu %d linhas", srv_lines);
    CHECK(telemetry_pending() == 0, "ainda pendente %u", telemetry_pending());
    printf("  última mensagem: %s\n", srv_last);
    CHECK(strstr(srv_last, "\"evento\":\"MICROSONO\"") && strstr(srv_last, "\"ocorrencias\":3"),
          "JSON inesperado");
    telemetry_stop();
    shutdown(ls, SHUT_RDWR); close(ls);
    pthread_join(st, NULL);

    FILE *lf = fopen(tc.log_path, "r");
    int nlines = 0; char line[512];
    while (lf && fgets(line, sizeof line, lf)) nlines++;
    if (lf) fclose(lf);
    CHECK(nlines == 3, "log local tem %d linhas", nlines);

    printf(fails ? "\n%d FALHA(S)\n" : "\nTODOS OS TESTES PASSARAM\n", fails);
    return fails ? 1 : 0;
}
