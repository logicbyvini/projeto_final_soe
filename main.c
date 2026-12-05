/*
 * main.c - DMS: detecção de microsono na Raspberry Pi 3 + SmartCam S600.
 *
 * Threads (RF10, padrão produtor-consumidor):
 *   capture_thread    V4L2 YUYV -> cinza -> frame_ring           (produtor)
 *   processing_thread frame mais recente -> visão -> máquina de estados
 *                     -> nível do alarme (buzzer) + eventos       (consumidor)
 *   gpio_thread       padrões sonoros no GPIO17 (buzzer.c, SCHED_FIFO)
 *   server_comm       log local + TCP (telemetry.c), nunca bloqueia as outras
 *   main              espera SIGINT/SIGTERM e encerra tudo com o buzzer desligado
 */
#define _GNU_SOURCE
#include <errno.h>
#include <getopt.h>
#include <pthread.h>
#include <signal.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "buzzer.h"
#include "capture_v4l2.h"
#include "drowsiness.h"
#include "frame_ring.h"
#include "telemetry.h"
#include "vision_detector.h"

typedef enum { CAP_AUTO = 0, CAP_V4L2, CAP_OPENCV } capture_mode_t;

typedef struct {
    char            device[64];
    int             width, height, fps;
    capture_mode_t  capture;
    vision_config_t vis;
    dms_params_t    fsm;
    int             gpio_pin;
    buzzer_kind_t   buzzer_kind;
    int             sim;
    int             rt_prio;
    int             selftest;
    telemetry_config_t tel;
    int             stats_s;
} app_config_t;

static app_config_t  C;
static frame_ring_t  g_ring;
static buzzer_t      g_buzzer;
static atomic_int    g_running = 1;
static atomic_ullong g_captured = 0;
static pthread_t     g_main_thread;

/* ======================================================================== */
static void usage(const char *p)
{
    printf(
"Uso: %s [opções]\n"
"\n"
"Câmera:\n"
"  --device DEV          dispositivo V4L2 (/dev/video0)\n"
"  --size WxH            resolução (640x480)       --fps N (30)\n"
"  --capture MODO        auto | v4l2 | opencv (auto: YUYV cru, senão MJPEG/OpenCV)\n"
"Visão:\n"
"  --method M            auto | lbf | haar (auto)\n"
"  --lbf-model ARQ       lbfmodel.yaml (procura em ./models por padrão)\n"
"  --face-cascade ARQ    --profile-cascade ARQ    --eye-cascade ARQ\n"
"  --face-scale F        redução p/ achar rosto (0.5)   --face-min PX (90)\n"
"  --face-neighbors N    (4)      --eye-neighbors N (3; maior = menos olho falso)\n"
"  --eye-band-top F     (0.16)   --eye-band-height F (0.42; modo haar)\n"
"  --ear-close F         limiar absoluto sem calibração (0.20) --ear-open F (0.24)\n"
"  --ear-close-ratio F   fração do EAR base para fechar (0.78) --ear-open-ratio F (0.82)\n"
"  --no-calib            não adapta o limiar ao EAR base do motorista (modo lbf)\n"
"Decisão:\n"
"  --close-ms N          olho fechado por >= N ms = microsono (2000, RF04)\n"
"  --deep-ms N           >= N ms = sono profundo / sirene (2000)\n"
"  --open-ms N           olho aberto por N ms desliga o alarme (450, RF07)\n"
"  --grace-ms N          rosto sumindo logo após fechar ainda conta (400)\n"
"  --distraction         liga detecção de distração (RF05; desligada por padrão)\n"
"  --distraction-ms N    (2000)   --yaw F (0.65, só modo lbf)\n"
"Buzzer:\n"
"  --gpio N              pino BCM (17 = pino físico 11)\n"
"  --buzzer TIPO         active | passive (passive)\n"
"  --sim                 não mexe no GPIO, só imprime (para testar no PC)\n"
"  --rt-prio N           prioridade SCHED_FIFO da gpio_thread (80; 0 = normal)\n"
"  --selftest            bipe curto ao iniciar\n"
"Telemetria:\n"
"  --server HOST:PORTA   envia eventos JSON por TCP\n"
"  --id NOME             id do veículo (DMS_001)\n"
"  --log ARQ             log local JSON Lines (dms_eventos.jsonl)\n"
"Debug:\n"
"  --show                janela com rosto/olhos (precisa de X/Wayland)\n"
"  --stats N             imprime estatísticas a cada N s (5; 0 = nunca)\n",
    p);
}

