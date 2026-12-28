# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
# Lean Direct-Wired Vivado 2026.2 Build — Kria KV260 / K26C Architecture Benchmark Overlay
# ZERO SmartConnect bloat on high-speed datapaths! Direct wire-to-wire connections for:
#   - M_AXI_HPM1_FPD (128b Burst)   -> k26c_axi4_bram128 (32 KB @ 0xB000_0000)
#   - S_AXI_ACP_FPD  (128b L2-Push) <- k26c_acp_push_engine (16B & 64B aligned)
#   - S_AXI_HPC0_FPD (128b Coherent)<- dma_hpc0 (k26c_dma_bench_engine, CCI-400)
#   - S_AXI_HP0_FPD  (128b Non-Coh) <- dma_hp0  (k26c_dma_bench_engine)
# Lightweight AXI Interconnects only for control planes & HLS HP1 width/ID adapter:
#   - axi_ic_fpd (M_AXI_HPM0_FPD -> 6 control/BRAM slaves 0xA0010000..0xA0060000)
#   - axi_ic_lpd (M_AXI_HPM0_LPD -> timebase_lpd 0x80000000, ipc_bram_lpd 0x80010000)
#   - axi_ic_hp1 (k26c_hls_kernels -> S_AXI_HP1_FPD)
# Plus native ILA (6 probes) + VIO (4 in, 4 out).

set viv_dir   [file normalize [file dirname [info script]]]
set ovl_dir   [file normalize "$viv_dir/.."]
set build_dir [file normalize "$ovl_dir/build/vivado"]
set prj_dir   "$build_dir/p"
set ip_repo   [file normalize "$ovl_dir/build/ip/repo_k26c"]
set xdc_file  [file normalize "$viv_dir/kv260_bench.xdc"]

set target_mhz 200
if {[info exists ::env(K26C_PL_MHZ)] && $::env(K26C_PL_MHZ) ne ""} {
    set target_mhz $::env(K26C_PL_MHZ)
}
set enable_saxi_lpd 1
if {[info exists ::env(K26C_ENABLE_SAXI_LPD)] && $::env(K26C_ENABLE_SAXI_LPD) eq "0"} {
    set enable_saxi_lpd 0
}
puts "INFO: Building PEAK-PERF LEAN k26c_arch_bench overlay @ ${target_mhz} MHz (S_AXI_LPD=$enable_saxi_lpd)"

file mkdir $build_dir

set vivado_bin_root [file normalize [file join $::env(XILINX_VIVADO) "data/xhub/boards/XilinxBoardStore/boards"]]
if {[file isdirectory $vivado_bin_root]} {
    set_param board.repoPaths [list $vivado_bin_root]
}

set prj_name "k26c_bench"
create_project $prj_name $prj_dir -part xck26-sfvc784-2LV-c -force
set_property XPM_LIBRARIES {XPM_CDC XPM_MEMORY} [current_project]

set kv_board [lindex [get_board_parts -quiet -latest_file_version *kv260_som*] 0]
if {$kv_board ne ""} {
    puts "INFO: Using board part: $kv_board"
    set_property board_part $kv_board [current_project]
}

if {![file isdirectory $ip_repo]} {
    error "Unpacked HLS IP repo not found at $ip_repo"
}
set_property ip_repo_paths [list $ip_repo] [current_project]
update_ip_catalog -rebuild

add_files -norecurse [list \
    "$ovl_dir/rtl/k26c_hist_bram.v" \
    "$ovl_dir/rtl/k26c_timebase_irq.v" \
    "$ovl_dir/rtl/k26c_acp_push_engine.v" \
    "$ovl_dir/rtl/k26c_dma_bench_engine.v" \
    "$ovl_dir/rtl/k26c_ipc_dp_bram.v" \
    "$ovl_dir/rtl/k26c_axi4_bram128.v" \
]
add_files -fileset constrs_1 -norecurse $xdc_file
update_compile_order -fileset sources_1

set bd_name "k26c_bd"
create_bd_design $bd_name

