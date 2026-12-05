/*
 * vision_detector.cpp - Detecção de rosto e estado dos olhos (OpenCV 4.x).
 *
 * Pipeline por frame:
 *   1. Rosto: Haar cascade numa cópia reduzida (face_scale) e equalizada.
 *      Se houve rosto há pouco, procura primeiro só numa janela em volta da
 *      última posição (rastreamento barato); se falhar, varre a imagem toda.
 *   2. Suavização do retângulo do rosto (evita a ROI dos olhos "pular").
 *   3. Olhos:
 *        LBF  -> 68 marcos -> EAR individual do olho selecionado -> histerese.
 *        HAAR -> faixa dos olhos (20%..56% da altura do rosto) + CLAHE ->
 *                haarcascade_eye_tree_eyeglasses. Esse cascade foi treinado
 *                com olhos ABERTOS, então "nenhum olho achado com rosto
 *                presente" = fechado.
 */
#include "vision_detector.h"

#include <opencv2/core.hpp>
#include <opencv2/imgproc.hpp>
#include <opencv2/objdetect.hpp>
#include <opencv2/videoio.hpp>

#if defined(__has_include)
#  if !defined(DMS_NO_FACE) && __has_include(<opencv2/face.hpp>)
#    include <opencv2/face.hpp>
#    define DMS_HAVE_FACE 1
#  endif
#  if !defined(DMS_NO_HIGHGUI) && __has_include(<opencv2/highgui.hpp>)
#    include <opencv2/highgui.hpp>
#    define DMS_HAVE_HIGHGUI 1
#  endif
#endif

#include <algorithm>
#include <new>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
#include <sys/stat.h>

/* ------------------------------------------------------------------------ */

static bool file_exists(const std::string &p)
{
    struct stat st;
    return !p.empty() && stat(p.c_str(), &st) == 0 && S_ISREG(st.st_mode);
}

/* Procura um arquivo de modelo nos diretórios usuais (Raspberry Pi OS,
 * Fedora, instalação manual, pasta local ./models). */
static std::string find_model(const char *configured, const char *name)
{
    if (configured && configured[0]) {
        return file_exists(configured) ? std::string(configured) : std::string();
    }
    static const char *dirs[] = {
        "./models/",
        "/usr/local/share/dms/",
        "/opt/dms/models/",
        "/usr/share/opencv4/haarcascades/",
        "/usr/share/opencv/haarcascades/",
        "/usr/local/share/opencv4/haarcascades/",
        "/usr/share/OpenCV/haarcascades/",
        "/usr/share/opencv4/",
        NULL
    };
    for (int i = 0; dirs[i]; i++) {
        std::string p = std::string(dirs[i]) + name;
        if (file_exists(p)) return p;
    }
    return std::string();
}

static float dist2f(const cv::Point2f &a, const cv::Point2f &b)
{
    return std::hypot(a.x - b.x, a.y - b.y);
}

/* EAR = (|p2-p6| + |p3-p5|) / (2 |p1-p4|), índices do modelo de 68 pontos. */
static float eye_ear(const std::vector<cv::Point2f> &p, int i0)
{
    float h = dist2f(p[i0 + 0], p[i0 + 3]);
    if (h < 1e-3f) return 0.f;
    float v1 = dist2f(p[i0 + 1], p[i0 + 5]);
    float v2 = dist2f(p[i0 + 2], p[i0 + 4]);
    return (v1 + v2) / (2.f * h);
}

static float median3(float a, float b, float c)
{
    return std::max(std::min(a, b), std::min(std::max(a, b), c));
}

/* ------------------------------------------------------------------------ */

struct vision {
    vision_config_t       cfg;
    bool                  use_lbf;
    cv::CascadeClassifier face_cc;
    cv::CascadeClassifier face_alt_cc;
    cv::CascadeClassifier profile_cc;
    cv::CascadeClassifier eye_cc;
    bool                  have_profile;
    bool                  have_face_alt;
    bool                  pose_locked_profile;
    int                   profile_miss_count;
    bool                  last_face_profile;
    bool                  have_pose_log;
    bool                  last_logged_profile;
#ifdef DMS_HAVE_FACE
    cv::Ptr<cv::face::Facemark> fm;
#endif
    cv::Ptr<cv::CLAHE>    clahe;

    /* rastreamento do rosto */
    bool     have_track;
    cv::Rect track;          /* resolução cheia */
    int64_t  last_face_t;
    cv::Rect2f smooth;
    bool     have_smooth;

    /* EAR: calibração e histórico independentes para cada olho. */
    float    ear_hist[2][3];
    int      ear_hist_n[2];
    int      selected_eye_side;
    int      switch_candidate;
    int      switch_candidate_frames;
    eye_state_t prev_eye;
    float    eye_baseline[2];
    float    eye_close_thr[2];
    float    eye_open_thr[2];
    float    eye_width_sum[2];
    int      eye_width_samples[2];
    bool     eye_calibrated[2];
    bool     calibration_done;
    int64_t  calib_start;
    std::vector<float> eye_calib[2];