static void defaults(app_config_t *c)
{
    memset(c, 0, sizeof(*c));
    snprintf(c->device, sizeof c->device, "/dev/video0");
    c->width = 640; c->height = 480; c->fps = 30;
    c->capture = CAP_AUTO;
    c->vis.method = VISION_AUTO;
    c->vis.face_scale = 0.65f;
    c->vis.face_min_px = 90;
    c->vis.face_min_neighbors = 3;
    c->vis.eye_min_neighbors = 3;
    c->vis.eye_band_top = 0.16f;
    c->vis.eye_band_height = 0.42f;
    c->vis.ear_close = 0.20f;
    c->vis.ear_open = 0.24f;
    c->vis.ear_close_ratio = 0.78f;
    c->vis.ear_open_ratio = 0.82f;
    c->vis.calibrate = 1;
    c->vis.calib_ms = 4000;
    c->vis.yaw_thr = 0.65f;
    dms_params_default(&c->fsm);
    c->gpio_pin = 17;
    c->buzzer_kind = BUZZER_PASSIVE;
    c->rt_prio = 80;
    snprintf(c->tel.device_id, sizeof c->tel.device_id, "DMS_001");
    snprintf(c->tel.log_path, sizeof c->tel.log_path, "dms_eventos.jsonl");
    c->stats_s = 5;
}

static void copy_str(char *dst, size_t n, const char *src) { snprintf(dst, n, "%s", src); }

