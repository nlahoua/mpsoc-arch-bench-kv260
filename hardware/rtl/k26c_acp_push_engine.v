// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
`timescale 1ns / 1ps
/*
 * Kria K26C — Peak-Performance 4-Outstanding Pipelined S_AXI_ACP_FPD Engine (128-bit)
 *
 * Strictly generates ONLY ZynqMP ACP-legal transactions:
 *   - 16-byte single beat : AxLEN = 8'd0, AxSIZE = 3'b100, address 16-byte aligned
 *   - 64-byte cache-line  : AxLEN = 8'd3, AxSIZE = 3'b100, address 64-byte aligned
 * Default attributes for Non-Secure Linux L2 Cache Coherency:
 *   - AxCACHE = 4'b1111 (Write-Back, Read/Write Allocate)
 *   - AxPROT  = 3'b010  (Non-Secure, Normal, Data)
 *   - AxUSER  = 2'b01   (Outer-Shareable / coherent enable)
 *
 * Decoupled AW/W/B and AR/R channels support up to 4 concurrent outstanding transactions
 * with ZERO W-channel bubble cycles between consecutive cache-line bursts!
 * Exact per-slot cycle timestamping (tx_start_t[0:3]) feeds min/max/last & BRAM histogram.
 */
module k26c_acp_push_engine (
    (* X_INTERFACE_INFO = "xilinx.com:signal:clock:1.0 clk CLK" *)
    (* X_INTERFACE_PARAMETER = "ASSOCIATED_BUSIF s_axi_ctrl:m_axi_acp, ASSOCIATED_RESET rst_n" *)
    input  wire         clk,
    (* X_INTERFACE_INFO = "xilinx.com:signal:reset:1.0 rst_n RST" *)
    (* X_INTERFACE_PARAMETER = "POLARITY ACTIVE_LOW" *)
    input  wire         rst_n,

    output wire [31:0]  vio_acp_last_cyc_out,
    output wire         acp_busy_out,
    output wire         ila_acp_awvalid_out,
    output wire [7:0]   ila_acp_hs_out,

    /* AXI4-Lite Control Slave (0xA002_0000) */
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 s_axi_ctrl AWADDR" *)
    (* X_INTERFACE_PARAMETER = "PROTOCOL AXI4LITE, DATA_WIDTH 32, ADDR_WIDTH 16" *)
    input  wire [15:0]  s_axi_ctrl_awaddr,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 s_axi_ctrl AWPROT" *)
    input  wire [2:0]   s_axi_ctrl_awprot,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 s_axi_ctrl AWVALID" *)
    input  wire         s_axi_ctrl_awvalid,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 s_axi_ctrl AWREADY" *)
    output wire         s_axi_ctrl_awready,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 s_axi_ctrl WDATA" *)
    input  wire [31:0]  s_axi_ctrl_wdata,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 s_axi_ctrl WSTRB" *)
    input  wire [3:0]   s_axi_ctrl_wstrb,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 s_axi_ctrl WVALID" *)
    input  wire         s_axi_ctrl_wvalid,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 s_axi_ctrl WREADY" *)
    output wire         s_axi_ctrl_wready,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 s_axi_ctrl BRESP" *)
    output wire [1:0]   s_axi_ctrl_bresp,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 s_axi_ctrl BVALID" *)
    output reg          s_axi_ctrl_bvalid,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 s_axi_ctrl BREADY" *)
    input  wire         s_axi_ctrl_bready,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 s_axi_ctrl ARADDR" *)
    input  wire [15:0]  s_axi_ctrl_araddr,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 s_axi_ctrl ARPROT" *)
    input  wire [2:0]   s_axi_ctrl_arprot,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 s_axi_ctrl ARVALID" *)
    input  wire         s_axi_ctrl_arvalid,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 s_axi_ctrl ARREADY" *)
    output wire         s_axi_ctrl_arready,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 s_axi_ctrl RDATA" *)
    output reg  [31:0]  s_axi_ctrl_rdata,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 s_axi_ctrl RRESP" *)
    output wire [1:0]   s_axi_ctrl_rresp,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 s_axi_ctrl RVALID" *)
    output reg          s_axi_ctrl_rvalid,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 s_axi_ctrl RREADY" *)
    input  wire         s_axi_ctrl_rready,

    /* AXI4 Full 128-bit Master -> S_AXI_ACP_FPD (direct wire-to-wire) */
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 m_axi_acp AWID" *)
    (* X_INTERFACE_PARAMETER = "PROTOCOL AXI4, DATA_WIDTH 128, ADDR_WIDTH 40, ID_WIDTH 5, AWUSER_WIDTH 2, ARUSER_WIDTH 2, SUPPORTS_NARROW_BURST 0" *)
    output wire [4:0]   m_axi_acp_awid,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 m_axi_acp AWADDR" *)
    output reg  [39:0]  m_axi_acp_awaddr,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 m_axi_acp AWLEN" *)
    output reg  [7:0]   m_axi_acp_awlen,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 m_axi_acp AWSIZE" *)
    output wire [2:0]   m_axi_acp_awsize,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 m_axi_acp AWBURST" *)
    output wire [1:0]   m_axi_acp_awburst,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 m_axi_acp AWLOCK" *)
    output wire         m_axi_acp_awlock,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 m_axi_acp AWCACHE" *)
    output wire [3:0]   m_axi_acp_awcache,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 m_axi_acp AWPROT" *)
    output wire [2:0]   m_axi_acp_awprot,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 m_axi_acp AWQOS" *)
    output wire [3:0]   m_axi_acp_awqos,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 m_axi_acp AWUSER" *)
    output wire [1:0]   m_axi_acp_awuser,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 m_axi_acp AWVALID" *)
    output reg          m_axi_acp_awvalid,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 m_axi_acp AWREADY" *)
    input  wire         m_axi_acp_awready,

    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 m_axi_acp WDATA" *)
    output reg  [127:0] m_axi_acp_wdata,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 m_axi_acp WSTRB" *)
    output wire [15:0]  m_axi_acp_wstrb,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 m_axi_acp WLAST" *)
    output reg          m_axi_acp_wlast,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 m_axi_acp WVALID" *)
    output reg          m_axi_acp_wvalid,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 m_axi_acp WREADY" *)
    input  wire         m_axi_acp_wready,

    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 m_axi_acp BID" *)
    input  wire [4:0]   m_axi_acp_bid,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 m_axi_acp BRESP" *)
    input  wire [1:0]   m_axi_acp_bresp,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 m_axi_acp BVALID" *)
    input  wire         m_axi_acp_bvalid,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 m_axi_acp BREADY" *)
    output wire         m_axi_acp_bready,

    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 m_axi_acp ARID" *)
    output wire [4:0]   m_axi_acp_arid,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 m_axi_acp ARADDR" *)
    output reg  [39:0]  m_axi_acp_araddr,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 m_axi_acp ARLEN" *)
    output reg  [7:0]   m_axi_acp_arlen,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 m_axi_acp ARSIZE" *)
    output wire [2:0]   m_axi_acp_arsize,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 m_axi_acp ARBURST" *)
    output wire [1:0]   m_axi_acp_arburst,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 m_axi_acp ARLOCK" *)
    output wire         m_axi_acp_arlock,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 m_axi_acp ARCACHE" *)
    output wire [3:0]   m_axi_acp_arcache,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 m_axi_acp ARPROT" *)
    output wire [2:0]   m_axi_acp_arprot,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 m_axi_acp ARQOS" *)
    output wire [3:0]   m_axi_acp_arqos,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 m_axi_acp ARUSER" *)
    output wire [1:0]   m_axi_acp_aruser,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 m_axi_acp ARVALID" *)
    output reg          m_axi_acp_arvalid,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 m_axi_acp ARREADY" *)
    input  wire         m_axi_acp_arready,

    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 m_axi_acp RID" *)
    input  wire [4:0]   m_axi_acp_rid,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 m_axi_acp RDATA" *)
    input  wire [127:0] m_axi_acp_rdata,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 m_axi_acp RRESP" *)
    input  wire [1:0]   m_axi_acp_rresp,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 m_axi_acp RLAST" *)
    input  wire         m_axi_acp_rlast,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 m_axi_acp RVALID" *)
    input  wire         m_axi_acp_rvalid,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 m_axi_acp RREADY" *)
    output wire         m_axi_acp_rready
);
    localparam [31:0] MAGIC_VAL = 32'h4B323641; /* "K26A" */
    localparam [31:0] VER_VAL   = 32'h00020000; /* v2: 4-outstanding pipelined */
    localparam [2:0]  MAX_OUTST = 3'd4;

    reg        active, is_read, mode_64b, done_flag, err_flag;
    reg [31:0] reg_addr_lo, reg_addr_hi, reg_count, reg_stride, reg_seed, reg_axattr;
    reg [3:0]  reg_hist_shift;
    reg [1:0]  last_resp, beats_target, w_beat;
    reg [39:0] next_aw_addr, next_ar_addr;
    reg [31:0] aw_rem, w_rem, b_rem, ar_rem, r_rem;
    reg [2:0]  aw_outst, w_outst, ar_outst;
    reg [1:0]  aw_slot, b_slot, ar_slot, r_slot;
    reg [31:0] done_cnt, err_cnt, read_check, seq_out;
    reg [31:0] total_cyc, last_lat_cyc, min_lat_cyc, max_lat_cyc;
    reg [31:0] tx_start_t [0:3];
    reg        lat_pipe_vld;
    reg [31:0] lat_pipe_val;
    reg        hist_clr, hist_vld;
    reg [31:0] hist_val;
    wire [31:0] hist_rd_data;
    reg  [5:0]  hist_rd_addr;

    /* Fixed ID=0 keeps in-order completion per ZynqMP ACP TRM UG1085 */
    assign m_axi_acp_awid    = 5'd0;
    assign m_axi_acp_awsize  = 3'b100; /* 16 B/beat */
    assign m_axi_acp_awburst = 2'b01;  /* INCR */
    assign m_axi_acp_awlock  = 1'b0;
    assign m_axi_acp_awcache = reg_axattr[3:0];
    assign m_axi_acp_awprot  = reg_axattr[6:4];
    assign m_axi_acp_awqos   = 4'h0;
    assign m_axi_acp_awuser  = reg_axattr[8:7];
    assign m_axi_acp_wstrb   = 16'hFFFF;
    assign m_axi_acp_bready  = active && !is_read;

    assign m_axi_acp_arid    = 5'd0;
    assign m_axi_acp_arsize  = 3'b100;
    assign m_axi_acp_arburst = 2'b01;
    assign m_axi_acp_arlock  = 1'b0;
    assign m_axi_acp_arcache = reg_axattr[3:0];
    assign m_axi_acp_arprot  = reg_axattr[6:4];
    assign m_axi_acp_arqos   = 4'h0;
    assign m_axi_acp_aruser  = reg_axattr[8:7];
    assign m_axi_acp_rready  = active && is_read;

    assign vio_acp_last_cyc_out = last_lat_cyc;
    assign acp_busy_out         = active;
    assign ila_acp_awvalid_out  = m_axi_acp_awvalid;
    assign ila_acp_hs_out       = {m_axi_acp_awready, m_axi_acp_wvalid, m_axi_acp_wready,
                                   m_axi_acp_wlast, m_axi_acp_bvalid, m_axi_acp_bready, m_axi_acp_bresp};

    assign s_axi_ctrl_awready = ~s_axi_ctrl_bvalid;
    assign s_axi_ctrl_wready  = ~s_axi_ctrl_bvalid;
    assign s_axi_ctrl_bresp   = 2'b00;
    assign s_axi_ctrl_arready = ~s_axi_ctrl_rvalid;
    assign s_axi_ctrl_rresp   = 2'b00;

    wire wr_fire = s_axi_ctrl_awvalid && s_axi_ctrl_wvalid && !s_axi_ctrl_bvalid;
    wire rd_fire = s_axi_ctrl_arvalid && !s_axi_ctrl_rvalid;

    k26c_hist_bram #(.DEFAULT_SHIFT(4'd0)) u_acp_hist (
        .clk(clk), .rst_n(rst_n),
        .clear(hist_clr),
        .bin_shift(reg_hist_shift),
        .sample_valid(hist_vld),
        .sample_cycles(hist_val),
        .deadline_cycles(32'd0),
        .rd_addr(hist_rd_addr),
        .rd_data(hist_rd_data),
        .total_count(), .min_val(), .max_val(), .miss_count()
    );

    function [127:0] make_beat;
        input [31:0] s;
        input [1:0]  b;
        begin
            if (b == 2'd0)
                make_beat = {s ^ 32'hA5A50003, s ^ 32'hA5A50002, s + 32'd100, s};
            else
                make_beat = {s ^ {28'hA5A5000, 2'b00, b}, s + {28'd0, b, 2'b01},
                             s ^ 32'h55AA0000, s + {30'd0, b}};
        end
    endfunction

    wire aw_handshake = m_axi_acp_awvalid && m_axi_acp_awready;
    wire w_handshake  = m_axi_acp_wvalid  && m_axi_acp_wready;
    wire b_handshake  = m_axi_acp_bvalid  && m_axi_acp_bready;
    wire ar_handshake = m_axi_acp_arvalid && m_axi_acp_arready;
    wire r_handshake  = m_axi_acp_rvalid  && m_axi_acp_rready;
    wire w_burst_done = w_handshake && (w_beat == beats_target);
    wire r_burst_done = r_handshake && m_axi_acp_rlast;

    reg        push_new_aw, push_new_ar, push_new_w;
    reg [31:0] init_cnt;
    reg [39:0] start_aligned;
    integer k;

    always @(posedge clk) begin
        if (!rst_n) begin
            active            <= 1'b0;
            is_read           <= 1'b0;
            mode_64b          <= 1'b1;
            done_flag         <= 1'b0;
            err_flag          <= 1'b0;
            reg_addr_lo       <= 32'd0;
            reg_addr_hi       <= 32'd0;
            reg_count         <= 32'd1;
            reg_stride        <= 32'd64;
            reg_seed          <= 32'd1;
            reg_axattr        <= 32'h000000AF;
            reg_hist_shift    <= 4'd0;
            last_resp         <= 2'b00;
            beats_target      <= 2'd3;
            w_beat            <= 2'd0;
            next_aw_addr      <= 40'd0;
            next_ar_addr      <= 40'd0;
            aw_rem            <= 32'd0;
            w_rem             <= 32'd0;
            b_rem             <= 32'd0;
            ar_rem            <= 32'd0;
            r_rem             <= 32'd0;
            aw_outst          <= 3'd0;
            w_outst           <= 3'd0;
            ar_outst          <= 3'd0;
            aw_slot           <= 2'd0;
            b_slot            <= 2'd0;
            ar_slot           <= 2'd0;
            r_slot            <= 2'd0;
            done_cnt          <= 32'd0;
            err_cnt           <= 32'd0;
            read_check        <= 32'd0;
            seq_out           <= 32'd0;
            total_cyc         <= 32'd0;
            last_lat_cyc      <= 32'd0;
            min_lat_cyc       <= 32'hFFFFFFFF;
            max_lat_cyc       <= 32'd0;
            lat_pipe_vld      <= 1'b0;
            lat_pipe_val      <= 32'd0;
            hist_clr          <= 1'b0;
            hist_vld          <= 1'b0;
            hist_val          <= 32'd0;
            hist_rd_addr      <= 6'd0;
            m_axi_acp_awaddr  <= 40'd0;
            m_axi_acp_awlen   <= 8'd0;
            m_axi_acp_awvalid <= 1'b0;
            m_axi_acp_wdata   <= 128'd0;
            m_axi_acp_wlast   <= 1'b0;
            m_axi_acp_wvalid  <= 1'b0;
            m_axi_acp_araddr  <= 40'd0;
            m_axi_acp_arlen   <= 8'd0;
            m_axi_acp_arvalid <= 1'b0;
            s_axi_ctrl_bvalid <= 1'b0;
            s_axi_ctrl_rvalid <= 1'b0;
            s_axi_ctrl_rdata  <= 32'd0;
            for (k = 0; k < 4; k = k + 1) tx_start_t[k] <= 32'd0;
        end else begin
            hist_clr     <= 1'b0;
            hist_vld     <= 1'b0;
            lat_pipe_vld <= 1'b0;

            /* Pipelined min/max/histogram update (runs even after final beat completes) */
            if (lat_pipe_vld) begin
                if (lat_pipe_val < min_lat_cyc) min_lat_cyc <= lat_pipe_val;
                if (lat_pipe_val > max_lat_cyc) max_lat_cyc <= lat_pipe_val;
                hist_vld <= 1'b1;
                hist_val <= lat_pipe_val;
            end

            if (active) begin
                total_cyc <= total_cyc + 32'd1;

                if (!is_read) begin
                    /* ---- AW channel: issue up to 4 outstanding back-to-back ---- */
                    push_new_aw = (aw_handshake || !m_axi_acp_awvalid) &&
                                  (aw_rem != 32'd0) && (aw_outst < MAX_OUTST);
                    if (aw_handshake) begin
                        tx_start_t[aw_slot] <= total_cyc;
                        aw_slot             <= aw_slot + 2'd1;
                    end
                    if (push_new_aw) begin
                        m_axi_acp_awaddr  <= next_aw_addr;
                        next_aw_addr      <= next_aw_addr + {8'd0, reg_stride};
                        m_axi_acp_awlen   <= mode_64b ? 8'd3 : 8'd0;
                        m_axi_acp_awvalid <= 1'b1;
                        aw_rem            <= aw_rem - 32'd1;
                    end else if (aw_handshake) begin
                        m_axi_acp_awvalid <= 1'b0;
                    end
                    case ({push_new_aw, b_handshake})
                        2'b10: aw_outst <= aw_outst + 3'd1;
                        2'b01: aw_outst <= aw_outst - 3'd1;
                        default: ;
                    endcase

                    /* ---- W channel: continuous 128b/cyc streaming, zero inter-burst bubble ---- */
                    push_new_w = (!m_axi_acp_wvalid || w_burst_done) &&
                                 (w_rem != 32'd0) && (w_outst < MAX_OUTST);
                    if (w_handshake) begin
                        if (w_beat == beats_target) begin
                            w_beat  <= 2'd0;
                            seq_out <= seq_out + 32'd1;
                            if (push_new_w) begin
                                m_axi_acp_wvalid <= 1'b1;
                                m_axi_acp_wdata  <= make_beat(seq_out + 32'd1, 2'd0);
                                m_axi_acp_wlast  <= (beats_target == 2'd0);
                                w_rem            <= w_rem - 32'd1;
                            end else begin
                                m_axi_acp_wvalid <= 1'b0;
                                m_axi_acp_wlast  <= 1'b0;
                            end
                        end else begin
                            w_beat           <= w_beat + 2'd1;
                            m_axi_acp_wdata  <= make_beat(seq_out, w_beat + 2'd1);
                            m_axi_acp_wlast  <= ((w_beat + 2'd1) == beats_target);
                        end
                    end else if (push_new_w) begin
                        m_axi_acp_wvalid <= 1'b1;
                        m_axi_acp_wdata  <= make_beat(seq_out, 2'd0);
                        m_axi_acp_wlast  <= (beats_target == 2'd0);
                        w_beat           <= 2'd0;
                        w_rem            <= w_rem - 32'd1;
                    end
                    case ({push_new_w, b_handshake})
                        2'b10: w_outst <= w_outst + 3'd1;
                        2'b01: w_outst <= w_outst - 3'd1;
                        default: ;
                    endcase

                    /* ---- B channel: collect responses & record exact slot latency ---- */
                    if (b_handshake) begin
                        last_lat_cyc <= total_cyc - tx_start_t[b_slot];
                        lat_pipe_vld <= 1'b1;
                        lat_pipe_val <= total_cyc - tx_start_t[b_slot];
                        b_slot       <= b_slot + 2'd1;
                        last_resp    <= m_axi_acp_bresp;
                        if (m_axi_acp_bresp != 2'b00) begin
                            err_flag <= 1'b1;
                            err_cnt  <= err_cnt + 32'd1;
                        end
                        b_rem    <= b_rem - 32'd1;
                        done_cnt <= done_cnt + 32'd1;
                        if (b_rem == 32'd1) begin
                            active    <= 1'b0;
                            done_flag <= 1'b1;
                        end
                    end
                end else begin
                    /* ---- AR channel: issue up to 4 outstanding back-to-back ---- */
                    push_new_ar = (ar_handshake || !m_axi_acp_arvalid) &&
                                  (ar_rem != 32'd0) && (ar_outst < MAX_OUTST);
                    if (ar_handshake) begin
                        tx_start_t[ar_slot] <= total_cyc;
                        ar_slot             <= ar_slot + 2'd1;
                    end
                    if (push_new_ar) begin
                        m_axi_acp_araddr  <= next_ar_addr;
                        next_ar_addr      <= next_ar_addr + {8'd0, reg_stride};
                        m_axi_acp_arlen   <= mode_64b ? 8'd3 : 8'd0;
                        m_axi_acp_arvalid <= 1'b1;
                        ar_rem            <= ar_rem - 32'd1;
                    end else if (ar_handshake) begin
                        m_axi_acp_arvalid <= 1'b0;
                    end
                    case ({push_new_ar, r_burst_done})
                        2'b10: ar_outst <= ar_outst + 3'd1;
                        2'b01: ar_outst <= ar_outst - 3'd1;
                        default: ;
                    endcase

                    /* ---- R channel: stream 128b/cyc continuously ---- */
                    if (r_handshake) begin
                        read_check <= read_check ^ m_axi_acp_rdata[31:0] ^ m_axi_acp_rdata[63:32]
                                                 ^ m_axi_acp_rdata[95:64] ^ m_axi_acp_rdata[127:96];
                        if (m_axi_acp_rresp != 2'b00) begin
                            err_flag  <= 1'b1;
                            err_cnt   <= err_cnt + 32'd1;
                            last_resp <= m_axi_acp_rresp;
                        end
                        if (m_axi_acp_rlast) begin
                            last_lat_cyc <= total_cyc - tx_start_t[r_slot];
                            lat_pipe_vld <= 1'b1;
                            lat_pipe_val <= total_cyc - tx_start_t[r_slot];
                            r_slot       <= r_slot + 2'd1;
                            r_rem        <= r_rem - 32'd1;
                            done_cnt     <= done_cnt + 32'd1;
                            if (r_rem == 32'd1) begin
                                active    <= 1'b0;
                                done_flag <= 1'b1;
                            end
                        end
                    end
                end
            end

            /* ---------- AXI4-Lite Control Write ---------- */
            if (s_axi_ctrl_bvalid && s_axi_ctrl_bready)
                s_axi_ctrl_bvalid <= 1'b0;

            if (wr_fire) begin
                s_axi_ctrl_bvalid <= 1'b1;
                case (s_axi_ctrl_awaddr[9:0])
                    10'h008: begin
                        if (s_axi_ctrl_wdata[5]) begin /* soft reset */
                            active            <= 1'b0;
                            m_axi_acp_awvalid <= 1'b0;
                            m_axi_acp_wvalid  <= 1'b0;
                            m_axi_acp_wlast   <= 1'b0;
                            m_axi_acp_arvalid <= 1'b0;
                        end
                        if (s_axi_ctrl_wdata[4]) begin /* clear stats */
                            hist_clr    <= 1'b1;
                            min_lat_cyc <= 32'hFFFFFFFF;
                            max_lat_cyc <= 32'd0;
                            done_cnt    <= 32'd0;
                            err_cnt     <= 32'd0;
                            read_check  <= 32'd0;
                            err_flag    <= 1'b0;
                            done_flag   <= 1'b0;
                        end
                        if (s_axi_ctrl_wdata[0] && !active) begin
                            start_aligned = s_axi_ctrl_wdata[1]
                                ? {reg_addr_hi[7:0], reg_addr_lo[31:6], 6'b000000}
                                : {reg_addr_hi[7:0], reg_addr_lo[31:4], 4'b0000};
                            init_cnt     = (reg_count == 32'd0) ? 32'd1 : reg_count;
                            active       <= 1'b1;
                            mode_64b     <= s_axi_ctrl_wdata[1];
                            is_read      <= s_axi_ctrl_wdata[2];
                            beats_target <= s_axi_ctrl_wdata[1] ? 2'd3 : 2'd0;
                            done_flag    <= 1'b0;
                            err_flag     <= 1'b0;
                            total_cyc    <= 32'd0;
                            lat_pipe_vld <= 1'b0;
                            aw_slot      <= 2'd0;
                            b_slot       <= 2'd0;
                            ar_slot      <= 2'd0;
                            r_slot       <= 2'd0;
                            w_beat       <= 2'd0;
                            seq_out      <= reg_seed;
                            if (s_axi_ctrl_wdata[2]) begin
                                m_axi_acp_araddr  <= start_aligned;
                                next_ar_addr      <= start_aligned + {8'd0, reg_stride};
                                m_axi_acp_arlen   <= s_axi_ctrl_wdata[1] ? 8'd3 : 8'd0;
                                m_axi_acp_arvalid <= 1'b1;
                                ar_rem            <= init_cnt - 32'd1;
                                r_rem             <= init_cnt;
                                ar_outst          <= 3'd1;
                                aw_rem            <= 32'd0;
                                w_rem             <= 32'd0;
                                b_rem             <= 32'd0;
                                aw_outst          <= 3'd0;
                                w_outst           <= 3'd0;
                                m_axi_acp_awvalid <= 1'b0;
                                m_axi_acp_wvalid  <= 1'b0;
                            end else begin
                                m_axi_acp_awaddr  <= start_aligned;
                                next_aw_addr      <= start_aligned + {8'd0, reg_stride};
                                m_axi_acp_awlen   <= s_axi_ctrl_wdata[1] ? 8'd3 : 8'd0;
                                m_axi_acp_awvalid <= 1'b1;
                                m_axi_acp_wvalid  <= 1'b1;
                                m_axi_acp_wdata   <= make_beat(reg_seed, 2'd0);
                                m_axi_acp_wlast   <= !s_axi_ctrl_wdata[1];
                                aw_rem            <= init_cnt - 32'd1;
                                w_rem             <= init_cnt - 32'd1;
                                b_rem             <= init_cnt;
                                aw_outst          <= 3'd1;
                                w_outst           <= 3'd1;
                                ar_rem            <= 32'd0;
                                r_rem             <= 32'd0;
                                ar_outst          <= 3'd0;
                                m_axi_acp_arvalid <= 1'b0;
                            end
                        end
                    end
                    10'h010: reg_addr_lo    <= s_axi_ctrl_wdata;
                    10'h014: reg_addr_hi    <= s_axi_ctrl_wdata;
                    10'h018: reg_count      <= s_axi_ctrl_wdata;
                    10'h01C: reg_stride     <= s_axi_ctrl_wdata;
                    10'h020: reg_seed       <= s_axi_ctrl_wdata;
                    10'h024: reg_axattr     <= s_axi_ctrl_wdata;
                    10'h044: reg_hist_shift <= s_axi_ctrl_wdata[3:0];
                    default: ;
                endcase
            end

            /* ---------- AXI4-Lite Control Read ---------- */
            if (s_axi_ctrl_rvalid && s_axi_ctrl_rready)
                s_axi_ctrl_rvalid <= 1'b0;

            if (rd_fire) begin
                s_axi_ctrl_rvalid <= 1'b1;
                hist_rd_addr <= s_axi_ctrl_araddr[7:2];
                case (s_axi_ctrl_araddr[9:0])
                    10'h000: s_axi_ctrl_rdata <= MAGIC_VAL;
                    10'h004: s_axi_ctrl_rdata <= VER_VAL;
                    10'h00C: s_axi_ctrl_rdata <= {26'd0, last_resp, 1'b0, err_flag, done_flag, active};
                    10'h010: s_axi_ctrl_rdata <= reg_addr_lo;
                    10'h014: s_axi_ctrl_rdata <= reg_addr_hi;
                    10'h018: s_axi_ctrl_rdata <= reg_count;
                    10'h01C: s_axi_ctrl_rdata <= reg_stride;
                    10'h020: s_axi_ctrl_rdata <= reg_seed;
                    10'h024: s_axi_ctrl_rdata <= reg_axattr;
                    10'h028: s_axi_ctrl_rdata <= total_cyc;
                    10'h02C: s_axi_ctrl_rdata <= last_lat_cyc;
                    10'h030: s_axi_ctrl_rdata <= min_lat_cyc;
                    10'h034: s_axi_ctrl_rdata <= max_lat_cyc;
                    10'h038: s_axi_ctrl_rdata <= done_cnt;
                    10'h03C: s_axi_ctrl_rdata <= err_cnt;
                    10'h040: s_axi_ctrl_rdata <= read_check;
                    10'h044: s_axi_ctrl_rdata <= {28'd0, reg_hist_shift};
                    10'h04C: s_axi_ctrl_rdata <= seq_out;
                    default: begin
                        if (s_axi_ctrl_araddr[9:8] == 2'b01)
                            s_axi_ctrl_rdata <= hist_rd_data;
                        else
                            s_axi_ctrl_rdata <= 32'd0;
                    end
                endcase
            end
        end
    end
endmodule