    /* p/ debug */
    std::vector<cv::Rect>    dbg_eyes;    /* coordenadas absolutas */
    std::vector<cv::Point2f> dbg_lm;
    cv::Rect                 dbg_band;
};

/* ------------------------------------------------------------------------ */

extern "C" vision_t *vision_create(const vision_config_t *cfg)
{
    vision_t *v = new (std::nothrow) vision();
    if (!v) return NULL;
    v->cfg = *cfg;
    v->have_track = false;
    v->have_smooth = false;
    v->have_profile = false;
    v->have_face_alt = false;
    v->pose_locked_profile = false;
    v->profile_miss_count = 0;
    v->last_face_profile = false;
    v->have_pose_log = false;
    v->last_logged_profile = false;
    v->last_face_t = -1000000;
    v->selected_eye_side = -1;
    v->switch_candidate = -1;
    v->switch_candidate_frames = 0;
    v->prev_eye = EYE_UNKNOWN;
    v->calibration_done = !cfg->calibrate;
    v->calib_start = -1;
    for (int side = 0; side < 2; ++side) {
        for (int k = 0; k < 3; ++k) v->ear_hist[side][k] = 0.f;
        v->ear_hist_n[side] = 0;
        v->eye_baseline[side] = 0.f;
        v->eye_close_thr[side] = cfg->ear_close;
        v->eye_open_thr[side] = cfg->ear_open;
        v->eye_width_sum[side] = 0.f;
        v->eye_width_samples[side] = 0;
        v->eye_calibrated[side] = !cfg->calibrate;
    }

    try {
        v->clahe = cv::createCLAHE(2.0, cv::Size(4, 4));

        std::string fpath = find_model(cfg->face_cascade, "haarcascade_frontalface_default.xml");
        if (fpath.empty() || !v->face_cc.load(fpath)) {
            fprintf(stderr, "[visao] ERRO: cascade de rosto não encontrado (%s). "
                    "Instale 'opencv-data' ou use --face-cascade.\n",
                    cfg->face_cascade[0] ? cfg->face_cascade : "haarcascade_frontalface_default.xml");
            delete v;
            return NULL;
        }
        fprintf(stderr, "[visao] rosto: %s\n", fpath.c_str());
        std::string altpath = find_model(NULL, "haarcascade_frontalface_alt2.xml");
        if (!altpath.empty() && v->face_alt_cc.load(altpath)) {
            v->have_face_alt = true;
            fprintf(stderr, "[visao] cascade frontal alternativo: %s\n", altpath.c_str());
        } else {
            v->have_face_alt = false;
            fprintf(stderr, "[visao] AVISO: frontalface_alt2.xml indisponível; mantendo cascade frontal padrão.\n");
        }
/* Cascade de perfil: tenta o rosto no sentido original e, depois,
 * na imagem espelhada para cobrir os dois lados do perfil. */
std::string ppath = find_model(cfg->profile_cascade, "haarcascade_profileface.xml");
if (!ppath.empty() && v->profile_cc.load(ppath)) {
    v->have_profile = true;
    fprintf(stderr, "[visao] rosto em perfil: %s\n", ppath.c_str());
    fprintf(stderr, "[visao] detecção multiangular: frontal + perfil esquerdo/direito\n");
} else {
    v->have_profile = false;
    fprintf(stderr, "[visao] AVISO: cascade de perfil não encontrado/carregado; "
            "detecção permanecerá frontal. Instale opencv-data ou use --profile-cascade.\n");
}

        /* Decide o método */
        v->use_lbf = false;
        std::string lbf = find_model(cfg->lbf_model, "lbfmodel.yaml");
#ifdef DMS_HAVE_FACE
        if (cfg->method != VISION_HAAR && !lbf.empty()) {
            cv::face::FacemarkLBF::Params p;
            p.model_filename = lbf;
            p.verbose = false;
            v->fm = cv::face::FacemarkLBF::create(p);
            v->fm->loadModel(lbf);
            v->use_lbf = true;
            fprintf(stderr, "[visao] método LBF (EAR real): %s\n", lbf.c_str());
        }
#endif
        if (cfg->method == VISION_LBF && !v->use_lbf) {
#ifdef DMS_HAVE_FACE
            fprintf(stderr, "[visao] ERRO: --method lbf pedido mas lbfmodel.yaml não encontrado.\n");
#else
            fprintf(stderr, "[visao] ERRO: --method lbf pedido mas o OpenCV foi compilado sem o módulo face (opencv_contrib).\n");
#endif
            delete v;
            return NULL;
        }

        if (!v->use_lbf) {
            std::string epath = find_model(cfg->eye_cascade, "haarcascade_eye_tree_eyeglasses.xml");
            if (epath.empty() && !cfg->eye_cascade[0])
                epath = find_model(NULL, "haarcascade_eye.xml");
            if (epath.empty() || !v->eye_cc.load(epath)) {
                fprintf(stderr, "[visao] ERRO: cascade de olho não encontrado.\n");
                delete v;
                return NULL;
            }
            fprintf(stderr, "[visao] método HAAR (olho aberto/fechado): %s\n", epath.c_str());
            if (cfg->method == VISION_AUTO)
                fprintf(stderr, "[visao] AVISO: sem lbfmodel.yaml/módulo face -> sem EAR real. "
                        "Veja o README para baixar o modelo LBF.\n");
        }
    } catch (const cv::Exception &e) {
        fprintf(stderr, "[visao] ERRO OpenCV: %s\n", e.what());
        delete v;
        return NULL;
    }
    return v;
}