static int parse_args(app_config_t *c, int argc, char **argv)
{
    enum { O_DEV = 256, O_SIZE, O_FPS, O_CAP, O_METHOD, O_LBF, O_FCASC, O_PCASC, O_ECASC, O_FSCALE,
           O_FMIN, O_FNB, O_ENB, O_EYETOP, O_EYEHEIGHT, O_EARC, O_EARO, O_EARC_RATIO, O_EARO_RATIO, O_NOCAL, O_CLOSE, O_DEEP, O_OPEN, O_GRACE,
           O_DIST, O_DISTMS, O_YAW, O_GPIO, O_BUZ, O_SIM, O_RT, O_SELF, O_SERVER, O_ID,
           O_LOG, O_SHOW, O_STATS };
    static const struct option opts[] = {
        {"device", 1, 0, O_DEV}, {"size", 1, 0, O_SIZE}, {"fps", 1, 0, O_FPS},
        {"capture", 1, 0, O_CAP}, {"method", 1, 0, O_METHOD}, {"lbf-model", 1, 0, O_LBF},
        {"face-cascade", 1, 0, O_FCASC}, {"profile-cascade", 1, 0, O_PCASC}, {"eye-cascade", 1, 0, O_ECASC},
        {"face-scale", 1, 0, O_FSCALE}, {"face-min", 1, 0, O_FMIN},
        {"face-neighbors", 1, 0, O_FNB}, {"eye-neighbors", 1, 0, O_ENB},
        {"eye-band-top", 1, 0, O_EYETOP}, {"eye-band-height", 1, 0, O_EYEHEIGHT},
        {"ear-close", 1, 0, O_EARC}, {"ear-open", 1, 0, O_EARO},
        {"ear-close-ratio", 1, 0, O_EARC_RATIO}, {"ear-open-ratio", 1, 0, O_EARO_RATIO},
        {"no-calib", 0, 0, O_NOCAL},
        {"close-ms", 1, 0, O_CLOSE}, {"deep-ms", 1, 0, O_DEEP}, {"open-ms", 1, 0, O_OPEN},
        {"grace-ms", 1, 0, O_GRACE}, {"distraction", 0, 0, O_DIST},
        {"distraction-ms", 1, 0, O_DISTMS}, {"yaw", 1, 0, O_YAW}, {"gpio", 1, 0, O_GPIO},
        {"buzzer", 1, 0, O_BUZ}, {"sim", 0, 0, O_SIM}, {"rt-prio", 1, 0, O_RT},
        {"selftest", 0, 0, O_SELF}, {"server", 1, 0, O_SERVER}, {"id", 1, 0, O_ID},
        {"log", 1, 0, O_LOG}, {"show", 0, 0, O_SHOW}, {"stats", 1, 0, O_STATS},
        {"help", 0, 0, 'h'}, {0, 0, 0, 0}
    };
    int o;
    while ((o = getopt_long(argc, argv, "h", opts, NULL)) != -1) {
        switch (o) {
        case O_DEV:    copy_str(c->device, sizeof c->device, optarg); break;
        case O_SIZE:   if (sscanf(optarg, "%dx%d", &c->width, &c->height) != 2) return -1; break;
        case O_FPS:    c->fps = atoi(optarg); break;
        case O_CAP:
            if (!strcmp(optarg, "v4l2")) c->capture = CAP_V4L2;
            else if (!strcmp(optarg, "opencv")) c->capture = CAP_OPENCV;
            else c->capture = CAP_AUTO;
            break;
        case O_METHOD:
            if (!strcmp(optarg, "lbf")) c->vis.method = VISION_LBF;
            else if (!strcmp(optarg, "haar")) c->vis.method = VISION_HAAR;
            else c->vis.method = VISION_AUTO;
            break;
        case O_LBF:    copy_str(c->vis.lbf_model, sizeof c->vis.lbf_model, optarg); break;
        case O_FCASC:  copy_str(c->vis.face_cascade, sizeof c->vis.face_cascade, optarg); break;
        case O_PCASC:  copy_str(c->vis.profile_cascade, sizeof c->vis.profile_cascade, optarg); break;
        case O_ECASC:  copy_str(c->vis.eye_cascade, sizeof c->vis.eye_cascade, optarg); break;
        case O_FSCALE: c->vis.face_scale = (float)atof(optarg); break;
        case O_FMIN:   c->vis.face_min_px = atoi(optarg); break;
        case O_FNB:    c->vis.face_min_neighbors = atoi(optarg); break;
        case O_ENB:    c->vis.eye_min_neighbors = atoi(optarg); break;
        case O_EYETOP: c->vis.eye_band_top = (float)atof(optarg); break;
        case O_EYEHEIGHT: c->vis.eye_band_height = (float)atof(optarg); break;
        case O_EARC:   c->vis.ear_close = (float)atof(optarg); break;
        case O_EARO:   c->vis.ear_open = (float)atof(optarg); break;
        case O_EARC_RATIO: c->vis.ear_close_ratio = (float)atof(optarg); break;
        case O_EARO_RATIO: c->vis.ear_open_ratio = (float)atof(optarg); break;
        case O_NOCAL:  c->vis.calibrate = 0; break;
        case O_CLOSE:  c->fsm.close_ms = atoi(optarg); break;
        case O_DEEP:   c->fsm.deep_ms = atoi(optarg); break;
        case O_OPEN:   c->fsm.open_confirm_ms = atoi(optarg); break;
        case O_GRACE:  c->fsm.face_lost_grace_ms = atoi(optarg); break;
        case O_DIST:   c->fsm.distraction_enabled = 1; break;
        case O_DISTMS: c->fsm.distraction_ms = atoi(optarg); break;
        case O_YAW:    c->vis.yaw_thr = (float)atof(optarg); break;
        case O_GPIO:   c->gpio_pin = atoi(optarg); break;
        case O_BUZ:    c->buzzer_kind = !strcmp(optarg, "passive") ? BUZZER_PASSIVE : BUZZER_ACTIVE; break;
        case O_SIM:    c->sim = 1; break;
        case O_RT:     c->rt_prio = atoi(optarg); break;
        case O_SELF:   c->selftest = 1; break;
        case O_SERVER: {
            char *colon = strrchr(optarg, ':');
            if (!colon) return -1;
            *colon = 0;
            copy_str(c->tel.host, sizeof c->tel.host, optarg);
            c->tel.port = atoi(colon + 1);
            break;
        }
        case O_ID:     copy_str(c->tel.device_id, sizeof c->tel.device_id, optarg); break;
        case O_LOG:    copy_str(c->tel.log_path, sizeof c->tel.log_path, optarg); break;
        case O_SHOW:   c->vis.show = 1; break;
        case O_STATS:  c->stats_s = atoi(optarg); break;
        case 'h': usage(argv[0]); exit(0);
        default:  return -1;
        }
    }
    if (c->vis.ear_open < c->vis.ear_close) c->vis.ear_open = c->vis.ear_close + 0.02f;
    if (c->width <= 0 || c->height <= 0 || c->fps <= 0) return -1;
    return 0;
}

/* ======================================================================== */
static void sleep_ms(int ms)
{
    struct timespec d = { ms / 1000, (long)(ms % 1000) * 1000000L };
    while (nanosleep(&d, &d) == -1 && errno == EINTR) {}
}

