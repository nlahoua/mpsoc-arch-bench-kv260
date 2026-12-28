# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
# Vitis HLS 2026.2 Batch Synthesis & IP Export for k26c_hls_kernels
set script_dir [file normalize [file dirname [info script]]]
set hw_root    [file normalize "$script_dir/.."]
set work_dir   [file normalize "$hw_root/build/hls"]
set out_zip    [file normalize "$hw_root/build/ip/k26c_hls_kernels_ip.zip"]
file mkdir [file dirname $out_zip]
file mkdir $work_dir
cd $work_dir

open_project -reset p
set_top k26c_hls_kernels
add_files "$script_dir/k26c_hls_kernels.h"
add_files "$script_dir/k26c_hls_kernels.cpp" -cflags "-std=c++17"
add_files -tb "$script_dir/tb_k26c_hls_kernels.cpp" -cflags "-std=c++17"

open_solution -reset "s"
set_part {xck26-sfvc784-2LV-c}
create_clock -period 4.0 -name default
config_interface -m_axi_addr64=true -m_axi_alignment_byte_size=16 -m_axi_max_widen_bitwidth=128

csim_design -clean -O
csynth_design
export_design -rtl verilog -format ip_catalog -vendor k26cbench -library hls -version 1.0 -output $out_zip

set rpt_src "$work_dir/p/s/syn/report/k26c_hls_kernels_csynth.rpt"
if {[file exists $rpt_src]} {
    file copy -force $rpt_src "$work_dir/k26c_hls_kernels_csynth.rpt"
    puts "INFO: Copied csynth report to $work_dir/k26c_hls_kernels_csynth.rpt"
}
set hw_hdr "$work_dir/p/s/impl/ip/drivers/k26c_hls_kernels_v1_0/src/xk26c_hls_kernels_hw.h"
if {[file exists $hw_hdr]} {
    file copy -force $hw_hdr "$work_dir/xk26c_hls_kernels_hw.h"
    puts "INFO: Copied HW register header to $work_dir/xk26c_hls_kernels_hw.h"
}
exit
