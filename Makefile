# DMS - detecção de microsono (Raspberry Pi 3 + SmartCam S600)
#
#   make            -> ./dms
#   make test       -> testes da lógica (não precisam de OpenCV nem da Pi)
#   make PI=1       -> otimiza para Cortex-A53 (compilando na própria Pi 3)
#   make NO_FACE=1  -> força build sem opencv_contrib (só modo haar)
#   sudo make install / make install-service

CC      ?= gcc
CXX     ?= g++
PKG     ?= pkg-config
OPENCV  ?= opencv4

OPT      = -O2
ifeq ($(PI),1)
OPT     += -mcpu=cortex-a53
endif

CFLAGS   += $(OPT) -std=gnu11 -Wall -Wextra -pthread
CXXFLAGS += $(OPT) -std=c++17 -Wall -Wextra -pthread $(shell $(PKG) --cflags $(OPENCV))
ifeq ($(NO_FACE),1)
CXXFLAGS += -DDMS_NO_FACE
endif
LDLIBS   += $(shell $(PKG) --libs $(OPENCV)) -pthread -lm -latomic

C_SRCS   = main.c drowsiness.c buzzer.c gpio_rpi.c frame_ring.c capture_v4l2.c telemetry.c
OBJS     = $(C_SRCS:.c=.o) vision_detector.o

PREFIX  ?= /usr/local

.PHONY: all test clean install install-service models

all: dms

dms: $(OBJS)
	$(CXX) -o $@ $^ $(LDLIBS)

%.o: %.c *.h
	$(CC) $(CFLAGS) -c -o $@ $<

vision_detector.o: vision_detector.cpp vision_detector.h dms_types.h
	$(CXX) $(CXXFLAGS) -c -o $@ $<

# ---- testes (sem OpenCV) ----------------------------------------------------
tests/test_fsm: tests/test_fsm.c drowsiness.c drowsiness.h dms_types.h
	$(CC) $(CFLAGS) -I. -o $@ tests/test_fsm.c drowsiness.c

tests/test_runtime: tests/test_runtime.c buzzer.c gpio_rpi.c telemetry.c drowsiness.c frame_ring.c *.h
	$(CC) $(CFLAGS) -I. -o $@ tests/test_runtime.c buzzer.c gpio_rpi.c telemetry.c drowsiness.c frame_ring.c

test: tests/test_fsm tests/test_runtime
	./tests/test_fsm
	./tests/test_runtime

# ---- modelo LBF (68 marcos -> EAR real) --------------------------------------
models:
	mkdir -p models
	wget -O models/lbfmodel.yaml https://raw.githubusercontent.com/kurnianggoro/GSOC2017/master/data/lbfmodel.yaml

install: dms
	install -D -m 755 dms $(DESTDIR)$(PREFIX)/bin/dms
	@if [ -f models/lbfmodel.yaml ]; then install -D -m 644 models/lbfmodel.yaml $(DESTDIR)$(PREFIX)/share/dms/lbfmodel.yaml; fi

install-service: install
	@if [ ! -f /etc/default/dms-monitor ]; then install -D -m 600 config/dms-monitor.env.example /etc/default/dms-monitor; fi
	install -D -m 644 dsm-monitor.service /etc/systemd/system/dms-monitor.service
	systemctl daemon-reload
	systemctl enable dms-monitor.service
	@echo "Edite /etc/default/dms-monitor com o IP Tailscale da VPS antes de iniciar."
	@echo "Inicie com: sudo systemctl start dms-monitor ; logs: journalctl -u dms-monitor -f"

clean:
	rm -f *.o dms tests/test_fsm tests/test_runtime
