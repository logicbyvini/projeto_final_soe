/*
 * vision_detector.h - API C do módulo de visão (implementado em C++/OpenCV).
 *
 * Dois métodos de classificação do olho:
 *   - LBF  : 68 marcos faciais (cv::face::FacemarkLBF) -> EAR do olho selecionado
 *            (Soukupová & Čech). Exige opencv_contrib (módulo face) e o
 *            arquivo lbfmodel.yaml. É o método recomendado (RF02/RF03).
 *   - HAAR : rosto por Haar cascade + presença de olho aberto por
 *            haarcascade_eye_tree_eyeglasses na faixa dos olhos. Não dá EAR,
 *            só aberto/fechado. Fallback quando não há modelo LBF.
 *   - AUTO : usa LBF se disponível, senão HAAR.
 */
#ifndef VISION_DETECTOR_H
#define VISION_DETECTOR_H

#include <stdint.h>
#include "dms_types.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum { VISION_AUTO = 0, VISION_HAAR = 1, VISION_LBF = 2 } vision_method_t;

typedef struct {
    vision_method_t method;
    char  face_cascade[256];     /* vazio = procura nos caminhos padrão */
    char  profile_cascade[256];  /* vazio = procura haarcascade_profileface.xml */
    char  eye_cascade[256];
    char  lbf_model[256];
    float face_scale;            /* fator de redução p/ detectar rosto (0.5) */
    int   face_min_px;           /* largura mínima do rosto em px (res. cheia) */
    int   face_min_neighbors;
    int   eye_min_neighbors;
    float eye_band_top;       /* início vertical da faixa ocular (fração do rosto) */
    float eye_band_height;    /* altura da faixa ocular (fração do rosto) */
    float ear_close;             /* limiar absoluto se calibração estiver desligada */
    float ear_open;              /* limiar absoluto se calibração estiver desligada */
    float ear_close_ratio;       /* fração do EAR aberto usada como limiar fechado */
    float ear_open_ratio;        /* fração do EAR aberto usada como limiar aberto */
    int   calibrate;             /* 1 = ajusta limiares ao EAR base do motorista */
    int   calib_ms;
    float yaw_thr;               /* |yaw_ratio| acima disso = cabeça virada */
    int   show;                  /* 1 = janela de debug (precisa de highgui/X) */
} vision_config_t;

typedef struct vision vision_t;

vision_t   *vision_create(const vision_config_t *cfg);
/* gray: imagem 8 bits contígua w*h. Retorna 0 em sucesso. */
int         vision_process(vision_t *v, const uint8_t *gray, int w, int h,
                           int64_t t_ms, vision_result_t *out);
const char *vision_method_name(const vision_t *v);
void        vision_show(vision_t *v, const uint8_t *gray, int w, int h,
                        const vision_result_t *r, const char *status);
void        vision_destroy(vision_t *v);

/* Captura alternativa via cv::VideoCapture (MJPEG), usada quando a câmera
 * não entrega YUYV no V4L2 cru. */
typedef struct vcap vcap_t;
vcap_t *vcap_open(const char *dev, int w, int h, int fps);
int     vcap_read_gray(vcap_t *c, uint8_t *dst, int w, int h);  /* 0 = ok */
void    vcap_close(vcap_t *c);

#ifdef __cplusplus
}
#endif

#endif /* VISION_DETECTOR_H */