extern "C" const char *vision_method_name(const vision_t *v)
{
    return (v && v->use_lbf) ? "lbf" : "haar";
}

extern "C" void vision_destroy(vision_t *v)
{
#ifdef DMS_HAVE_HIGHGUI
    if (v && v->cfg.show) {
        try { cv::destroyAllWindows(); } catch (...) {}
    }
#endif
    delete v;
}

/* ------------------------------------------------------------------------ */


static void map_faces_to_frame(std::vector<cv::Rect> &faces,
                               const cv::Rect &roi,
                               bool mirrored)
{
    for (auto &f : faces) {
        if (mirrored)
            f.x = roi.width - (f.x + f.width);
        f.x += roi.x;
        f.y += roi.y;
    }
}

/* Executa um cascade em uma região da imagem. Para o cascade de perfil,
 * a região pode ser espelhada; as coordenadas são convertidas de volta. */
static void run_cascade(cv::CascadeClassifier &cascade,
                        const cv::Mat &image,
                        const cv::Rect &roi,
                        int min_size,
                        int max_size,
                        int min_neighbors,
                        bool mirrored,
                        std::vector<cv::Rect> &faces)
{
    if (cascade.empty() || roi.width <= 0 || roi.height <= 0)
        return;

    cv::Mat source = image(roi);
    cv::Mat flipped;
    const cv::Mat *search_image = &source;
    if (mirrored) {
        cv::flip(source, flipped, 1);
        search_image = &flipped;
    }

    std::vector<cv::Rect> found;
    const cv::Size min_sz(std::max(20, min_size), std::max(20, min_size));
    const cv::Size max_sz = (max_size > min_size)
        ? cv::Size(max_size, max_size)
        : cv::Size();

    cascade.detectMultiScale(*search_image, found, 1.1, min_neighbors,
                             cv::CASCADE_SCALE_IMAGE, min_sz, max_sz);
    map_faces_to_frame(found, roi, mirrored);
    faces.insert(faces.end(), found.begin(), found.end());
}

/* Prioriza frontal. Se não encontrar, tenta perfil nos dois sentidos. */

static bool detect_in_roi(vision_t *v,
                          const cv::Mat &small,
                          const cv::Rect &roi,
                          int min_size,
                          int max_size,
                          bool prefer_profile,
                          std::vector<cv::Rect> &faces,
                          bool &profile_used)
{
    faces.clear();
    profile_used = false;

    /* Quando o modo perfil já foi confirmado, mantém esse cascade como
     * prioridade. Isso evita alternância de pose a cada quadro. */
    if (prefer_profile && v->have_profile) {
        run_cascade(v->profile_cc, small, roi, min_size, max_size,
                    v->cfg.face_min_neighbors, false, faces);
        if (faces.empty())
            run_cascade(v->profile_cc, small, roi, min_size, max_size,
                        v->cfg.face_min_neighbors, true, faces);
        if (!faces.empty()) {
            profile_used = true;
            return true;
        }
    }

    run_cascade(v->face_cc, small, roi, min_size, max_size,
                v->cfg.face_min_neighbors, false, faces);
    if (!faces.empty())
        return true;

    /* Segundo frontal, treinado com variação maior de pose. */
    if (v->have_face_alt) {
        run_cascade(v->face_alt_cc, small, roi, min_size, max_size,
                    std::max(2, v->cfg.face_min_neighbors - 1), false, faces);
        if (!faces.empty())
            return true;
    }

    if (!prefer_profile && v->have_profile) {
        run_cascade(v->profile_cc, small, roi, min_size, max_size,
                    v->cfg.face_min_neighbors, false, faces);
        if (faces.empty()) {
            run_cascade(v->profile_cc, small, roi, min_size, max_size,
                        v->cfg.face_min_neighbors, true, faces);
        }
        if (!faces.empty()) {
            profile_used = true;
            return true;
        }
    }

    return false;
}