static void fatal_stop(const char *why)
{
    fprintf(stderr, "[main] FATAL: %s\n", why);
    atomic_store(&g_running, 0);
    pthread_kill(g_main_thread, SIGTERM);
}

static void *capture_thread(void *arg)
{
    (void)arg;
    const int W = C.width, H = C.height;
    uint8_t *gray = (uint8_t *)malloc((size_t)W * H);
    if (!gray) { fatal_stop("sem memória (capture)"); return NULL; }
    int use_opencv = (C.capture == CAP_OPENCV);

    while (atomic_load(&g_running)) {
        v4l2cap_t v; vcap_t *oc = NULL;
        int opened = 0;
        if (!use_opencv) {
            int r = v4l2cap_open(&v, C.device, W, H, C.fps);
            if (r == 0) opened = 1;
            else if (r == -2 && C.capture == CAP_AUTO) {
                fprintf(stderr, "[captura] caindo para OpenCV/MJPEG\n");
                use_opencv = 1;
            }
        }
        if (!opened && use_opencv) {
            oc = vcap_open(C.device, W, H, C.fps);
            if (oc) { opened = 2; fprintf(stderr, "[captura] OpenCV VideoCapture em %s\n", C.device); }
        }
        if (!opened) {
            fprintf(stderr, "[captura] câmera indisponível; tentando de novo em 1 s\n");
            sleep_ms(1000);
            continue;
        }

        int fails = 0;
        while (atomic_load(&g_running)) {
            int r;
            if (opened == 1) r = v4l2cap_read_gray(&v, gray, 1000);
            else             r = vcap_read_gray(oc, gray, W, H) == 0 ? 0 : -1;
            if (r == 0) {
                frame_ring_push(&g_ring, gray, dms_now_ms());
                atomic_fetch_add(&g_captured, 1);
                fails = 0;
            } else if (r < 0 || ++fails > 3) {
                fprintf(stderr, "[captura] erro de leitura; reabrindo a câmera\n");
                break;
            }
        }
        if (opened == 1) v4l2cap_close(&v);
        else             vcap_close(oc);
        if (atomic_load(&g_running)) sleep_ms(500);
    }
    free(gray);
    return NULL;
}

static void *processing_thread(void *arg)
{
    vision_t *vis = (vision_t *)arg;
    const int W = C.width, H = C.height;
    uint8_t *gray = (uint8_t *)malloc((size_t)W * H);
    if (!gray) { fatal_stop("sem memória (processing)"); return NULL; }

    dms_fsm_t fsm;
    dms_fsm_init(&fsm, &C.fsm);

    int64_t stats_t0 = dms_now_ms(), last_frame_t = dms_now_ms();
    unsigned long long cap0 = atomic_load(&g_captured);
    unsigned n_proc = 0, n_face = 0, n_closed = 0;
    double proc_sum = 0;
    int warned_stall = 0;

    while (atomic_load(&g_running)) {
        int64_t t_frame;
        int r = frame_ring_pop_latest(&g_ring, gray, &t_frame, 1000);
        if (r < 0) break;
        if (r == 0) {
            if (!warned_stall && dms_now_ms() - last_frame_t > 3000) {
                fprintf(stderr, "[proc] sem frames há 3 s (câmera?) - estado do alarme mantido\n");
                warned_stall = 1;
            }
            continue;
        }
        warned_stall = 0;
        last_frame_t = dms_now_ms();

        vision_result_t vr;
        vision_process(vis, gray, W, H, t_frame, &vr);

        dms_event_t ev[2];
        int ne = dms_fsm_update(&fsm, t_frame, &vr, ev);
        int level = dms_fsm_alarm_level(&fsm);

        /* 1º o buzzer (caminho crítico, RNF01), depois o resto */
        buzzer_set_level(&g_buzzer, level);
        int64_t t_gpio = dms_now_ms();

        for (int i = 0; i < ne; i++) {
            telemetry_push(&ev[i], level != ALARM_OFF);
            if (ev[i].type == EV_MICROSLEEP_START || ev[i].type == EV_DISTRACTION_START)
                fprintf(stderr, "[proc] %s #%u: fechado/ausente %.2f s | latência frame->GPIO %lld ms\n",
                        dms_event_name(ev[i].type), ev[i].count, ev[i].duration_s,
                        (long long)(t_gpio - t_frame));
        }

        n_proc++;
        n_face += vr.face_found ? 1u : 0u;
        n_closed += vr.eye_state == EYE_CLOSED ? 1u : 0u;
        proc_sum += vr.proc_ms;

        if (C.vis.show) {
            char st[96];
            snprintf(st, sizeof st, "%s  (microsonos: %u)", dms_state_name(fsm.state), fsm.microsleep_count);
            vision_show(vis, gray, W, H, &vr, fsm.state != DMS_AWAKE ? st : NULL);
        }

        int64_t now = dms_now_ms();
        if (C.stats_s > 0 && now - stats_t0 >= (int64_t)C.stats_s * 1000) {
            double dt = (now - stats_t0) / 1000.0;
            unsigned long long cap = atomic_load(&g_captured);
            char earbuf[128] = "";
            if (vr.ear >= 0)
                snprintf(earbuf, sizeof earbuf,
                         " EAR=%.3f base=%.3f thr=%.3f/%.3f eye=%s yaw=%.2f%s",
                         vr.ear, vr.ear_baseline, vr.ear_close_thr, vr.ear_open_thr,
                         vr.eye_side == 0 ? "36-41" : vr.eye_side == 1 ? "42-47" : "?",
                         vr.yaw_ratio, vr.calibrating ? "(calib)" : "");
            fprintf(stderr, "[stats] cap %.1f fps | proc %.1f fps (%.1f ms/frame) | rosto %.0f%% | "
                            "fechado %.0f%% | descartados %llu | %s | microsonos %u%s\n",
                    (cap - cap0) / dt, n_proc / dt, n_proc ? proc_sum / n_proc : 0.0,
                    n_proc ? 100.0 * n_face / n_proc : 0.0, n_proc ? 100.0 * n_closed / n_proc : 0.0,
                    (unsigned long long)g_ring.dropped, dms_state_name(fsm.state),
                    fsm.microsleep_count, earbuf);
            stats_t0 = now; cap0 = cap; n_proc = n_face = n_closed = 0; proc_sum = 0;
        }
    }
    buzzer_set_level(&g_buzzer, ALARM_OFF);
    free(gray);
    return NULL;
}

