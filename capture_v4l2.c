#include "capture_v4l2.h"

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>
#include <linux/videodev2.h>

static int xioctl(int fd, unsigned long req, void *arg)
{
    int r;
    do { r = ioctl(fd, req, arg); } while (r == -1 && errno == EINTR);
    return r;
}

int v4l2cap_open(v4l2cap_t *c, const char *dev, int w, int h, int fps)
{
    memset(c, 0, sizeof(*c));
    c->fd = open(dev, O_RDWR | O_NONBLOCK | O_CLOEXEC);
    if (c->fd < 0) {
        fprintf(stderr, "[v4l2] não abriu %s: %s\n", dev, strerror(errno));
        return -1;
    }

    struct v4l2_capability cap;
    if (xioctl(c->fd, VIDIOC_QUERYCAP, &cap) < 0 ||
        !(cap.capabilities & V4L2_CAP_VIDEO_CAPTURE) ||
        !(cap.capabilities & V4L2_CAP_STREAMING)) {
        fprintf(stderr, "[v4l2] %s não é captura com streaming\n", dev);
        v4l2cap_close(c);
        return -1;
    }

    struct v4l2_format fmt;
    memset(&fmt, 0, sizeof fmt);
    fmt.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    fmt.fmt.pix.width = w;
    fmt.fmt.pix.height = h;
    fmt.fmt.pix.pixelformat = V4L2_PIX_FMT_YUYV;
    fmt.fmt.pix.field = V4L2_FIELD_NONE;
    if (xioctl(c->fd, VIDIOC_S_FMT, &fmt) < 0 ||
        fmt.fmt.pix.pixelformat != V4L2_PIX_FMT_YUYV ||
        (int)fmt.fmt.pix.width != w || (int)fmt.fmt.pix.height != h) {
        fprintf(stderr, "[v4l2] câmera não aceitou YUYV %dx%d\n", w, h);
        v4l2cap_close(c);
        return -2;
    }
    c->w = w; c->h = h;
    c->bytesperline = fmt.fmt.pix.bytesperline ? (int)fmt.fmt.pix.bytesperline : w * 2;

    struct v4l2_streamparm parm;
    memset(&parm, 0, sizeof parm);
    parm.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    parm.parm.capture.timeperframe.numerator = 1;
    parm.parm.capture.timeperframe.denominator = fps;
    if (xioctl(c->fd, VIDIOC_S_PARM, &parm) == 0 &&
        parm.parm.capture.timeperframe.numerator > 0) {
        fprintf(stderr, "[v4l2] %s YUYV %dx%d @ %u/%u fps\n", dev, w, h,
                parm.parm.capture.timeperframe.denominator,
                parm.parm.capture.timeperframe.numerator);
    }

    struct v4l2_requestbuffers req;
    memset(&req, 0, sizeof req);
    req.count = V4L2CAP_NBUF;
    req.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    req.memory = V4L2_MEMORY_MMAP;
    if (xioctl(c->fd, VIDIOC_REQBUFS, &req) < 0 || req.count < 2) {
        fprintf(stderr, "[v4l2] REQBUFS falhou: %s\n", strerror(errno));
        v4l2cap_close(c);
        return -1;
    }
    c->nbuf = (int)(req.count > V4L2CAP_NBUF ? V4L2CAP_NBUF : req.count);
    for (int i = 0; i < c->nbuf; i++) {
        struct v4l2_buffer b;
        memset(&b, 0, sizeof b);
        b.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
        b.memory = V4L2_MEMORY_MMAP;
        b.index = i;
        if (xioctl(c->fd, VIDIOC_QUERYBUF, &b) < 0) { v4l2cap_close(c); return -1; }
        c->len[i] = b.length;
        c->buf[i] = mmap(NULL, b.length, PROT_READ | PROT_WRITE, MAP_SHARED, c->fd, b.m.offset);
        if (c->buf[i] == MAP_FAILED) { c->buf[i] = NULL; v4l2cap_close(c); return -1; }
        if (xioctl(c->fd, VIDIOC_QBUF, &b) < 0) { v4l2cap_close(c); return -1; }
    }
    enum v4l2_buf_type t = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    if (xioctl(c->fd, VIDIOC_STREAMON, &t) < 0) {
        fprintf(stderr, "[v4l2] STREAMON falhou: %s\n", strerror(errno));
        v4l2cap_close(c);
        return -1;
    }
    c->streaming = 1;
    return 0;
}

int v4l2cap_read_gray(v4l2cap_t *c, uint8_t *dst, int timeout_ms)
{
    struct pollfd pfd = { .fd = c->fd, .events = POLLIN };
    int pr = poll(&pfd, 1, timeout_ms);
    if (pr == 0) return 1;
    if (pr < 0) return (errno == EINTR) ? 1 : -1;
    if (pfd.revents & (POLLERR | POLLHUP | POLLNVAL)) return -1;

    struct v4l2_buffer b;
    memset(&b, 0, sizeof b);
    b.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    b.memory = V4L2_MEMORY_MMAP;
    if (xioctl(c->fd, VIDIOC_DQBUF, &b) < 0) {
        return (errno == EAGAIN) ? 1 : -1;
    }
    int ok = b.index < (unsigned)c->nbuf &&
             b.bytesused >= (unsigned)(c->bytesperline * (c->h - 1)) &&
             !(b.flags & V4L2_BUF_FLAG_ERROR);
    if (ok) {
        const uint8_t *src = (const uint8_t *)c->buf[b.index];
        for (int y = 0; y < c->h; y++) {
            const uint8_t *s = src + (size_t)y * c->bytesperline;
            uint8_t *d = dst + (size_t)y * c->w;
            for (int x = 0; x < c->w; x++) d[x] = s[2 * x];   /* Y0 U Y1 V */
        }
    }
    if (xioctl(c->fd, VIDIOC_QBUF, &b) < 0) return -1;
    return ok ? 0 : 1;   /* frame incompleto: descarta */
}

void v4l2cap_close(v4l2cap_t *c)
{
    if (c->fd <= 0) return;
    if (c->streaming) {
        enum v4l2_buf_type t = V4L2_BUF_TYPE_VIDEO_CAPTURE;
        xioctl(c->fd, VIDIOC_STREAMOFF, &t);
        c->streaming = 0;
    }
    for (int i = 0; i < V4L2CAP_NBUF; i++)
        if (c->buf[i]) { munmap(c->buf[i], c->len[i]); c->buf[i] = NULL; }
    close(c->fd);
    c->fd = -1;
}