static bool detect_face(vision_t *v, const cv::Mat &gray, int64_t t_ms, cv::Rect &out)
{
    const float s = (v->cfg.face_scale > 0.1f && v->cfg.face_scale <= 1.f)
        ? v->cfg.face_scale : 0.5f;
    cv::Mat small;
    if (s < 0.999f)
        cv::resize(gray, small, cv::Size(), s, s, cv::INTER_AREA);
    else
        small = gray.clone();
    cv::equalizeHist(small, small);

    const cv::Rect simg(0, 0, small.cols, small.rows);
    const int minp = std::max(24, (int)(v->cfg.face_min_px * s));
    std::vector<cv::Rect> faces;
    bool profile_used = false;

    /* 1) busca rastreada ao redor da última posição do rosto */
    if (v->have_track && (t_ms - v->last_face_t) < 700) {
        cv::Rect t((int)(v->track.x * s), (int)(v->track.y * s),
                   (int)(v->track.width * s), (int)(v->track.height * s));
        const int mx = t.width / 2;
        const int my = t.height / 2;
        const cv::Rect roi = cv::Rect(t.x - mx, t.y - my,
                                      t.width + 2 * mx, t.height + 2 * my) & simg;
        if (roi.width > minp && roi.height > minp) {
            const int lo = std::max(minp, (int)(t.width * 0.65f));
            const int hi = std::max(lo + 1, (int)(t.width * 1.5f));
            detect_in_roi(v, small, roi, lo, hi, v->pose_locked_profile, faces, profile_used);
        }
    }

    /* 2) busca a imagem inteira se o rastreamento falhou */
    if (faces.empty())
        detect_in_roi(v, small, simg, minp, 0, v->pose_locked_profile, faces, profile_used);

    if (faces.empty())
        return false;

    /* Seleciona o candidato com maior continuidade espacial em relação ao
     * rosto anterior; sem rastreamento, usa o maior candidato. */
    size_t best_index = 0;
    float best_score = -1.f;
    cv::Rect previous_small;
    if (v->have_track) {
        previous_small = cv::Rect((int)(v->track.x * s), (int)(v->track.y * s),
                                  (int)(v->track.width * s), (int)(v->track.height * s));
    }
    for (size_t i = 0; i < faces.size(); ++i) {
        float score = (float)faces[i].area();
        if (v->have_track && previous_small.area() > 0) {
            const cv::Rect inter = faces[i] & previous_small;
            const float denom = (float)(faces[i].area() + previous_small.area() - inter.area());
            const float iou = denom > 0.f ? (float)inter.area() / denom : 0.f;
            score = 1000.f * iou + 0.001f * (float)faces[i].area();
        }
        if (score > best_score) {
            best_score = score;
            best_index = i;
        }
    }
    const cv::Rect best = faces[best_index];

    out = cv::Rect((int)(best.x / s), (int)(best.y / s),
                   (int)(best.width / s), (int)(best.height / s))
          & cv::Rect(0, 0, gray.cols, gray.rows);

    /* Histerese assimétrica: ao detectar perfil, mantém o modo perfil.
     * Só volta ao modo frontal após quatro quadros consecutivos sem perfil. */
    if (profile_used) {
        v->pose_locked_profile = true;
        v->profile_miss_count = 0;
    } else if (v->pose_locked_profile) {
        v->profile_miss_count++;
        if (v->profile_miss_count >= 4) {
            v->pose_locked_profile = false;
            v->profile_miss_count = 0;
        }
    }
    v->last_face_profile = v->pose_locked_profile || profile_used;
    return out.area() > 0;
}

static void smooth_face(vision_t *v, const cv::Rect &f)
{
    cv::Rect2f nf((float)f.x, (float)f.y, (float)f.width, (float)f.height);
    if (!v->have_smooth) { v->smooth = nf; v->have_smooth = true; return; }
    cv::Rect2f inter = v->smooth & nf;
    float iou = inter.area() / (v->smooth.area() + nf.area() - inter.area() + 1e-6f);
    const float old_cx = v->smooth.x + v->smooth.width * 0.5f;
    const float old_cy = v->smooth.y + v->smooth.height * 0.5f;
    const float new_cx = nf.x + nf.width * 0.5f;
    const float new_cy = nf.y + nf.height * 0.5f;
    const float center_shift = std::hypot(new_cx - old_cx, new_cy - old_cy);
    const float scale_ref = std::max(v->smooth.width, v->smooth.height);
    if (iou < 0.08f && center_shift > 0.65f * scale_ref) {
        v->smooth = nf;
        return;
    }
    const float a = 0.28f;
    v->smooth.x      = a * nf.x      + (1 - a) * v->smooth.x;
    v->smooth.y      = a * nf.y      + (1 - a) * v->smooth.y;
    v->smooth.width  = a * nf.width  + (1 - a) * v->smooth.width;
    v->smooth.height = a * nf.height + (1 - a) * v->smooth.height;
}

