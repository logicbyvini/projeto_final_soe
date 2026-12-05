/*
 * capture_v4l2.h - Captura V4L2 "crua" (RF01) em YUYV.
 *
 * Em YUYV o canal Y JÁ É a imagem em tons de cinza: basta pegar um byte a
 * cada dois. Na Pi 3 isso é bem mais barato que decodificar MJPEG e converter
 * BGR->GRAY. Se a câmera não aceitar YUYV 640x480, main.c cai para a captura
 * OpenCV (MJPEG).
 */
#ifndef CAPTURE_V4L2_H
#define CAPTURE_V4L2_H

#include <stdint.h>
#include <stddef.h>

#define V4L2CAP_NBUF 4

typedef struct {
    int    fd;
    int    w, h, bytesperline;
    void  *buf[V4L2CAP_NBUF];
    size_t len[V4L2CAP_NBUF];
    int    nbuf;
    int    streaming;
} v4l2cap_t;

/* 0 = ok; -2 = câmera não aceita YUYV na resolução pedida; -1 = outro erro */
int  v4l2cap_open(v4l2cap_t *c, const char *dev, int w, int h, int fps);
/* Espera um frame (timeout_ms) e escreve Y em dst (w*h). 0 = ok, 1 = timeout, -1 = erro */
int  v4l2cap_read_gray(v4l2cap_t *c, uint8_t *dst, int timeout_ms);
void v4l2cap_close(v4l2cap_t *c);

#endif
