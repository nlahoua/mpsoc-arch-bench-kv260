/* SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0 */
#ifndef FREERTOS_CONFIG_H
#define FREERTOS_CONFIG_H

#include <stdint.h>

/* Cortex-R5F_0 PL390 GIC */
#define configINTERRUPT_CONTROLLER_BASE_ADDRESS         0xF9000000UL
#define configINTERRUPT_CONTROLLER_CPU_INTERFACE_OFFSET 0x00001000UL
#define configUNIQUE_INTERRUPT_PRIORITIES               32UL
#define configMAX_API_CALL_INTERRUPT_PRIORITY           18UL

extern void vSetupTickInterrupt(void);
extern void vClearTickInterrupt(void);
extern void vApplicationAssertCalled(void);

#define configSETUP_TICK_INTERRUPT()                    vSetupTickInterrupt()
#define configCLEAR_TICK_INTERRUPT()                    vClearTickInterrupt()

#define configUSE_PREEMPTION                            1
#define configUSE_PORT_OPTIMISED_TASK_SELECTION         1
#define configUSE_TICKLESS_IDLE                         0
#define configCPU_CLOCK_HZ                              380930000UL
#define configTICK_RATE_HZ                              1000UL
#define configMAX_PRIORITIES                            8
#define configMINIMAL_STACK_SIZE                        256U
#define configTOTAL_HEAP_SIZE                           (16U * 1024U)
#define configMAX_TASK_NAME_LEN                         12
#define configUSE_16_BIT_TICKS                          0
#define configIDLE_SHOULD_YIELD                         1
#define configUSE_MUTEXES                               1
#define configQUEUE_REGISTRY_SIZE                       0
#define configUSE_RECURSIVE_MUTEXES                     0
#define configUSE_COUNTING_SEMAPHORES                   0
#define configUSE_TASK_NOTIFICATIONS                    1
#define configUSE_IDLE_HOOK                             0
#define configUSE_TICK_HOOK                             0
#define configCHECK_FOR_STACK_OVERFLOW                  0
#define configUSE_MALLOC_FAILED_HOOK                    0
#define configUSE_TIMERS                                0
#define configUSE_TASK_FPU_SUPPORT                      2 /* All tasks carry full VFPv3-D16 context */
#define configSUPPORT_STATIC_ALLOCATION                 0
#define configSUPPORT_DYNAMIC_ALLOCATION                1
#define configUSE_CO_ROUTINES                           0

#define INCLUDE_vTaskPrioritySet                        1
#define INCLUDE_uxTaskPriorityGet                       1
#define INCLUDE_vTaskDelete                             0
#define INCLUDE_vTaskSuspend                            1
#define INCLUDE_vTaskDelayUntil                         0
#define INCLUDE_vTaskDelay                              1
#define INCLUDE_xTaskGetSchedulerState                  1

#define configASSERT(x) do { if (!(x)) { vApplicationAssertCalled(); } } while (0)

#endif /* FREERTOS_CONFIG_H */