/* ---- Modo HAAR ----------------------------------------------------------- */
static eye_state_t eyes_haar(vision_t *v, const cv::Mat &gray, const cv::Rect &f, int *n_out, bool profile_face)
{
    const float band_top = std::clamp(v->cfg.eye_band_top, 0.08f, 0.45f);
    const float band_height = std::clamp(v->cfg.eye_band_height, 0.18f, 0.60f);
    cv::Rect band((int)(f.x + 0.06f * f.width), (int)(f.y + band_top * f.height),
                  (int)(0.88f * f.width), (int)(band_height * f.height));
    band &= cv::Rect(0, 0, gray.cols, gray.rows);
    v->dbg_band = band;
    v->dbg_eyes.clear();
    *n_out = 0;
    if (band.width < 20 || band.height < 10) return EYE_UNKNOWN;

    cv::Mat eb;
    v->clahe->apply(gray(band), eb);

    int emin = std::max(12, (int)(f.width * 0.12f));
    int emax = std::max(emin + 1, (int)(f.width * 0.40f));
    std::vector<cv::Rect> eyes;
    v->eye_cc.detectMultiScale(eb, eyes, 1.1, v->cfg.eye_min_neighbors, 0,
                               cv::Size(emin, emin), cv::Size(emax, emax));

    bool left = false, right = false;
    for (const auto &e : eyes) {
        int cx = e.x + e.width / 2;
        if (cx < band.width / 2) left = true; else right = true;
        v->dbg_eyes.push_back(cv::Rect(e.x + band.x, e.y + band.y, e.width, e.height));
    }
    *n_out = (int)left + (int)right;
    /* Em perfil, a ausência do olho no cascade pode significar oclusão
     * pela pose e não fechamento. Evita falso microsono: sem olho visível,
     * o estado fica desconhecido. */
    if (*n_out >= 1) return EYE_OPEN;
    return profile_face ? EYE_UNKNOWN : EYE_CLOSED;
}

/* ---- Modo LBF ------------------------------------------------------------ */
#ifdef DMS_HAVE_FACE


struct eye_metric_t {
    float ear;
    float width;
    bool valid;
};

static eye_metric_t measure_eye(const std::vector<cv::Point2f> &p,
                                int first,
                                const cv::Rect &face)
{
    eye_metric_t m = { -1.f, 0.f, false };
    if (p.size() < (size_t)(first + 6)) return m;

    for (int i = first; i < first + 6; ++i) {
        if (!std::isfinite(p[i].x) || !std::isfinite(p[i].y))
            return m;
    }

    const float width = dist2f(p[first], p[first + 3]);
    const float min_width = std::max(3.5f, 0.025f * (float)face.width);
    const float max_width = 0.65f * (float)face.width;
    if (!std::isfinite(width) || width < min_width || width > max_width)
        return m;

    const float mx = 0.18f * (float)face.width;
    const float my = 0.18f * (float)face.height;
    for (int i = first; i < first + 6; ++i) {
        if (p[i].x < face.x - mx || p[i].x > face.x + face.width + mx ||
            p[i].y < face.y - my || p[i].y > face.y + face.height + my)
            return m;
    }

    const float v1 = dist2f(p[first + 1], p[first + 5]);
    const float v2 = dist2f(p[first + 2], p[first + 4]);
    const float ear = (v1 + v2) / (2.f * width);
    if (!std::isfinite(ear) || ear < 0.f || ear > 0.80f)
        return m;

    m.ear = ear;
    m.width = width;
    m.valid = true;
    return m;
}

static float percentile(std::vector<float> values, float q)
{
    if (values.empty()) return -1.f;
    size_t k = (size_t)std::floor(q * (float)(values.size() - 1));
    std::nth_element(values.begin(), values.begin() + k, values.end());
    return values[k];
}