# Zynq UltraScale+ MPSoC PS
set ps_ip [create_bd_cell -type ip -vlnv xilinx.com:ip:zynq_ultra_ps_e zynq_ultra_ps_e_0]
if {$kv_board ne ""} {
    apply_bd_automation -rule xilinx.com:bd_rule:zynq_ultra_ps_e -config {apply_board_preset "1"} $ps_ip
}

set_property -dict [list \
    CONFIG.PSU__USE__M_AXI_GP0 {1} \
    CONFIG.PSU__MAXIGP0__DATA_WIDTH {32} \
    CONFIG.PSU__USE__M_AXI_GP1 {1} \
    CONFIG.PSU__MAXIGP1__DATA_WIDTH {128} \
    CONFIG.PSU__USE__M_AXI_GP2 {1} \
    CONFIG.PSU__MAXIGP2__DATA_WIDTH {32} \
    CONFIG.PSU__USE__S_AXI_ACP {1} \
    CONFIG.PSU__USE__S_AXI_GP0 {1} \
    CONFIG.PSU__SAXIGP0__DATA_WIDTH {128} \
    CONFIG.PSU__USE__S_AXI_GP2 {1} \
    CONFIG.PSU__SAXIGP2__DATA_WIDTH {128} \
    CONFIG.PSU__USE__S_AXI_GP3 {1} \
    CONFIG.PSU__SAXIGP3__DATA_WIDTH {128} \
    CONFIG.PSU__USE__IRQ0 {1} \
    CONFIG.PSU__FPGA_PL0_ENABLE {1} \
    CONFIG.PSU__CRL_APB__PL0_REF_CTRL__FREQMHZ $target_mhz \
] $ps_ip

set rst_ip      [create_bd_cell -type ip -vlnv xilinx.com:ip:proc_sys_reset proc_sys_reset_0]
set tb_ip       [create_bd_cell -type module -reference k26c_timebase_irq k26c_timebase_irq_0]
set_property CONFIG.PL_CLK_HZ [expr {$target_mhz * 1000000}] $tb_ip
set acp_ip      [create_bd_cell -type module -reference k26c_acp_push_engine k26c_acp_push_engine_0]
set hpc_ip      [create_bd_cell -type module -reference k26c_dma_bench_engine dma_hpc0]
set_property -dict [list CONFIG.MAGIC_ID {0x4B323643} CONFIG.DEFAULT_AXATTR {0x000000AF}] $hpc_ip
set hp_ip       [create_bd_cell -type module -reference k26c_dma_bench_engine dma_hp0]
set_property -dict [list CONFIG.MAGIC_ID {0x4B323648} CONFIG.DEFAULT_AXATTR {0x00000023}] $hp_ip
set ipc_ip      [create_bd_cell -type module -reference k26c_ipc_dp_bram k26c_ipc_dp_bram_0]
set hpm1_ip     [create_bd_cell -type module -reference k26c_axi4_bram128 k26c_axi4_bram128_0]
set hls_ip      [create_bd_cell -type ip -vlnv k26cbench:hls:k26c_hls_kernels:1.0 k26c_hls_kernels_0]

# Lightweight AXI Interconnects (control planes + HLS HP1 only)
set ic_fpd [create_bd_cell -type ip -vlnv xilinx.com:ip:axi_interconnect axi_ic_fpd]
set_property -dict [list CONFIG.NUM_SI {1} CONFIG.NUM_MI {6}] $ic_fpd

set ic_lpd [create_bd_cell -type ip -vlnv xilinx.com:ip:axi_interconnect axi_ic_lpd]
set_property -dict [list CONFIG.NUM_SI {1} CONFIG.NUM_MI {2}] $ic_lpd

set ic_hp1 [create_bd_cell -type ip -vlnv xilinx.com:ip:axi_interconnect axi_ic_hp1]
set_property -dict [list CONFIG.NUM_SI {1} CONFIG.NUM_MI {1}] $ic_hp1

