#define _GNU_SOURCE
#include "telemetry.h"

#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <poll.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

#define TQ_CAP   1024
#define TQ_LINE  384

static struct {
    telemetry_config_t cfg;
    char      q[TQ_CAP][TQ_LINE];
    uint64_t  head, logged, tail;    /* head <= logged <= tail (contadores) */
    uint64_t  dropped;
    int       stop;
    int       started;
    pthread_t th;
    pthread_mutex_t mtx;
    pthread_cond_t  cv;
} T;

/* ------------------------------------------------------------------------ */

static void iso_now(char *out, size_t n)
{
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    struct tm tm;
    localtime_r(&ts.tv_sec, &tm);
    char base[24], tz[8] = "+0000";
    strftime(base, sizeof base, "%Y-%m-%dT%H:%M:%S", &tm);
    strftime(tz, sizeof tz, "%z", &tm);              /* -0300 */
    snprintf(out, n, "%s.%03ld%.3s:%.2s", base, ts.tv_nsec / 1000000L, tz, tz + 3);
}

void telemetry_push(const dms_event_t *ev, int buzzer_on)
{
    if (!T.started) return;
    char ts[64], ear[16];
    iso_now(ts, sizeof ts);
    if (ev->ear >= 0.f) snprintf(ear, sizeof ear, "%.3f", ev->ear);
    else                snprintf(ear, sizeof ear, "null");

    pthread_mutex_lock(&T.mtx);
    if (T.tail - T.head >= TQ_CAP) {      /* fila cheia: descarta o mais antigo */
        T.head++;
        if (T.logged < T.head) T.logged = T.head;
        T.dropped++;
    }
    char line[TQ_LINE];
    snprintf(line, sizeof line,
             "{\"dispositivo\":\"%s\",\"evento\":\"%s\",\"timestamp\":\"%s\","
             "\"duracao\":%.2f,\"ocorrencias\":%u,\"ear\":%s,\"buzzer\":%s,\"metodo\":\"%s\"}\n",
             T.cfg.device_id, dms_event_name(ev->type), ts, ev->duration_s, ev->count,
             ear, buzzer_on ? "true" : "false", T.cfg.method);
    memcpy(T.q[T.tail % TQ_CAP], line, TQ_LINE);
    T.tail++;
    pthread_cond_signal(&T.cv);
    pthread_mutex_unlock(&T.mtx);
}

unsigned telemetry_pending(void)
{
    pthread_mutex_lock(&T.mtx);
    unsigned n = (unsigned)(T.tail - T.head);
    pthread_mutex_unlock(&T.mtx);
    return n;
}

/* ------------------------------------------------------------------------ */

static int tcp_connect(const char *host, int port, int timeout_ms)
{
    char ps[8];
    snprintf(ps, sizeof ps, "%d", port);
    struct addrinfo hints, *res = NULL;
    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    if (getaddrinfo(host, ps, &hints, &res) != 0 || !res) return -1;

    int fd = -1;
    for (struct addrinfo *a = res; a; a = a->ai_next) {
        fd = socket(a->ai_family, a->ai_socktype | SOCK_CLOEXEC, a->ai_protocol);
        if (fd < 0) continue;
        int fl = fcntl(fd, F_GETFL, 0);
        fcntl(fd, F_SETFL, fl | O_NONBLOCK);
        int r = connect(fd, a->ai_addr, a->ai_addrlen);
        if (r < 0 && errno == EINPROGRESS) {
            struct pollfd p = { .fd = fd, .events = POLLOUT };
            int soerr = 0; socklen_t sl = sizeof soerr;
            if (poll(&p, 1, timeout_ms) == 1 &&
                getsockopt(fd, SOL_SOCKET, SO_ERROR, &soerr, &sl) == 0 && soerr == 0)
                r = 0;
        }
        if (r == 0) {
            fcntl(fd, F_SETFL, fl);                          /* volta a bloqueante */
            struct timeval tv = { 2, 0 };                    /* mas com timeout */
            setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
            break;
        }
        close(fd);
        fd = -1;
    }
    freeaddrinfo(res);
    return fd;
}

static int send_all(int fd, const char *s, size_t n)
{
    while (n > 0) {
        ssize_t k = send(fd, s, n, MSG_NOSIGNAL);
        if (k < 0) { if (errno == EINTR) continue; return -1; }
        s += k; n -= (size_t)k;
    }
    return 0;
}