static eye_state_t eyes_lbf(vision_t *v, const cv::Mat &gray, const cv::Rect &f,
                            int64_t t_ms, vision_result_t *r)
{
    std::vector<cv::Rect> faces(1, f);
    std::vector<std::vector<cv::Point2f>> lms;
    v->dbg_lm.clear();
    if (!v->fm->fit(gray, faces, lms) || lms.empty() || lms[0].size() < 68)
        return EYE_UNKNOWN;

    const std::vector<cv::Point2f> &points = lms[0];
    v->dbg_lm = points;

    cv::Point2f eye_center[2] = {cv::Point2f(0, 0), cv::Point2f(0, 0)};
    for (int i = 36; i < 42; ++i) eye_center[0] += points[i];
    for (int i = 42; i < 48; ++i) eye_center[1] += points[i];
    eye_center[0] *= (1.f / 6.f);
    eye_center[1] *= (1.f / 6.f);

    const float interocular = dist2f(eye_center[0], eye_center[1]);
    if (interocular > 1.f) {
        const cv::Point2f midpoint = (eye_center[0] + eye_center[1]) * 0.5f;
        r->yaw_ratio = (points[30].x - midpoint.x) / interocular;
        r->head_turned = std::fabs(r->yaw_ratio) > v->cfg.yaw_thr;
    }

    eye_metric_t metrics[2] = {
        measure_eye(points, 36, f),
        measure_eye(points, 42, f)
    };

    if (!v->calibration_done) {
        r->calibrating = 1;
        if (v->calib_start < 0) {
            v->calib_start = t_ms;
            fprintf(stderr, "[visao] calibrando EAR individual por olho; mantenha ambos abertos e olhe para a via\n");
        }

        for (int side = 0; side < 2; ++side) {
            if (metrics[side].valid && metrics[side].ear > 0.06f && metrics[side].ear < 0.70f) {
                v->eye_calib[side].push_back(metrics[side].ear);
                v->eye_width_sum[side] += metrics[side].width;
                v->eye_width_samples[side]++;
            }
        }

        if (t_ms - v->calib_start >= v->cfg.calib_ms) {
            int calibrated_count = 0;
            const float close_ratio = std::clamp(v->cfg.ear_close_ratio, 0.50f, 0.94f);
            const float open_ratio = std::clamp(v->cfg.ear_open_ratio,
                                                close_ratio + 0.03f, 0.99f);
            for (int side = 0; side < 2; ++side) {
                const std::vector<float> &samples = v->eye_calib[side];
                if (samples.size() < 12) {
                    fprintf(stderr, "[visao] olho %d: calibração insuficiente (%zu amostras)\n",
                            side, samples.size());
                    continue;
                }

                const float baseline = percentile(samples, 0.80f);
                if (!std::isfinite(baseline) || baseline < 0.045f || baseline > 0.70f) {
                    fprintf(stderr, "[visao] olho %d: EAR base inválido %.3f\n", side, baseline);
                    continue;
                }

                v->eye_baseline[side] = baseline;
                v->eye_close_thr[side] = std::max(0.02f, baseline * close_ratio);
                v->eye_open_thr[side] = std::max(v->eye_close_thr[side] + 0.006f,
                                                  baseline * open_ratio);
                v->eye_calibrated[side] = true;
                calibrated_count++;
                fprintf(stderr,
                        "[visao] calibração olho %s: amostras=%zu base=%.3f fechar<%.3f abrir>%.3f largura_média=%.1fpx\n",
                        side == 0 ? "36-41" : "42-47", samples.size(), baseline,
                        v->eye_close_thr[side], v->eye_open_thr[side],
                        v->eye_width_samples[side]
                            ? v->eye_width_sum[side] / v->eye_width_samples[side] : 0.f);
            }

            if (calibrated_count > 0) {
                v->calibration_done = true;
                bool c0 = v->eye_calibrated[0];
                bool c1 = v->eye_calibrated[1];
                if (c0 && c1) {
                    float a = v->eye_width_sum[0] / std::max(1, v->eye_width_samples[0]);
                    float b = v->eye_width_sum[1] / std::max(1, v->eye_width_samples[1]);
                    v->selected_eye_side = a >= b ? 0 : 1;
                } else {
                    v->selected_eye_side = c0 ? 0 : 1;
                }
                fprintf(stderr, "[visao] EAR calibrado; olho principal=%s; fechamento=%.0f%% da base\n",
                        v->selected_eye_side == 0 ? "36-41" : "42-47",
                        100.f * close_ratio);
            } else {
                fprintf(stderr, "[visao] calibração sem amostras válidas; reiniciando janela de calibração\n");
                for (int side = 0; side < 2; ++side) {
                    v->eye_calib[side].clear();
                    v->eye_width_sum[side] = 0.f;
                    v->eye_width_samples[side] = 0;
                }
                v->calib_start = t_ms;
            }
        }
        r->eye_side = v->selected_eye_side;
        return EYE_UNKNOWN;
    }

    if (v->selected_eye_side < 0) {
        if (metrics[0].valid && metrics[1].valid)
            v->selected_eye_side = metrics[0].width >= metrics[1].width ? 0 : 1;
        else if (metrics[0].valid) v->selected_eye_side = 0;
        else if (metrics[1].valid) v->selected_eye_side = 1;
    }

    int current = v->selected_eye_side;
    if (current < 0) return EYE_UNKNOWN;
    const int other = 1 - current;

    bool should_switch = false;
    if ((!metrics[current].valid || !v->eye_calibrated[current]) &&
        metrics[other].valid && v->eye_calibrated[other]) {
        if (v->switch_candidate == other) v->switch_candidate_frames++;
        else { v->switch_candidate = other; v->switch_candidate_frames = 1; }
        should_switch = v->switch_candidate_frames >= 3;
    } else if (metrics[current].valid && metrics[other].valid &&
               metrics[other].width > metrics[current].width * 1.60f &&
               v->eye_calibrated[other]) {
        if (v->switch_candidate == other) v->switch_candidate_frames++;
        else { v->switch_candidate = other; v->switch_candidate_frames = 1; }
        should_switch = v->switch_candidate_frames >= 10;
    } else {
        v->switch_candidate = -1;
        v->switch_candidate_frames = 0;
    }

    if (should_switch) {
        v->selected_eye_side = other;
        v->switch_candidate = -1;
        v->switch_candidate_frames = 0;
        v->ear_hist_n[other] = 0;
        v->prev_eye = EYE_UNKNOWN;
        fprintf(stderr, "[visao] olho de referência alterado para %s\n",
                other == 0 ? "36-41" : "42-47");
        r->eye_side = other;
        return EYE_UNKNOWN;
    }

    current = v->selected_eye_side;
    if (!metrics[current].valid || !v->eye_calibrated[current])
        return EYE_UNKNOWN;

    v->switch_candidate = -1;
    v->switch_candidate_frames = 0;

    v->ear_hist[current][v->ear_hist_n[current] % 3] = metrics[current].ear;
    v->ear_hist_n[current]++;
    const float ear = (v->ear_hist_n[current] >= 3)
        ? median3(v->ear_hist[current][0], v->ear_hist[current][1], v->ear_hist[current][2])
        : metrics[current].ear;

    r->eye_side = current;
    r->ear = ear;
    r->ear_baseline = v->eye_baseline[current];
    r->ear_close_thr = v->eye_close_thr[current];
    r->ear_open_thr = v->eye_open_thr[current];

    if (ear <= v->eye_close_thr[current]) return EYE_CLOSED;
    if (ear >= v->eye_open_thr[current]) return EYE_OPEN;
    return (v->prev_eye == EYE_CLOSED) ? EYE_CLOSED :
           (v->prev_eye == EYE_OPEN) ? EYE_OPEN : EYE_UNKNOWN;
}