# Constant 0 for pl_acpinact & VIO status pad
set c_zero1  [create_bd_cell -type ip -vlnv xilinx.com:ip:xlconstant const_zero_1]
set_property -dict [list CONFIG.CONST_WIDTH {1} CONFIG.CONST_VAL {0}] $c_zero1
set c_zero29 [create_bd_cell -type ip -vlnv xilinx.com:ip:xlconstant const_zero_29]
set_property -dict [list CONFIG.CONST_WIDTH {29} CONFIG.CONST_VAL {0}] $c_zero29

# IRQ concat -> pl_ps_irq0[2:0] (SPI 89=EL1, 90=R5F, 91=UIO)
set irq_cat [create_bd_cell -type ip -vlnv xilinx.com:ip:xlconcat xlconcat_irq]
set_property -dict [list CONFIG.NUM_PORTS {3}] $irq_cat

set status_cat [create_bd_cell -type ip -vlnv xilinx.com:ip:xlconcat xlconcat_status]
set_property -dict [list CONFIG.NUM_PORTS {4} CONFIG.IN0_WIDTH {1} CONFIG.IN1_WIDTH {1} CONFIG.IN2_WIDTH {1} CONFIG.IN3_WIDTH {29}] $status_cat

# VIO (live control of IRQ period, pause, manual trigger, latency threshold)
set vio_ip [create_bd_cell -type ip -vlnv xilinx.com:ip:vio vio_0]
set_property -dict [list \
    CONFIG.C_NUM_PROBE_IN {4} \
    CONFIG.C_PROBE_IN0_WIDTH {32} \
    CONFIG.C_PROBE_IN1_WIDTH {32} \
    CONFIG.C_PROBE_IN2_WIDTH {32} \
    CONFIG.C_PROBE_IN3_WIDTH {32} \
    CONFIG.C_NUM_PROBE_OUT {4} \
    CONFIG.C_PROBE_OUT0_WIDTH {32} \
    CONFIG.C_PROBE_OUT0_INIT_VAL {0x00000000} \
    CONFIG.C_PROBE_OUT1_WIDTH {32} \
    CONFIG.C_PROBE_OUT1_INIT_VAL {0x000007D0} \
    CONFIG.C_PROBE_OUT2_WIDTH {32} \
    CONFIG.C_PROBE_OUT2_INIT_VAL {0x00000000} \
    CONFIG.C_PROBE_OUT3_WIDTH {32} \
    CONFIG.C_PROBE_OUT3_INIT_VAL {0x00000190} \
] $vio_ip

# Lean Native ILA (5 probes max for Vivado BASIC license, 1024 depth)
set ila_ip [create_bd_cell -type ip -vlnv xilinx.com:ip:ila ila_0]
set_property -dict [list \
    CONFIG.C_MONITOR_TYPE {Native} \
    CONFIG.C_NUM_OF_PROBES {5} \
    CONFIG.C_PROBE0_WIDTH {3} \
    CONFIG.C_PROBE1_WIDTH {32} \
    CONFIG.C_PROBE2_WIDTH {1} \
    CONFIG.C_PROBE3_WIDTH {1} \
    CONFIG.C_PROBE4_WIDTH {9} \
    CONFIG.C_DATA_DEPTH {1024} \
] $ila_ip
set ila_cat [create_bd_cell -type ip -vlnv xilinx.com:ip:xlconcat xlconcat_ila]
set_property -dict [list CONFIG.NUM_PORTS {2} CONFIG.IN0_WIDTH {8} CONFIG.IN1_WIDTH {1}] $ila_cat

