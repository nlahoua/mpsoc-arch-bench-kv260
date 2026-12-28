# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
# Automated JTAG Capture via Vivado Hardware Manager (VIO control + System ILA CSV export)
# Usage: vivado -mode batch -source capture_ila_vio.tcl -tclargs <ltx_file> <out_dir>
set ltx_file [lindex $argv 0]
set out_dir  [lindex $argv 1]
file mkdir $out_dir

open_hw_manager
connect_hw_server -allow_non_jtag
open_hw_target

set dev [lindex [get_hw_devices xck26*] 0]
if {$dev eq ""} { set dev [lindex [get_hw_devices] 0] }
puts "INFO: Connected to JTAG device: $dev"

set_property PROBES.FILE $ltx_file $dev
set_property FULL_PROBES.FILE $ltx_file $dev
refresh_hw_device $dev

set vio [lindex [get_hw_vios] 0]
if {$vio ne ""} {
    puts "INFO: Driving VIO manual IRQ trigger & reading live probes..."
    set p_out0 [get_hw_probes -of_objects $vio *probe_out0*]
    set p_out1 [get_hw_probes -of_objects $vio *probe_out1*]
    set p_out2 [get_hw_probes -of_objects $vio *probe_out2*]
    set p_out3 [get_hw_probes -of_objects $vio *probe_out3*]

    # Read baseline VIO inputs & outputs safely
    refresh_hw_vio $vio
    set fp [open "$out_dir/vio_snapshot.txt" "w"]
    foreach p [get_hw_probes -of_objects $vio] {
        set props [list_property $p]
        if {[lsearch -exact $props "INPUT_VALUE"] >= 0} {
            puts $fp "$p (IN)  = [get_property INPUT_VALUE $p]"
        } elseif {[lsearch -exact $props "OUTPUT_VALUE"] >= 0} {
            puts $fp "$p (OUT) = [get_property OUTPUT_VALUE $p]"
        }
    }
    close $fp

    # Arm ILA on rising edge of pl_ps_irq0[0] (xlconcat_irq_dout[0])
    set ila [lindex [get_hw_ilas] 0]
    if {$ila ne ""} {
        set_property CONTROL.TRIGGER_POSITION 256 $ila
        set p_irq [get_hw_probes -of_objects $ila *xlconcat_irq_dout*]
        if {$p_irq ne ""} {
            set_property TRIGGER_COMPARE_VALUE eq3'bXX1 $p_irq
        }
        run_hw_ila $ila
        # Pulse VIO manual IRQ trigger (bit 1 of probe_out0)
        if {$p_out0 ne ""} {
            set_property OUTPUT_VALUE 00000002 $p_out0
            commit_hw_vio $vio
            after 50
            set_property OUTPUT_VALUE 00000000 $p_out0
            commit_hw_vio $vio
        }
        wait_on_hw_ila -timeout 10 $ila
        set data [upload_hw_ila_data $ila]
        write_hw_ila_data -force -csv_file "$out_dir/ila_irq_capture.csv" $data
        puts "SUCCESS: Exported $out_dir/ila_irq_capture.csv"

        # Second capture: trigger on S_AXI_ACP_FPD AWVALID (ila_acp_awvalid_out)
        catch {
            set p_awv [get_hw_probes -of_objects $ila *ila_acp_awvalid_out*]
            if {$p_awv ne ""} {
                if {$p_irq ne ""} {
                    set_property TRIGGER_COMPARE_VALUE eq3'bXXX $p_irq
                }
                set_property TRIGGER_COMPARE_VALUE eq1'b1 $p_awv
                set_property CONTROL.TRIGGER_POSITION 128 $ila
                run_hw_ila $ila
                puts "INFO: Waiting up to 15s for ACP AWVALID trigger..."
                wait_on_hw_ila -timeout 15 $ila
                set data2 [upload_hw_ila_data $ila]
                write_hw_ila_data -force -csv_file "$out_dir/ila_acp_capture.csv" $data2
                puts "SUCCESS: Exported $out_dir/ila_acp_capture.csv"
            }
        }
    }
}

close_hw_target
disconnect_hw_server
close_hw_manager
exit