#endif

/* ------------------------------------------------------------------------ */

extern "C" int vision_process(vision_t *v, const uint8_t *gray_data, int w, int h,
                              int64_t t_ms, vision_result_t *r)
{
    if (!v || !gray_data || !r) return -1;
    memset(r, 0, sizeof(*r));
    r->ear = -1.f;
    r->eye_side = -1;
    r->eye_state = EYE_UNKNOWN;
    if (v->selected_eye_side >= 0) {
        r->ear_close_thr = v->eye_close_thr[v->selected_eye_side];
        r->ear_open_thr = v->eye_open_thr[v->selected_eye_side];
        r->ear_baseline = v->eye_baseline[v->selected_eye_side];
    } else {
        r->ear_close_thr = v->cfg.ear_close;
        r->ear_open_thr = v->cfg.ear_open;
    }
    r->calibrating = !v->calibration_done;

    const int64_t t0 = dms_now_ms();
    try {
        cv::Mat gray(h, w, CV_8UC1, const_cast<uint8_t *>(gray_data));
        cv::Rect f;
        if (!detect_face(v, gray, t_ms, f)) {
            if (t_ms - v->last_face_t > 700) {
                v->have_track = false;
                v->have_smooth = false;
                v->pose_locked_profile = false;
                v->profile_miss_count = 0;
            }
            v->dbg_eyes.clear();
            v->dbg_lm.clear();
            v->prev_eye = EYE_UNKNOWN;
            r->proc_ms = (float)(dms_now_ms() - t0);
            return 0;
        }
        v->have_track = true;
        v->track = f;
        v->last_face_t = t_ms;
        smooth_face(v, f);
        cv::Rect fs((int)v->smooth.x, (int)v->smooth.y, (int)v->smooth.width, (int)v->smooth.height);
        fs &= cv::Rect(0, 0, w, h);

        r->face_found = 1;
        r->face_profile = v->last_face_profile ? 1 : 0;
        if (!v->have_pose_log || v->last_logged_profile != v->last_face_profile) {
            fprintf(stderr, "[visao] cascade utilizado: %s\n",
                    v->last_face_profile ? "perfil (normal/espelhado)" : "frontal");
            v->last_logged_profile = v->last_face_profile;
            v->have_pose_log = true;
        }
        r->fx = fs.x; r->fy = fs.y; r->fw = fs.width; r->fh = fs.height;

#ifdef DMS_HAVE_FACE
        if (v->use_lbf) {
            r->eye_state = eyes_lbf(v, gray, f, t_ms, r);
        } else
#endif
        {
            r->eye_state = eyes_haar(v, gray, fs, &r->eyes_detected, v->last_face_profile);
        }
        v->prev_eye = r->eye_state;
    } catch (const cv::Exception &e) {
        fprintf(stderr, "[visao] exceção OpenCV: %s\n", e.what());
        r->face_found = 0;
        r->eye_state = EYE_UNKNOWN;
    }
    r->proc_ms = (float)(dms_now_ms() - t0);
    return 0;
}

