# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
# Native Linux/KV260 build for Cortex-R5F_0 bare-metal TCM firmware
CC = arm-none-eabi-gcc
SIZE = arm-none-eabi-size
CFLAGS = -mcpu=cortex-r5 -mfpu=vfpv3-d16 -mfloat-abi=hard \
         -fno-pie -no-pie -O3 -std=c99 -Wall -Wextra \
         -ffreestanding -nostdlib -nostartfiles \
         -Wl,--no-warn-rwx-segments -Wl,--build-id=none \
         -I../../hardware/common -T k26c_r5f_tcm.ld

SRCS = r5f_startup.S r5f_hw.c r5f_bench_main.c
TARGET = build/k26c_r5f_bench.elf

all: $(TARGET)

$(TARGET): $(SRCS) k26c_r5f_tcm.ld
	mkdir -p build
	$(CC) $(CFLAGS) $(SRCS) -lgcc -o $@
	$(SIZE) $@

clean:
	rm -rf build