# Clocking (single synchronous pl_clk0 domain)
set clk_pin [get_bd_pins zynq_ultra_ps_e_0/pl_clk0]
connect_bd_net $clk_pin \
    [get_bd_pins proc_sys_reset_0/slowest_sync_clk] \
    [get_bd_pins zynq_ultra_ps_e_0/maxihpm0_fpd_aclk] \
    [get_bd_pins zynq_ultra_ps_e_0/maxihpm1_fpd_aclk] \
    [get_bd_pins zynq_ultra_ps_e_0/maxihpm0_lpd_aclk] \
    [get_bd_pins zynq_ultra_ps_e_0/saxiacp_fpd_aclk] \
    [get_bd_pins zynq_ultra_ps_e_0/saxihpc0_fpd_aclk] \
    [get_bd_pins zynq_ultra_ps_e_0/saxihp0_fpd_aclk] \
    [get_bd_pins zynq_ultra_ps_e_0/saxihp1_fpd_aclk] \
    [get_bd_pins axi_ic_fpd/ACLK] \
    [get_bd_pins axi_ic_fpd/S00_ACLK] \
    [get_bd_pins axi_ic_fpd/M00_ACLK] \
    [get_bd_pins axi_ic_fpd/M01_ACLK] \
    [get_bd_pins axi_ic_fpd/M02_ACLK] \
    [get_bd_pins axi_ic_fpd/M03_ACLK] \
    [get_bd_pins axi_ic_fpd/M04_ACLK] \
    [get_bd_pins axi_ic_fpd/M05_ACLK] \
    [get_bd_pins axi_ic_lpd/ACLK] \
    [get_bd_pins axi_ic_lpd/S00_ACLK] \
    [get_bd_pins axi_ic_lpd/M00_ACLK] \
    [get_bd_pins axi_ic_lpd/M01_ACLK] \
    [get_bd_pins axi_ic_hp1/ACLK] \
    [get_bd_pins axi_ic_hp1/S00_ACLK] \
    [get_bd_pins axi_ic_hp1/M00_ACLK] \
    [get_bd_pins k26c_timebase_irq_0/clk] \
    [get_bd_pins k26c_acp_push_engine_0/clk] \
    [get_bd_pins dma_hpc0/clk] \
    [get_bd_pins dma_hp0/clk] \
    [get_bd_pins k26c_ipc_dp_bram_0/clk] \
    [get_bd_pins k26c_axi4_bram128_0/clk] \
    [get_bd_pins k26c_hls_kernels_0/ap_clk] \
    [get_bd_pins vio_0/clk] \
    [get_bd_pins ila_0/clk]

# Resets
connect_bd_net [get_bd_pins zynq_ultra_ps_e_0/pl_resetn0] [get_bd_pins proc_sys_reset_0/ext_reset_in]
set rst_pin [get_bd_pins proc_sys_reset_0/peripheral_aresetn]
connect_bd_net $rst_pin \
    [get_bd_pins axi_ic_fpd/ARESETN] \
    [get_bd_pins axi_ic_fpd/S00_ARESETN] \
    [get_bd_pins axi_ic_fpd/M00_ARESETN] \
    [get_bd_pins axi_ic_fpd/M01_ARESETN] \
    [get_bd_pins axi_ic_fpd/M02_ARESETN] \
    [get_bd_pins axi_ic_fpd/M03_ARESETN] \
    [get_bd_pins axi_ic_fpd/M04_ARESETN] \
    [get_bd_pins axi_ic_fpd/M05_ARESETN] \
    [get_bd_pins axi_ic_lpd/ARESETN] \
    [get_bd_pins axi_ic_lpd/S00_ARESETN] \
    [get_bd_pins axi_ic_lpd/M00_ARESETN] \
    [get_bd_pins axi_ic_lpd/M01_ARESETN] \
    [get_bd_pins axi_ic_hp1/ARESETN] \
    [get_bd_pins axi_ic_hp1/S00_ARESETN] \
    [get_bd_pins axi_ic_hp1/M00_ARESETN] \
    [get_bd_pins k26c_timebase_irq_0/rst_n] \
    [get_bd_pins k26c_acp_push_engine_0/rst_n] \
    [get_bd_pins dma_hpc0/rst_n] \
    [get_bd_pins dma_hp0/rst_n] \
    [get_bd_pins k26c_ipc_dp_bram_0/rst_n] \
    [get_bd_pins k26c_axi4_bram128_0/rst_n] \
    [get_bd_pins k26c_hls_kernels_0/ap_rst_n]

