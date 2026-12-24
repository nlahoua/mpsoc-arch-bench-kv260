cmake_minimum_required(VERSION 3.16)
project(kv260_k26c_bench C CXX ASM)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} -O3 -Wall -Wextra -mcpu=cortex-a53")

find_package(Threads REQUIRED)

add_library(k26c_common STATIC
    benchmarks/common/stats_ppm.c
    benchmarks/common/shm_reporter.c
    benchmarks/common/kernels_ref.c
)
target_include_directories(k26c_common PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/benchmarks/common
    ${CMAKE_CURRENT_SOURCE_DIR}/hardware/common
    ${CMAKE_CURRENT_SOURCE_DIR}/hardware/driver
)
target_link_libraries(k26c_common PUBLIC m rt Threads::Threads)

add_executable(bench_ps_pl benchmarks/01_ps_pl_datamover/bench_ps_pl.c)
target_link_libraries(bench_ps_pl PRIVATE k26c_common)

add_executable(bench_cores_os benchmarks/02_cores_and_os/bench_cores_os.c)
target_link_libraries(bench_cores_os PRIVATE k26c_common)

add_executable(bench_cache benchmarks/03_cache_contention/bench_cache.c)
target_link_libraries(bench_cache PRIVATE k26c_common)

add_executable(bench_irq_jitter benchmarks/04_irq_jitter_traps/bench_irq_jitter.c)
target_link_libraries(bench_irq_jitter PRIVATE k26c_common)

add_executable(bench_breakeven benchmarks/07_partition_breakeven/bench_breakeven.c)
target_link_libraries(bench_breakeven PRIVATE k26c_common)

add_executable(bench_r5f_deep benchmarks/09_r5f_deep_dive/bench_r5f_deep.c)
target_link_libraries(bench_r5f_deep PRIVATE k26c_common)

add_executable(bench_series_reliability benchmarks/10_series_reliability/bench_series_reliability.c)
target_link_libraries(bench_series_reliability PRIVATE k26c_common)

add_executable(net_gic_flood tools/net_gic_flood.c)
target_link_libraries(net_gic_flood PRIVATE Threads::Threads)

add_executable(k26c_shm_ctl tools/k26c_shm_ctl.c)
target_link_libraries(k26c_shm_ctl PRIVATE k26c_common)
