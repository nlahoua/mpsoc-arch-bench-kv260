# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
# Native Linux/KV260 build for Cortex-R5F Deep Benchmark Suite (Split R5F_0/R5F_1 + Lockstep 256 KB)
CC   = arm-none-eabi-gcc
SIZE = arm-none-eabi-size

COMMON_FLAGS = -mcpu=cortex-r5 -mfpu=vfpv3-d16 -mfloat-abi=hard \
               -fno-pie -no-pie -O3 -std=c99 -Wall -Wextra \
               -ffreestanding -nostdlib -nostartfiles \
               -Wl,--no-warn-rwx-segments -Wl,--build-id=none \
               -I../../hardware/common -I.

all: build/k26c_r5f0_deep.elf build/k26c_r5f1_stress.elf build/k26c_r5f_lockstep.elf build/k26c_r5f_freertos.elf

build:
	mkdir -p build

build/kern_arm.o: r5f_kern_arm.c | build
	$(CC) $(COMMON_FLAGS) -marm -c $< -o $@

build/kern_thumb.o: r5f_kern_thumb.c | build
	$(CC) $(COMMON_FLAGS) -mthumb -c $< -o $@

build/k26c_r5f0_deep.elf: r5f_deep_startup.S r5f0_deep_main.c build/kern_arm.o build/kern_thumb.o k26c_r5f_split.ld
	$(CC) $(COMMON_FLAGS) -marm -T k26c_r5f_split.ld r5f_deep_startup.S r5f0_deep_main.c build/kern_arm.o build/kern_thumb.o -lgcc -o $@
	$(SIZE) $@

build/k26c_r5f1_stress.elf: r5f_deep_startup.S r5f1_stress_main.c k26c_r5f_split.ld
	$(CC) $(COMMON_FLAGS) -marm -T k26c_r5f_split.ld r5f_deep_startup.S r5f1_stress_main.c -lgcc -o $@
	$(SIZE) $@

build/k26c_r5f_lockstep.elf: r5f_deep_startup.S r5f_lockstep_main.c k26c_r5f_lockstep.ld
	$(CC) $(COMMON_FLAGS) -marm -T k26c_r5f_lockstep.ld r5f_deep_startup.S r5f_lockstep_main.c -lgcc -o $@
	$(SIZE) $@

RTOS_INC = -Ifreertos -Ifreertos/include -Ifreertos/portable
RTOS_SRCS = freertos/tasks.c freertos/queue.c freertos/list.c freertos/portable/heap_4.c \
            freertos/portable/portASM.S freertos/port_r5_gic.c r5f_freertos_startup.S r5f_freertos_main.c

build/k26c_r5f_freertos.elf: $(RTOS_SRCS) k26c_r5f_freertos.ld
	$(CC) $(COMMON_FLAGS) $(RTOS_INC) -marm -Wno-unused-parameter -T k26c_r5f_freertos.ld $(RTOS_SRCS) -lgcc -o $@
	$(SIZE) $@

clean:
	rm -rf build