# Control Planes
connect_bd_intf_net [get_bd_intf_pins zynq_ultra_ps_e_0/M_AXI_HPM0_FPD] [get_bd_intf_pins axi_ic_fpd/S00_AXI]
connect_bd_intf_net [get_bd_intf_pins axi_ic_fpd/M00_AXI] [get_bd_intf_pins k26c_timebase_irq_0/s_axi_fpd]
connect_bd_intf_net [get_bd_intf_pins axi_ic_fpd/M01_AXI] [get_bd_intf_pins k26c_acp_push_engine_0/s_axi_ctrl]
connect_bd_intf_net [get_bd_intf_pins axi_ic_fpd/M02_AXI] [get_bd_intf_pins dma_hpc0/s_axi_ctrl]
connect_bd_intf_net [get_bd_intf_pins axi_ic_fpd/M03_AXI] [get_bd_intf_pins k26c_ipc_dp_bram_0/s_axi_a]
connect_bd_intf_net [get_bd_intf_pins axi_ic_fpd/M04_AXI] [get_bd_intf_pins dma_hp0/s_axi_ctrl]
connect_bd_intf_net [get_bd_intf_pins axi_ic_fpd/M05_AXI] [get_bd_intf_pins k26c_hls_kernels_0/s_axi_control]

connect_bd_intf_net [get_bd_intf_pins zynq_ultra_ps_e_0/M_AXI_HPM0_LPD] [get_bd_intf_pins axi_ic_lpd/S00_AXI]
connect_bd_intf_net [get_bd_intf_pins axi_ic_lpd/M00_AXI] [get_bd_intf_pins k26c_timebase_irq_0/s_axi_lpd]
connect_bd_intf_net [get_bd_intf_pins axi_ic_lpd/M01_AXI] [get_bd_intf_pins k26c_ipc_dp_bram_0/s_axi_b]

# Direct Wire-to-Wire High-Speed Datapaths (ZERO SmartConnect Overhead!)
connect_bd_intf_net [get_bd_intf_pins zynq_ultra_ps_e_0/M_AXI_HPM1_FPD] [get_bd_intf_pins k26c_axi4_bram128_0/s_axi]
connect_bd_intf_net [get_bd_intf_pins k26c_acp_push_engine_0/m_axi_acp] [get_bd_intf_pins zynq_ultra_ps_e_0/S_AXI_ACP_FPD]
connect_bd_net      [get_bd_pins const_zero_1/dout]                      [get_bd_pins zynq_ultra_ps_e_0/pl_acpinact]
connect_bd_intf_net [get_bd_intf_pins dma_hpc0/m_axi_dma]                [get_bd_intf_pins zynq_ultra_ps_e_0/S_AXI_HPC0_FPD]
connect_bd_intf_net [get_bd_intf_pins dma_hp0/m_axi_dma]                 [get_bd_intf_pins zynq_ultra_ps_e_0/S_AXI_HP0_FPD]

# Vitis HLS HP1 (adapter for 64b->49b addr & ID width)
connect_bd_intf_net [get_bd_intf_pins k26c_hls_kernels_0/m_axi_gmem] [get_bd_intf_pins axi_ic_hp1/S00_AXI]
connect_bd_intf_net [get_bd_intf_pins axi_ic_hp1/M00_AXI]            [get_bd_intf_pins zynq_ultra_ps_e_0/S_AXI_HP1_FPD]

# Interrupts
connect_bd_net [get_bd_pins k26c_timebase_irq_0/irq_el1_out] [get_bd_pins xlconcat_irq/In0]
connect_bd_net [get_bd_pins k26c_timebase_irq_0/irq_r5f_out] [get_bd_pins xlconcat_irq/In1]
connect_bd_net [get_bd_pins k26c_timebase_irq_0/irq_uio_out] [get_bd_pins xlconcat_irq/In2]
connect_bd_net [get_bd_pins xlconcat_irq/dout]               [get_bd_pins zynq_ultra_ps_e_0/pl_ps_irq0]