/* ------------------------------------------------------------------------ */

extern "C" void vision_show(vision_t *v, const uint8_t *gray_data, int w, int h,
                            const vision_result_t *r, const char *status)
{
#ifdef DMS_HAVE_HIGHGUI
    if (!v || !v->cfg.show) return;
    try {
        cv::Mat gray(h, w, CV_8UC1, const_cast<uint8_t *>(gray_data));
        cv::Mat img;
        cv::cvtColor(gray, img, cv::COLOR_GRAY2BGR);
        if (r->face_found) {
            cv::rectangle(img, cv::Rect(r->fx, r->fy, r->fw, r->fh), cv::Scalar(255, 0, 0), 2);
            if (!v->use_lbf) cv::rectangle(img, v->dbg_band, cv::Scalar(0, 200, 200), 1);
            for (const auto &e : v->dbg_eyes) cv::rectangle(img, e, cv::Scalar(0, 255, 0), 2);
            for (size_t i = 36; i < 48 && i < v->dbg_lm.size(); i++)
                cv::circle(img, v->dbg_lm[i], 2, cv::Scalar(0, 255, 0), -1);
        }
        const char *es = r->eye_state == EYE_OPEN ? "ABERTO" :
                         r->eye_state == EYE_CLOSED ? "FECHADO" : "?";
        char line[160];
        if (r->ear >= 0)
            snprintf(line, sizeof line, "olho:%s EAR:%.3f base:%.3f (<%.3f/>%.3f) %s face:%s",
                     es, r->ear, r->ear_baseline, r->ear_close_thr, r->ear_open_thr,
                     r->eye_side == 0 ? "EYE36" : r->eye_side == 1 ? "EYE42" : "EYE?",
                     r->face_profile ? "PERFIL" : "FRONTAL");
        else
            snprintf(line, sizeof line, "olho:%s olhos:%d face:%s", es, r->eyes_detected,
                     r->face_profile ? "PERFIL" : "FRONTAL");
        cv::putText(img, line, cv::Point(8, 20), cv::FONT_HERSHEY_SIMPLEX, 0.5,
                    r->eye_state == EYE_CLOSED ? cv::Scalar(0, 0, 255) : cv::Scalar(0, 255, 0), 1);
        if (status)
            cv::putText(img, status, cv::Point(8, 42), cv::FONT_HERSHEY_SIMPLEX, 0.6,
                        cv::Scalar(0, 0, 255), 2);
        cv::imshow("DMS - debug", img);
        cv::waitKey(1);
    } catch (const cv::Exception &e) {
        fprintf(stderr, "[visao] --show falhou (%s); desativando.\n", e.what());
        v->cfg.show = 0;
    }
#else
    (void)v; (void)gray_data; (void)w; (void)h; (void)r; (void)status;
#endif
}

/* ---- Captura via OpenCV (fallback) -------------------------------------- */

struct vcap {
    cv::VideoCapture cap;
    cv::Mat frame, gray;
};

extern "C" vcap_t *vcap_open(const char *dev, int w, int h, int fps)
{
    vcap_t *c = new (std::nothrow) vcap();
    if (!c) return NULL;
    try {
        if (!c->cap.open(std::string(dev), cv::CAP_V4L2)) {
            delete c;
            return NULL;
        }
        c->cap.set(cv::CAP_PROP_FOURCC, cv::VideoWriter::fourcc('M', 'J', 'P', 'G'));
        c->cap.set(cv::CAP_PROP_FRAME_WIDTH, w);
        c->cap.set(cv::CAP_PROP_FRAME_HEIGHT, h);
        c->cap.set(cv::CAP_PROP_FPS, fps);
        c->cap.set(cv::CAP_PROP_BUFFERSIZE, 1);
    } catch (const cv::Exception &e) {
        fprintf(stderr, "[visao] vcap_open: %s\n", e.what());
        delete c;
        return NULL;
    }
    return c;
}

extern "C" int vcap_read_gray(vcap_t *c, uint8_t *dst, int w, int h)
{
    if (!c) return -1;
    try {
        if (!c->cap.read(c->frame) || c->frame.empty()) return -1;
        if (c->frame.channels() == 3) cv::cvtColor(c->frame, c->gray, cv::COLOR_BGR2GRAY);
        else if (c->frame.channels() == 4) cv::cvtColor(c->frame, c->gray, cv::COLOR_BGRA2GRAY);
        else c->gray = c->frame;
        cv::Mat out(h, w, CV_8UC1, dst);
        if (c->gray.cols != w || c->gray.rows != h) cv::resize(c->gray, out, cv::Size(w, h));
        else c->gray.copyTo(out);
    } catch (const cv::Exception &e) {
        fprintf(stderr, "[visao] vcap_read: %s\n", e.what());
        return -1;
    }
    return 0;
}

extern "C" void vcap_close(vcap_t *c)
{
    delete c;
}
