# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
PLATFORM ?= mali
CC = gcc
CFLAGS = -O2 -Wall -Wextra -std=c99 -D_POSIX_C_SOURCE=200809L -I../hardware/common
LDLIBS = -lm -lrt -lpthread

ifeq ($(PLATFORM),mali)
  MALI_INC = $(HOME)/mali-test/usr/include/mali
  CFLAGS  += -mcpu=cortex-a53 -I$(MALI_INC) -I$(MALI_INC)/GBM $(shell pkg-config --cflags libdrm)
  LDFLAGS  = -L$(HOME)/mali-test/lib -Wl,-rpath,$(HOME)/mali-test/lib
  LDLIBS  := -l:libEGL.so.1 -l:libGLESv2.so.2 -l:libgbm.so.1 $(shell pkg-config --libs libdrm) $(LDLIBS)
else
  CFLAGS  += $(shell pkg-config --cflags egl glesv2 gbm libdrm)
  LDLIBS  := $(shell pkg-config --libs egl glesv2 gbm libdrm) $(LDLIBS)
endif

SRCS = main_viz.c k26c_3d_scene.c drm_kms.c egl_ctx.c dash_gfx.c
TARGET = k26c_viz_hdmi

all: $(TARGET)

$(TARGET): $(SRCS)
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ $^ $(LDLIBS)

clean:
	rm -f $(TARGET)