# VIO Connections
connect_bd_net [get_bd_pins k26c_timebase_irq_0/vio_irq0_last_lat_out]  [get_bd_pins vio_0/probe_in0]
connect_bd_net [get_bd_pins k26c_timebase_irq_0/vio_irq0_max_lat_out]   [get_bd_pins vio_0/probe_in1]
connect_bd_net [get_bd_pins k26c_acp_push_engine_0/vio_acp_last_cyc_out] [get_bd_pins vio_0/probe_in2]
connect_bd_net [get_bd_pins k26c_acp_push_engine_0/acp_busy_out]        [get_bd_pins xlconcat_status/In0]
connect_bd_net [get_bd_pins dma_hpc0/dma_busy_out]                      [get_bd_pins xlconcat_status/In1]
connect_bd_net [get_bd_pins dma_hp0/dma_busy_out]                       [get_bd_pins xlconcat_status/In2]
connect_bd_net [get_bd_pins const_zero_29/dout]                         [get_bd_pins xlconcat_status/In3]
connect_bd_net [get_bd_pins xlconcat_status/dout]                       [get_bd_pins vio_0/probe_in3]

connect_bd_net [get_bd_pins vio_0/probe_out0] [get_bd_pins k26c_timebase_irq_0/vio_ctrl_in]
connect_bd_net [get_bd_pins vio_0/probe_out1] [get_bd_pins k26c_timebase_irq_0/vio_period_cyc_in]
connect_bd_net [get_bd_pins vio_0/probe_out2] [get_bd_pins k26c_timebase_irq_0/vio_pause_cyc_in]
connect_bd_net [get_bd_pins vio_0/probe_out3] [get_bd_pins k26c_timebase_irq_0/vio_lat_trig_thresh_in]

# Native ILA Connections (5 probes — Vivado BASIC license compliant)
connect_bd_net [get_bd_pins xlconcat_irq/dout]                           [get_bd_pins ila_0/probe0]
connect_bd_net [get_bd_pins k26c_timebase_irq_0/ila_irq0_live_cnt_out]   [get_bd_pins ila_0/probe1]
connect_bd_net [get_bd_pins k26c_timebase_irq_0/ila_fpd_ack_fire_out]    [get_bd_pins ila_0/probe2]
connect_bd_net [get_bd_pins k26c_acp_push_engine_0/ila_acp_awvalid_out]  [get_bd_pins ila_0/probe3]
connect_bd_net [get_bd_pins k26c_acp_push_engine_0/ila_acp_hs_out]       [get_bd_pins xlconcat_ila/In0]
connect_bd_net [get_bd_pins k26c_timebase_irq_0/ila_lat_exceeded_out]    [get_bd_pins xlconcat_ila/In1]
connect_bd_net [get_bd_pins xlconcat_ila/dout]                           [get_bd_pins ila_0/probe4]

# Deterministic Address Map (matching hardware/common/k26c_bench_regs.h bit-for-bit)
proc map_seg {path offset range} {
    set sseg [get_bd_addr_segs $path]
    if {$sseg eq ""} { error "Address segment not found: $path" }
    assign_bd_address -target_address_space [get_bd_addr_spaces zynq_ultra_ps_e_0/Data] $sseg -offset $offset -range $range
    puts "INFO: Mapped $path -> $offset ($range)"
}
map_seg "/k26c_timebase_irq_0/s_axi_fpd/reg0"      0xA0010000 64K
map_seg "/k26c_acp_push_engine_0/s_axi_ctrl/reg0"  0xA0020000 64K
map_seg "/dma_hpc0/s_axi_ctrl/reg0"                0xA0030000 64K
map_seg "/k26c_ipc_dp_bram_0/s_axi_a/reg0"         0xA0040000 16K
map_seg "/dma_hp0/s_axi_ctrl/reg0"                 0xA0050000 64K
map_seg "/k26c_hls_kernels_0/s_axi_control/Reg"    0xA0060000 64K
map_seg "/k26c_axi4_bram128_0/s_axi/reg0"          0xB0000000 32K
map_seg "/k26c_timebase_irq_0/s_axi_lpd/reg0"      0x80000000 64K
map_seg "/k26c_ipc_dp_bram_0/s_axi_b/reg0"         0x80010000 16K