/* ======================================================================== */
int main(int argc, char **argv)
{
    defaults(&C);
    if (parse_args(&C, argc, argv) != 0) { usage(argv[0]); return 2; }
    g_main_thread = pthread_self();

    /* SIGINT/SIGTERM só no main (sigwait); as outras threads herdam a máscara */
    sigset_t sigs;
    sigemptyset(&sigs);
    sigaddset(&sigs, SIGINT);
    sigaddset(&sigs, SIGTERM);
    pthread_sigmask(SIG_BLOCK, &sigs, NULL);

    fprintf(stderr, "[main] DMS iniciando | %s %dx%d@%d | fechado>=%d ms | abrir %d ms | GPIO%d\n",
            C.device, C.width, C.height, C.fps, C.fsm.close_ms, C.fsm.open_confirm_ms, C.gpio_pin);

    if (buzzer_start(&g_buzzer, C.gpio_pin, C.buzzer_kind, C.sim, C.rt_prio) != 0) {
        fprintf(stderr, "[main] falha no GPIO. Use --sim para testar fora da Raspberry.\n");
        return 1;
    }
    if (C.selftest) buzzer_beep_once(&g_buzzer, 80);

    vision_t *vis = vision_create(&C.vis);
    if (!vis) { buzzer_stop(&g_buzzer); return 1; }
    copy_str(C.tel.method, sizeof C.tel.method, vision_method_name(vis));

    if (frame_ring_init(&g_ring, C.width, C.height) != 0) {
        fprintf(stderr, "[main] sem memória para o buffer\n");
        return 1;
    }
    telemetry_start(&C.tel);

    pthread_t th_cap, th_proc;
    pthread_create(&th_proc, NULL, processing_thread, vis);
    pthread_setname_np(th_proc, "processing");
    pthread_create(&th_cap, NULL, capture_thread, NULL);
    pthread_setname_np(th_cap, "capture");

    int sig = 0;
    sigwait(&sigs, &sig);
    fprintf(stderr, "\n[main] sinal %d - encerrando\n", sig);
    atomic_store(&g_running, 0);

    frame_ring_close(&g_ring);
    pthread_join(th_cap, NULL);
    pthread_join(th_proc, NULL);
    buzzer_stop(&g_buzzer);          /* garante GPIO em nível baixo */
    telemetry_stop();
    vision_destroy(vis);
    frame_ring_destroy(&g_ring);
    fprintf(stderr, "[main] fim\n");
    return 0;
}
