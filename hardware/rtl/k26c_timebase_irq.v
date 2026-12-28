// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
`timescale 1ns / 1ps
/*
 * Kria K26C Architecture Evaluation — 64-Bit Timebase, 3-Channel Programmable
 * IRQ + Pause Generator, Cycle-Exact IRQ->Ack Latency Counters, 3x BRAM Histograms,
 * and Vivado VIO / System ILA Hooks.
 *
 * Dual Independent AXI4-Lite Slaves:
 *   - s_axi_fpd (0xA001_0000): Cortex-A53 FPD (control, IRQ0/2 ack, stats, histograms)
 *   - s_axi_lpd (0x8000_0000): Cortex-R5F_0 LPD (low-latency timebase, IRQ1 ack, scratch)
 */
module k26c_timebase_irq #(
    parameter [31:0] PL_CLK_HZ = 32'd200000000
) (
    (* X_INTERFACE_INFO = "xilinx.com:signal:clock:1.0 clk CLK" *)
    (* X_INTERFACE_PARAMETER = "ASSOCIATED_BUSIF s_axi_fpd:s_axi_lpd, ASSOCIATED_RESET rst_n" *)
    input  wire        clk,
    (* X_INTERFACE_INFO = "xilinx.com:signal:reset:1.0 rst_n RST" *)
    (* X_INTERFACE_PARAMETER = "POLARITY ACTIVE_LOW" *)
    input  wire        rst_n,

    output wire [63:0] time64_out,

    /* 3 Interrupt Lines -> pl_ps_irq0[2:0] (SPI 89=EL1, SPI 90=R5F, SPI 91=UIO) */
    output wire        irq_el1_out,
    output wire        irq_r5f_out,
    output wire        irq_uio_out,

    /* VIO Live Control Inputs */
    input  wire [31:0] vio_ctrl_in,           /* bit0=override_en, bit1=manual_trig, bit2=clear_stats */
    input  wire [31:0] vio_period_cyc_in,
    input  wire [31:0] vio_pause_cyc_in,
    input  wire [31:0] vio_lat_trig_thresh_in,

    /* VIO & System ILA Observation Outputs */
    output wire [31:0] vio_irq0_last_lat_out,
    output wire [31:0] vio_irq0_max_lat_out,
    output wire [31:0] ila_irq0_live_cnt_out,
    output wire        ila_lat_exceeded_out,
    output wire        ila_fpd_ack_fire_out,

    /* AXI4-Lite Slave Port 0: A53 FPD (0xA001_0000) */
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 s_axi_fpd AWADDR" *)
    (* X_INTERFACE_PARAMETER = "PROTOCOL AXI4LITE, DATA_WIDTH 32, ADDR_WIDTH 16" *)
    input  wire [15:0] s_axi_fpd_awaddr,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 s_axi_fpd AWPROT" *)
    input  wire [2:0]  s_axi_fpd_awprot,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 s_axi_fpd AWVALID" *)
    input  wire        s_axi_fpd_awvalid,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 s_axi_fpd AWREADY" *)
    output wire        s_axi_fpd_awready,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 s_axi_fpd WDATA" *)
    input  wire [31:0] s_axi_fpd_wdata,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 s_axi_fpd WSTRB" *)
    input  wire [3:0]  s_axi_fpd_wstrb,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 s_axi_fpd WVALID" *)
    input  wire        s_axi_fpd_wvalid,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 s_axi_fpd WREADY" *)
    output wire        s_axi_fpd_wready,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 s_axi_fpd BRESP" *)
    output wire [1:0]  s_axi_fpd_bresp,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 s_axi_fpd BVALID" *)
    output reg         s_axi_fpd_bvalid,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 s_axi_fpd BREADY" *)
    input  wire        s_axi_fpd_bready,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 s_axi_fpd ARADDR" *)
    input  wire [15:0] s_axi_fpd_araddr,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 s_axi_fpd ARPROT" *)
    input  wire [2:0]  s_axi_fpd_arprot,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 s_axi_fpd ARVALID" *)
    input  wire        s_axi_fpd_arvalid,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 s_axi_fpd ARREADY" *)
    output wire        s_axi_fpd_arready,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 s_axi_fpd RDATA" *)
    output reg  [31:0] s_axi_fpd_rdata,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 s_axi_fpd RRESP" *)
    output wire [1:0]  s_axi_fpd_rresp,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 s_axi_fpd RVALID" *)
    output reg         s_axi_fpd_rvalid,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 s_axi_fpd RREADY" *)
    input  wire        s_axi_fpd_rready,

    /* AXI4-Lite Slave Port 1: R5F_0 LPD (0x8000_0000) */
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 s_axi_lpd AWADDR" *)
    (* X_INTERFACE_PARAMETER = "PROTOCOL AXI4LITE, DATA_WIDTH 32, ADDR_WIDTH 16" *)
    input  wire [15:0] s_axi_lpd_awaddr,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 s_axi_lpd AWPROT" *)
    input  wire [2:0]  s_axi_lpd_awprot,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 s_axi_lpd AWVALID" *)
    input  wire        s_axi_lpd_awvalid,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 s_axi_lpd AWREADY" *)
    output wire        s_axi_lpd_awready,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 s_axi_lpd WDATA" *)
    input  wire [31:0] s_axi_lpd_wdata,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 s_axi_lpd WSTRB" *)
    input  wire [3:0]  s_axi_lpd_wstrb,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 s_axi_lpd WVALID" *)
    input  wire        s_axi_lpd_wvalid,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 s_axi_lpd WREADY" *)
    output wire        s_axi_lpd_wready,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 s_axi_lpd BRESP" *)
    output wire [1:0]  s_axi_lpd_bresp,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 s_axi_lpd BVALID" *)
    output reg         s_axi_lpd_bvalid,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 s_axi_lpd BREADY" *)
    input  wire        s_axi_lpd_bready,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 s_axi_lpd ARADDR" *)
    input  wire [15:0] s_axi_lpd_araddr,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 s_axi_lpd ARPROT" *)
    input  wire [2:0]  s_axi_lpd_arprot,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 s_axi_lpd ARVALID" *)
    input  wire        s_axi_lpd_arvalid,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 s_axi_lpd ARREADY" *)
    output wire        s_axi_lpd_arready,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 s_axi_lpd RDATA" *)
    output reg  [31:0] s_axi_lpd_rdata,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 s_axi_lpd RRESP" *)
    output wire [1:0]  s_axi_lpd_rresp,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 s_axi_lpd RVALID" *)
    output reg         s_axi_lpd_rvalid,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 s_axi_lpd RREADY" *)
    input  wire        s_axi_lpd_rready
);
    localparam [31:0] MAGIC_VAL = 32'h4B323654; /* "K26T" */
    localparam [31:0] VER_VAL   = 32'h00010000;

    /* 64-bit global free-running cycle counter */
    reg [63:0] time64;
    reg [31:0] fpd_time_hi_shadow;
    reg [31:0] lpd_time_hi_shadow;
    reg [31:0] scratch_fpd;
    reg [31:0] scratch_lpd;
    assign time64_out = time64;

    /* 3 IRQ channel registers */
    reg [31:0] irq_ctrl      [0:2];
    reg [31:0] irq_period    [0:2];
    reg [31:0] irq_burst_len [0:2];
    reg [31:0] irq_pause     [0:2];
    reg [31:0] irq_deadline  [0:2];

    reg        irq_pending   [0:2];
    reg        irq_in_pause  [0:2];
    reg [31:0] irq_timer     [0:2];
    reg [31:0] irq_burst_cnt [0:2];
    reg [31:0] irq_lat_cnt   [0:2];
    reg [31:0] irq_last_lat  [0:2];
    reg [31:0] irq_min_lat   [0:2];
    reg [31:0] irq_max_lat   [0:2];
    reg [31:0] irq_count     [0:2];
    reg [31:0] irq_misses    [0:2];

    reg [2:0]  hist_clr_pulse;
    reg [3:0]  hist_shift    [0:2];
    reg [2:0]  hist_sample_vld;
    reg [31:0] hist_sample_val [0:2];
    wire [31:0] hist_rd_data   [0:2];
    wire [31:0] hist_tot       [0:2];
    wire [31:0] hist_min       [0:2];
    wire [31:0] hist_max       [0:2];
    wire [31:0] hist_miss      [0:2];
    reg  [5:0]  hist_rd_addr;

    assign irq_el1_out = irq_pending[0];
    assign irq_r5f_out = irq_pending[1];
    assign irq_uio_out = irq_pending[2];

    assign vio_irq0_last_lat_out = irq_last_lat[0];
    assign vio_irq0_max_lat_out  = irq_max_lat[0];
    assign ila_irq0_live_cnt_out = irq_lat_cnt[0];
    assign ila_lat_exceeded_out  = irq_pending[0] && (vio_lat_trig_thresh_in != 32'd0) &&
                                   (irq_lat_cnt[0] >= vio_lat_trig_thresh_in);

    genvar g;
    generate
        for (g = 0; g < 3; g = g + 1) begin : gen_hist
            k26c_hist_bram u_hist (
                .clk(clk), .rst_n(rst_n),
                .clear(hist_clr_pulse[g] | vio_ctrl_in[2]),
                .bin_shift(hist_shift[g]),
                .sample_valid(hist_sample_vld[g]),
                .sample_cycles(hist_sample_val[g]),
                .deadline_cycles(irq_deadline[g]),
                .rd_addr(hist_rd_addr),
                .rd_data(hist_rd_data[g]),
                .total_count(hist_tot[g]),
                .min_val(hist_min[g]),
                .max_val(hist_max[g]),
                .miss_count(hist_miss[g])
            );
        end
    endgenerate

    /* Synchronize VIO manual trigger edge */
    reg vio_trig_d;
    wire vio_trig_rise = vio_ctrl_in[1] & ~vio_trig_d;
    wire vio_ov_en     = vio_ctrl_in[0];

    /* Simple single-beat AXI4-Lite handshake (FPD) */
    assign s_axi_fpd_awready = ~s_axi_fpd_bvalid;
    assign s_axi_fpd_wready  = ~s_axi_fpd_bvalid;
    assign s_axi_fpd_bresp   = 2'b00;
    assign s_axi_fpd_arready = ~s_axi_fpd_rvalid;
    assign s_axi_fpd_rresp   = 2'b00;

    wire fpd_wr_fire = s_axi_fpd_awvalid && s_axi_fpd_wvalid && !s_axi_fpd_bvalid;
    wire fpd_rd_fire = s_axi_fpd_arvalid && !s_axi_fpd_rvalid;
    assign ila_fpd_ack_fire_out = fpd_wr_fire && (s_axi_fpd_awaddr[11:0] == 12'h050);

    /* Simple single-beat AXI4-Lite handshake (LPD) */
    assign s_axi_lpd_awready = ~s_axi_lpd_bvalid;
    assign s_axi_lpd_wready  = ~s_axi_lpd_bvalid;
    assign s_axi_lpd_bresp   = 2'b00;
    assign s_axi_lpd_arready = ~s_axi_lpd_rvalid;
    assign s_axi_lpd_rresp   = 2'b00;

    wire lpd_wr_fire = s_axi_lpd_awvalid && s_axi_lpd_wvalid && !s_axi_lpd_bvalid;
    wire lpd_rd_fire = s_axi_lpd_arvalid && !s_axi_lpd_rvalid;

    integer ch;
    always @(posedge clk) begin
        if (!rst_n) begin
            time64 <= 64'd0;
            fpd_time_hi_shadow <= 32'd0;
            lpd_time_hi_shadow <= 32'd0;
            scratch_fpd <= 32'd0;
            scratch_lpd <= 32'd0;
            s_axi_fpd_bvalid <= 1'b0;
            s_axi_fpd_rvalid <= 1'b0;
            s_axi_fpd_rdata  <= 32'd0;
            s_axi_lpd_bvalid <= 1'b0;
            s_axi_lpd_rvalid <= 1'b0;
            s_axi_lpd_rdata  <= 32'd0;
            hist_clr_pulse   <= 3'b000;
            hist_rd_addr     <= 6'd0;
            vio_trig_d       <= 1'b0;
            for (ch = 0; ch < 3; ch = ch + 1) begin
                irq_ctrl[ch]        <= 32'd0;
                irq_period[ch]      <= 32'd2000;  /* 10 us @ 200 MHz */
                irq_burst_len[ch]   <= 32'd0;
                irq_pause[ch]       <= 32'd0;
                irq_deadline[ch]    <= 32'd2000;
                irq_pending[ch]     <= 1'b0;
                irq_in_pause[ch]    <= 1'b0;
                irq_timer[ch]       <= 32'd0;
                irq_burst_cnt[ch]   <= 32'd0;
                irq_lat_cnt[ch]     <= 32'd0;
                irq_last_lat[ch]    <= 32'd0;
                irq_min_lat[ch]     <= 32'hFFFFFFFF;
                irq_max_lat[ch]     <= 32'd0;
                irq_count[ch]       <= 32'd0;
                irq_misses[ch]      <= 32'd0;
                hist_shift[ch]      <= 4'd2;
                hist_sample_vld[ch] <= 1'b0;
                hist_sample_val[ch] <= 32'd0;
            end
        end else begin
            time64 <= time64 + 64'd1;
            hist_clr_pulse <= 3'b000;
            vio_trig_d <= vio_ctrl_in[1];
            for (ch = 0; ch < 3; ch = ch + 1)
                hist_sample_vld[ch] <= 1'b0;

            /* ---------- Periodic IRQ + Pause State Machine ---------- */
            for (ch = 0; ch < 3; ch = ch + 1) begin
                if (irq_pending[ch]) begin
                    irq_lat_cnt[ch] <= irq_lat_cnt[ch] + 32'd1;
                end

                if (irq_ctrl[ch][0]) begin
                    /* Periodic generator active */
                    if (irq_in_pause[ch]) begin
                        if (irq_timer[ch] + 32'd1 >= ((vio_ov_en && ch == 0) ? vio_pause_cyc_in : irq_pause[ch])) begin
                            irq_in_pause[ch]  <= 1'b0;
                            irq_timer[ch]     <= 32'd0;
                            irq_burst_cnt[ch] <= 32'd0;
                        end else begin
                            irq_timer[ch] <= irq_timer[ch] + 32'd1;
                        end
                    end else begin
                        if (irq_timer[ch] + 32'd1 >= ((vio_ov_en && ch == 0 && vio_period_cyc_in != 32'd0) ? vio_period_cyc_in : irq_period[ch])) begin
                            irq_timer[ch] <= 32'd0;
                            if (!irq_pending[ch]) begin
                                irq_pending[ch] <= 1'b1;
                                irq_lat_cnt[ch] <= 32'd0;
                                irq_count[ch]   <= irq_count[ch] + 32'd1;
                            end else begin
                                irq_misses[ch]  <= irq_misses[ch] + 32'd1;
                            end
                            if (irq_burst_len[ch] != 32'd0 && irq_pause[ch] != 32'd0) begin
                                if (irq_burst_cnt[ch] + 32'd1 >= irq_burst_len[ch]) begin
                                    irq_in_pause[ch]  <= 1'b1;
                                    irq_burst_cnt[ch] <= 32'd0;
                                end else begin
                                    irq_burst_cnt[ch] <= irq_burst_cnt[ch] + 32'd1;
                                end
                            end
                        end else begin
                            irq_timer[ch] <= irq_timer[ch] + 32'd1;
                        end
                    end
                end
            end

            /* VIO manual trigger fires IRQ0 */
            if (vio_trig_rise && !irq_pending[0]) begin
                irq_pending[0] <= 1'b1;
                irq_lat_cnt[0] <= 32'd0;
                irq_count[0]   <= irq_count[0] + 32'd1;
            end

            /* ---------- FPD AXI4-Lite Write ---------- */
            if (s_axi_fpd_bvalid && s_axi_fpd_bready)
                s_axi_fpd_bvalid <= 1'b0;

            if (fpd_wr_fire) begin
                s_axi_fpd_bvalid <= 1'b1;
                case (s_axi_fpd_awaddr[11:0])
                    12'h014: scratch_fpd <= s_axi_fpd_wdata;
                    12'h01C: begin
                        hist_clr_pulse <= s_axi_fpd_wdata[2:0];
                        for (ch = 0; ch < 3; ch = ch + 1) begin
                            if (s_axi_fpd_wdata[ch]) begin
                                irq_min_lat[ch] <= 32'hFFFFFFFF;
                                irq_max_lat[ch] <= 32'd0;
                                irq_count[ch]   <= 32'd0;
                                irq_misses[ch]  <= 32'd0;
                            end
                        end
                    end
                    12'h110: hist_shift[0] <= s_axi_fpd_wdata[3:0];
                    12'h130: hist_shift[1] <= s_axi_fpd_wdata[3:0];
                    12'h150: hist_shift[2] <= s_axi_fpd_wdata[3:0];
                    default: begin
                        /* IRQ0..2 channel register decode (0x040, 0x080, 0x0C0) */
                        if (s_axi_fpd_awaddr[11:6] >= 6'd1 && s_axi_fpd_awaddr[11:6] <= 6'd3) begin
                            ch = (s_axi_fpd_awaddr[7:6] == 2'd3) ? 2 : ((s_axi_fpd_awaddr[7:6] == 2'd2) ? 1 : 0);
                            case (s_axi_fpd_awaddr[5:0])
                                6'h00: begin
                                    irq_ctrl[ch] <= {29'd0, s_axi_fpd_wdata[2:0]};
                                    if (!s_axi_fpd_wdata[0]) begin
                                        irq_pending[ch]  <= 1'b0;
                                        irq_in_pause[ch] <= 1'b0;
                                        irq_timer[ch]    <= 32'd0;
                                    end
                                    if (s_axi_fpd_wdata[2] && !irq_pending[ch]) begin
                                        irq_pending[ch] <= 1'b1;
                                        irq_lat_cnt[ch] <= 32'd0;
                                        irq_count[ch]   <= irq_count[ch] + 32'd1;
                                    end
                                end
                                6'h04: irq_period[ch]    <= s_axi_fpd_wdata;
                                6'h08: irq_burst_len[ch] <= s_axi_fpd_wdata;
                                6'h0C: irq_pause[ch]     <= s_axi_fpd_wdata;
                                6'h10: begin /* ACK */
                                    if (irq_pending[ch]) begin
                                        irq_pending[ch]     <= 1'b0;
                                        irq_last_lat[ch]    <= irq_lat_cnt[ch];
                                        if (irq_lat_cnt[ch] < irq_min_lat[ch]) irq_min_lat[ch] <= irq_lat_cnt[ch];
                                        if (irq_lat_cnt[ch] > irq_max_lat[ch]) irq_max_lat[ch] <= irq_lat_cnt[ch];
                                        hist_sample_vld[ch] <= 1'b1;
                                        hist_sample_val[ch] <= irq_lat_cnt[ch];
                                    end
                                end
                                6'h28: irq_deadline[ch]  <= s_axi_fpd_wdata;
                                default: ;
                            endcase
                        end
                    end
                endcase
            end

            /* ---------- FPD AXI4-Lite Read ---------- */
            if (s_axi_fpd_rvalid && s_axi_fpd_rready)
                s_axi_fpd_rvalid <= 1'b0;

            if (fpd_rd_fire) begin
                s_axi_fpd_rvalid <= 1'b1;
                hist_rd_addr <= s_axi_fpd_araddr[7:2];
                case (s_axi_fpd_araddr[11:0])
                    12'h000: s_axi_fpd_rdata <= MAGIC_VAL;
                    12'h004: s_axi_fpd_rdata <= VER_VAL;
                    12'h008: s_axi_fpd_rdata <= PL_CLK_HZ;
                    12'h00C: begin
                        s_axi_fpd_rdata    <= time64[31:0];
                        fpd_time_hi_shadow <= time64[63:32];
                    end
                    12'h010: s_axi_fpd_rdata <= fpd_time_hi_shadow;
                    12'h014: s_axi_fpd_rdata <= scratch_fpd;
                    12'h018: s_axi_fpd_rdata <= vio_ctrl_in;
                    12'h100: s_axi_fpd_rdata <= hist_tot[0];
                    12'h104: s_axi_fpd_rdata <= hist_min[0];
                    12'h108: s_axi_fpd_rdata <= hist_max[0];
                    12'h10C: s_axi_fpd_rdata <= hist_miss[0];
                    12'h110: s_axi_fpd_rdata <= {28'd0, hist_shift[0]};
                    12'h120: s_axi_fpd_rdata <= hist_tot[1];
                    12'h124: s_axi_fpd_rdata <= hist_min[1];
                    12'h128: s_axi_fpd_rdata <= hist_max[1];
                    12'h12C: s_axi_fpd_rdata <= hist_miss[1];
                    12'h130: s_axi_fpd_rdata <= {28'd0, hist_shift[1]};
                    12'h140: s_axi_fpd_rdata <= hist_tot[2];
                    12'h144: s_axi_fpd_rdata <= hist_min[2];
                    12'h148: s_axi_fpd_rdata <= hist_max[2];
                    12'h14C: s_axi_fpd_rdata <= hist_miss[2];
                    12'h150: s_axi_fpd_rdata <= {28'd0, hist_shift[2]};
                    default: begin
                        if (s_axi_fpd_araddr[11:6] >= 6'd1 && s_axi_fpd_araddr[11:6] <= 6'd3) begin
                            ch = (s_axi_fpd_araddr[7:6] == 2'd3) ? 2 : ((s_axi_fpd_araddr[7:6] == 2'd2) ? 1 : 0);
                            case (s_axi_fpd_araddr[5:0])
                                6'h00: s_axi_fpd_rdata <= irq_ctrl[ch];
                                6'h04: s_axi_fpd_rdata <= irq_period[ch];
                                6'h08: s_axi_fpd_rdata <= irq_burst_len[ch];
                                6'h0C: s_axi_fpd_rdata <= irq_pause[ch];
                                6'h14: s_axi_fpd_rdata <= irq_last_lat[ch];
                                6'h18: s_axi_fpd_rdata <= irq_min_lat[ch];
                                6'h1C: s_axi_fpd_rdata <= irq_max_lat[ch];
                                6'h20: s_axi_fpd_rdata <= irq_count[ch];
                                6'h24: s_axi_fpd_rdata <= irq_misses[ch];
                                6'h28: s_axi_fpd_rdata <= irq_deadline[ch];
                                6'h2C: s_axi_fpd_rdata <= {30'd0, irq_in_pause[ch], irq_pending[ch]};
                                default: s_axi_fpd_rdata <= 32'd0;
                            endcase
                        end else if (s_axi_fpd_araddr[11:8] == 4'h2) begin
                            s_axi_fpd_rdata <= hist_rd_data[0];
                        end else if (s_axi_fpd_araddr[11:8] == 4'h3) begin
                            s_axi_fpd_rdata <= hist_rd_data[1];
                        end else if (s_axi_fpd_araddr[11:8] == 4'h4) begin
                            s_axi_fpd_rdata <= hist_rd_data[2];
                        end else begin
                            s_axi_fpd_rdata <= 32'd0;
                        end
                    end
                endcase
            end

            /* ---------- LPD AXI4-Lite Write (R5F_0 low-latency port) ---------- */
            if (s_axi_lpd_bvalid && s_axi_lpd_bready)
                s_axi_lpd_bvalid <= 1'b0;

            if (lpd_wr_fire) begin
                s_axi_lpd_bvalid <= 1'b1;
                case (s_axi_lpd_awaddr[11:0])
                    12'h014: scratch_lpd <= s_axi_lpd_wdata;
                    12'h080: begin /* IRQ1 CTRL from R5F */
                        irq_ctrl[1] <= {29'd0, s_axi_lpd_wdata[2:0]};
                        if (!s_axi_lpd_wdata[0]) begin
                            irq_pending[1]  <= 1'b0;
                            irq_in_pause[1] <= 1'b0;
                            irq_timer[1]    <= 32'd0;
                        end
                    end
                    12'h084: irq_period[1]    <= s_axi_lpd_wdata;
                    12'h088: irq_burst_len[1] <= s_axi_lpd_wdata;
                    12'h08C: irq_pause[1]     <= s_axi_lpd_wdata;
                    12'h090: begin /* IRQ1 ACK from R5F */
                        if (irq_pending[1]) begin
                            irq_pending[1]     <= 1'b0;
                            irq_last_lat[1]    <= irq_lat_cnt[1];
                            if (irq_lat_cnt[1] < irq_min_lat[1]) irq_min_lat[1] <= irq_lat_cnt[1];
                            if (irq_lat_cnt[1] > irq_max_lat[1]) irq_max_lat[1] <= irq_lat_cnt[1];
                            hist_sample_vld[1] <= 1'b1;
                            hist_sample_val[1] <= irq_lat_cnt[1];
                        end
                    end
                    default: ;
                endcase
            end

            /* ---------- LPD AXI4-Lite Read (R5F_0 low-latency port) ---------- */
            if (s_axi_lpd_rvalid && s_axi_lpd_rready)
                s_axi_lpd_rvalid <= 1'b0;

            if (lpd_rd_fire) begin
                s_axi_lpd_rvalid <= 1'b1;
                case (s_axi_lpd_araddr[11:0])
                    12'h000: s_axi_lpd_rdata <= MAGIC_VAL;
                    12'h004: s_axi_lpd_rdata <= VER_VAL;
                    12'h008: s_axi_lpd_rdata <= PL_CLK_HZ;
                    12'h00C: begin
                        s_axi_lpd_rdata    <= time64[31:0];
                        lpd_time_hi_shadow <= time64[63:32];
                    end
                    12'h010: s_axi_lpd_rdata <= lpd_time_hi_shadow;
                    12'h014: s_axi_lpd_rdata <= scratch_lpd;
                    12'h094: s_axi_lpd_rdata <= irq_last_lat[1];
                    12'h098: s_axi_lpd_rdata <= irq_min_lat[1];
                    12'h09C: s_axi_lpd_rdata <= irq_max_lat[1];
                    12'h0A0: s_axi_lpd_rdata <= irq_count[1];
                    12'h0A4: s_axi_lpd_rdata <= irq_misses[1];
                    default: s_axi_lpd_rdata <= 32'd0;
                endcase
            end
        end
    end
endmodule