if {$enable_saxi_lpd} {
    set_property -dict [list CONFIG.PSU__USE__S_AXI_GP6 {1} CONFIG.PSU__SAXIGP6__DATA_WIDTH {128}] $ps_ip
    set lpd_dma_ip [create_bd_cell -type module -reference k26c_dma_bench_engine dma_lpd]
    set_property -dict [list CONFIG.MAGIC_ID {0x4B32364C} CONFIG.DEFAULT_AXATTR {0x00000023}] $lpd_dma_ip
    set_property -dict [list CONFIG.NUM_SI {1} CONFIG.NUM_MI {7}] $ic_fpd
    connect_bd_net $clk_pin [get_bd_pins dma_lpd/clk] [get_bd_pins axi_ic_fpd/M06_ACLK] [get_bd_pins zynq_ultra_ps_e_0/saxi_lpd_aclk]
    connect_bd_net $rst_pin [get_bd_pins dma_lpd/rst_n] [get_bd_pins axi_ic_fpd/M06_ARESETN]
    connect_bd_intf_net [get_bd_intf_pins axi_ic_fpd/M06_AXI] [get_bd_intf_pins dma_lpd/s_axi_ctrl]
    connect_bd_intf_net [get_bd_intf_pins dma_lpd/m_axi_dma] [get_bd_intf_pins zynq_ultra_ps_e_0/S_AXI_LPD]
    map_seg "/dma_lpd/s_axi_ctrl/reg0" 0xA0070000 64K
    puts "INFO: Enabled 128-bit S_AXI_LPD DMA bridge (MAGIC=K26L) @ 0xA0070000"
}

assign_bd_address
save_bd_design
validate_bd_design

set bd_file [get_files ${bd_name}.bd]
set_property synth_checkpoint_mode None $bd_file
make_wrapper -files $bd_file -top
add_files -norecurse [file normalize "$prj_dir/${prj_name}.gen/sources_1/bd/${bd_name}/hdl/${bd_name}_wrapper.v"]
set_property top ${bd_name}_wrapper [current_fileset]
update_compile_order -fileset sources_1

set_param general.maxThreads 4
launch_runs synth_1 -jobs 2
wait_on_run synth_1
if {[get_property PROGRESS [get_runs synth_1]] ne "100%"} {
    error "k26c_bench Synthesis failed!"
}

launch_runs impl_1 -to_step write_bitstream -jobs 2
wait_on_run impl_1
if {[get_property PROGRESS [get_runs impl_1]] ne "100%"} {
    error "k26c_bench Implementation/Bitstream failed!"
}

set wns [get_property STATS.WNS [get_runs impl_1]]
set whs [get_property STATS.WHS [get_runs impl_1]]
puts "INFO: k26c_bench Implementation @ ${target_mhz} MHz done: WNS = $wns ns, WHS = $whs ns"

if {$wns < 0.0} {
    open_run impl_1
    report_timing_summary -delay_type max -report_unconstrained -check_timing_verbose -max_paths 10 -file "$build_dir/k26c_timing_summary.rpt"
    report_utilization -file "$build_dir/k26c_utilization.rpt"
    error "Timing failed: WNS ($wns ns) < 0.0 ns! Re-run with K26C_PL_MHZ=166 or 150."
}

open_run impl_1
report_timing_summary -delay_type max -report_unconstrained -check_timing_verbose -max_paths 10 -file "$build_dir/k26c_timing_summary.rpt"
report_utilization -file "$build_dir/k26c_utilization.rpt"

set fp_clk [open "$build_dir/achieved_pl_clk_hz.txt" "w"]
puts $fp_clk [expr {$target_mhz * 1000000}]
close $fp_clk

file copy -force "$prj_dir/${prj_name}.runs/impl_1/${bd_name}_wrapper.bit" "$build_dir/k26c_arch_bench.bit"
write_debug_probes -force "$build_dir/k26c_arch_bench.ltx"
write_hw_platform -fixed -include_bit -force -file "$build_dir/k26c_arch_bench.xsa"
puts "SUCCESS: Exported k26c_arch_bench.bit, .ltx, .xsa @ ${target_mhz} MHz"
exit