static void *telemetry_thread(void *arg)
{
    (void)arg;
    const int use_net = T.cfg.host[0] != 0;
    int fd = -1;
    int64_t next_try = 0;
    FILE *log = NULL;
    if (T.cfg.log_path[0]) {
        log = fopen(T.cfg.log_path, "a");
        if (!log) fprintf(stderr, "[telemetria] não abriu log %s: %s\n", T.cfg.log_path, strerror(errno));
    }
    char line[TQ_LINE];

    for (;;) {
        pthread_mutex_lock(&T.mtx);
        while (!T.stop && T.logged == T.tail &&
               !(use_net && T.head < T.tail && dms_now_ms() >= next_try)) {
            struct timespec dl;
            clock_gettime(CLOCK_MONOTONIC, &dl);
            dl.tv_sec += 1;
            pthread_cond_timedwait(&T.cv, &T.mtx, &dl);
        }
        int stopping = T.stop;
        /* 1) log local de tudo que ainda não foi gravado */
        while (T.logged < T.tail) {
            memcpy(line, T.q[T.logged % TQ_CAP], TQ_LINE);
            T.logged++;
            if (!use_net) T.head = T.logged;
            pthread_mutex_unlock(&T.mtx);
            if (log) { fputs(line, log); fflush(log); }
            fprintf(stderr, "[evento] %s", line);
            pthread_mutex_lock(&T.mtx);
        }
        pthread_mutex_unlock(&T.mtx);

        /* 2) envio TCP */
        if (use_net && dms_now_ms() >= next_try) {
            for (;;) {
                pthread_mutex_lock(&T.mtx);
                if (T.head >= T.tail) { pthread_mutex_unlock(&T.mtx); break; }
                uint64_t idx = T.head;
                memcpy(line, T.q[idx % TQ_CAP], TQ_LINE);
                pthread_mutex_unlock(&T.mtx);

                if (fd < 0) {
                    fd = tcp_connect(T.cfg.host, T.cfg.port, 2000);
                    if (fd < 0) {
                        next_try = dms_now_ms() + 5000;
                        fprintf(stderr, "[telemetria] servidor %s:%d indisponível; %u evento(s) pendente(s)\n",
                                T.cfg.host, T.cfg.port, telemetry_pending());
                        break;
                    }
                    fprintf(stderr, "[telemetria] conectado a %s:%d\n", T.cfg.host, T.cfg.port);
                }
                if (send_all(fd, line, strlen(line)) != 0) {
                    close(fd); fd = -1;
                    next_try = dms_now_ms() + 2000;
                    break;
                }
                pthread_mutex_lock(&T.mtx);
                if (T.head == idx) T.head++;     /* pode ter sido descartado na fila cheia */
                pthread_mutex_unlock(&T.mtx);
            }
        }
        if (stopping) break;
    }
    if (fd >= 0) close(fd);
    if (log) fclose(log);
    return NULL;
}

int telemetry_start(const telemetry_config_t *cfg)
{
    memset(&T, 0, sizeof T);
    T.cfg = *cfg;
    for (char *p = T.cfg.device_id; *p; p++) if (*p == '"' || *p == '\\') *p = '_';
    pthread_condattr_t ca;
    pthread_condattr_init(&ca);
    pthread_condattr_setclock(&ca, CLOCK_MONOTONIC);
    pthread_cond_init(&T.cv, &ca);
    pthread_condattr_destroy(&ca);
    pthread_mutex_init(&T.mtx, NULL);
    if (pthread_create(&T.th, NULL, telemetry_thread, NULL) != 0) return -1;
    pthread_setname_np(T.th, "server_comm");
    T.started = 1;
    if (cfg->host[0]) fprintf(stderr, "[telemetria] servidor %s:%d\n", cfg->host, cfg->port);
    else              fprintf(stderr, "[telemetria] sem servidor (só log local)\n");
    return 0;
}

void telemetry_stop(void)
{
    if (!T.started) return;
    pthread_mutex_lock(&T.mtx);
    T.stop = 1;
    pthread_cond_broadcast(&T.cv);
    pthread_mutex_unlock(&T.mtx);
    pthread_join(T.th, NULL);
    T.started = 0;
}
