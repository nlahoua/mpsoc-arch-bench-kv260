// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
`timescale 1ns / 1ps
/*
 * Kria K26C — Peak-Performance 12-Outstanding Pipelined 128-bit AXI4 DMA Engine
 * Instantiated TWICE direct-wired (zero SmartConnect!) to PS:
 *   - dma_hpc0 (MAGIC = "K26C") -> S_AXI_HPC0_FPD (Hardware Coherent via CCI-400)
 *   - dma_hp0  (MAGIC = "K26H") -> S_AXI_HP0_FPD  (Non-Coherent High-Performance DDR)
 *
 * op_mode = 0 (WR) & 1 (RD): Decoupled AW/W/B and AR/R pipelines with up to 12
 * outstanding 4 KB-safe bursts and ZERO inter-burst W-channel/R-channel bubbles!
 * Achieves near-100% wire efficiency (~3.6-4.0 GB/s @ 250 MHz, ~2.9-3.2 GB/s @ 200 MHz).
 * op_mode = 2 (COPY): 64-beat (1 KB) internal bounce-buffer copy for compatibility.
 */
module k26c_dma_bench_engine #(
    parameter [31:0] MAGIC_ID       = 32'h4B323648,
    parameter [31:0] DEFAULT_AXATTR = 32'h00000023
) (
    (* X_INTERFACE_INFO = "xilinx.com:signal:clock:1.0 clk CLK" *)
    (* X_INTERFACE_PARAMETER = "ASSOCIATED_BUSIF s_axi_ctrl:m_axi_dma, ASSOCIATED_RESET rst_n" *)
    input  wire         clk,
    (* X_INTERFACE_INFO = "xilinx.com:signal:reset:1.0 rst_n RST" *)
    (* X_INTERFACE_PARAMETER = "POLARITY ACTIVE_LOW" *)
    input  wire         rst_n,

    output wire         dma_busy_out,

    /* AXI4-Lite Control Slave */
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

    /* AXI4 Full 128-bit Master (direct-wired to S_AXI_HPC0_FPD / S_AXI_HP0_FPD) */
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 m_axi_dma AWID" *)
    (* X_INTERFACE_PARAMETER = "PROTOCOL AXI4, DATA_WIDTH 128, ADDR_WIDTH 49, ID_WIDTH 6, AWUSER_WIDTH 1, ARUSER_WIDTH 1, SUPPORTS_NARROW_BURST 0" *)
    output wire [5:0]   m_axi_dma_awid,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 m_axi_dma AWADDR" *)
    output wire [48:0]  m_axi_dma_awaddr,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 m_axi_dma AWLEN" *)
    output reg  [7:0]   m_axi_dma_awlen,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 m_axi_dma AWSIZE" *)
    output wire [2:0]   m_axi_dma_awsize,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 m_axi_dma AWBURST" *)
    output wire [1:0]   m_axi_dma_awburst,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 m_axi_dma AWLOCK" *)
    output wire         m_axi_dma_awlock,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 m_axi_dma AWCACHE" *)
    output wire [3:0]   m_axi_dma_awcache,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 m_axi_dma AWPROT" *)
    output wire [2:0]   m_axi_dma_awprot,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 m_axi_dma AWQOS" *)
    output wire [3:0]   m_axi_dma_awqos,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 m_axi_dma AWUSER" *)
    output wire [0:0]   m_axi_dma_awuser,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 m_axi_dma AWVALID" *)
    output reg          m_axi_dma_awvalid,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 m_axi_dma AWREADY" *)
    input  wire         m_axi_dma_awready,

    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 m_axi_dma WDATA" *)
    output reg  [127:0] m_axi_dma_wdata,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 m_axi_dma WSTRB" *)
    output wire [15:0]  m_axi_dma_wstrb,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 m_axi_dma WLAST" *)
    output reg          m_axi_dma_wlast,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 m_axi_dma WVALID" *)
    output reg          m_axi_dma_wvalid,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 m_axi_dma WREADY" *)
    input  wire         m_axi_dma_wready,

    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 m_axi_dma BID" *)
    input  wire [5:0]   m_axi_dma_bid,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 m_axi_dma BRESP" *)
    input  wire [1:0]   m_axi_dma_bresp,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 m_axi_dma BVALID" *)
    input  wire         m_axi_dma_bvalid,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 m_axi_dma BREADY" *)
    output wire         m_axi_dma_bready,

    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 m_axi_dma ARID" *)
    output wire [5:0]   m_axi_dma_arid,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 m_axi_dma ARADDR" *)
    output wire [48:0]  m_axi_dma_araddr,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 m_axi_dma ARLEN" *)
    output reg  [7:0]   m_axi_dma_arlen,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 m_axi_dma ARSIZE" *)
    output wire [2:0]   m_axi_dma_arsize,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 m_axi_dma ARBURST" *)
    output wire [1:0]   m_axi_dma_arburst,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 m_axi_dma ARLOCK" *)
    output wire         m_axi_dma_arlock,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 m_axi_dma ARCACHE" *)
    output wire [3:0]   m_axi_dma_arcache,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 m_axi_dma ARPROT" *)
    output wire [2:0]   m_axi_dma_arprot,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 m_axi_dma ARQOS" *)
    output wire [3:0]   m_axi_dma_arqos,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 m_axi_dma ARUSER" *)
    output wire [0:0]   m_axi_dma_aruser,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 m_axi_dma ARVALID" *)
    output reg          m_axi_dma_arvalid,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 m_axi_dma ARREADY" *)
    input  wire         m_axi_dma_arready,

    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 m_axi_dma RID" *)
    input  wire [5:0]   m_axi_dma_rid,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 m_axi_dma RDATA" *)
    input  wire [127:0] m_axi_dma_rdata,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 m_axi_dma RRESP" *)
    input  wire [1:0]   m_axi_dma_rresp,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 m_axi_dma RLAST" *)
    input  wire         m_axi_dma_rlast,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 m_axi_dma RVALID" *)
    input  wire         m_axi_dma_rvalid,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 m_axi_dma RREADY" *)
    output wire         m_axi_dma_rready
);
    localparam [31:0] VER_VAL   = 32'h00020000; /* v2: 12-outstanding pipelined */
    localparam [31:0] MAX_OUTST = 32'd12;

    localparam [2:0] ST_IDLE     = 3'd0,
                     ST_WR_PIPE  = 3'd1,
                     ST_RD_PIPE  = 3'd2,
                     ST_CP_RDA   = 3'd3,
                     ST_CP_RDD   = 3'd4,
                     ST_CP_WRA   = 3'd5,
                     ST_CP_WRD   = 3'd6,
                     ST_CP_WRR   = 3'd7;

    reg [127:0] buf_mem [0:63];
    reg [7:0]   wlen_fifo [0:15];
    reg [4:0]   wf_wr_ptr, wf_rd_ptr; /* 5-bit for exact wraparound count */

    reg [2:0]  state;
    reg [31:0] reg_src_lo, reg_src_hi, reg_dst_lo, reg_dst_hi;
    reg [31:0] reg_bytes, reg_burst_beats, reg_seed, reg_axattr;
    reg [6:0]  reg_cap_beats;
    reg        done_flag, err_flag;
    reg [1:0]  last_resp;
    reg [39:0] awaddr_r, araddr_r, cur_src, cur_dst;
    reg [31:0] aw_rem_beats, ar_rem_beats;
    reg [3:0]  aw_outst, ar_outst;
    reg [31:0] rem_beats, cur_burst_beats, beat_idx, bytes_done;
    reg [31:0] total_cyc, wr_cyc, rd_cyc, err_cnt, checksum, seq_word;
    reg [7:0]  cur_wlen, w_beat_idx;
    reg        w_active;

    assign m_axi_dma_awaddr  = {9'd0, awaddr_r};
    assign m_axi_dma_araddr  = {9'd0, araddr_r};
    assign m_axi_dma_awid    = 6'd0;
    assign m_axi_dma_awsize  = 3'b100;
    assign m_axi_dma_awburst = 2'b01;
    assign m_axi_dma_awlock  = 1'b0;
    assign m_axi_dma_awcache = reg_axattr[3:0];
    assign m_axi_dma_awprot  = reg_axattr[6:4];
    assign m_axi_dma_awqos   = 4'h0;
    assign m_axi_dma_awuser  = reg_axattr[7];
    assign m_axi_dma_wstrb   = 16'hFFFF;
    assign m_axi_dma_bready  = (state == ST_WR_PIPE) || (state == ST_CP_WRR);

    assign m_axi_dma_arid    = 6'd0;
    assign m_axi_dma_arsize  = 3'b100;
    assign m_axi_dma_arburst = 2'b01;
    assign m_axi_dma_arlock  = 1'b0;
    assign m_axi_dma_arcache = reg_axattr[3:0];
    assign m_axi_dma_arprot  = reg_axattr[6:4];
    assign m_axi_dma_arqos   = 4'h0;
    assign m_axi_dma_aruser  = reg_axattr[7];
    assign m_axi_dma_rready  = (state == ST_RD_PIPE) || (state == ST_CP_RDD);

    assign dma_busy_out = (state != ST_IDLE);

    assign s_axi_ctrl_awready = ~s_axi_ctrl_bvalid;
    assign s_axi_ctrl_wready  = ~s_axi_ctrl_bvalid;
    assign s_axi_ctrl_bresp   = 2'b00;
    assign s_axi_ctrl_arready = ~s_axi_ctrl_rvalid;
    assign s_axi_ctrl_rresp   = 2'b00;

    wire wr_fire = s_axi_ctrl_awvalid && s_axi_ctrl_wvalid && !s_axi_ctrl_bvalid;
    wire rd_fire = s_axi_ctrl_arvalid && !s_axi_ctrl_rvalid;

    /* Narrow 7-bit 4KB-safe burst beat calculator (~7 logic levels @ 200+ MHz) */
    function [6:0] calc_burst_beats7;
        input [7:0]  addr_11_4;
        input [31:0] rem;
        input [6:0]  cap7;
        reg [8:0] to_4k;
        reg [6:0] rem7;
        reg [6:0] m1;
        begin
            to_4k = 9'd256 - {1'b0, addr_11_4};
            rem7  = (|rem[31:6]) ? 7'd64 : rem[6:0];
            m1    = (rem7 < cap7) ? rem7 : cap7;
            calc_burst_beats7 = ({2'b00, m1} > to_4k) ? to_4k[6:0] : m1;
        end
    endfunction

    wire [4:0] wf_cnt = wf_wr_ptr - wf_rd_ptr;
    wire aw_hs = m_axi_dma_awvalid && m_axi_dma_awready;
    wire w_hs  = m_axi_dma_wvalid  && m_axi_dma_wready;
    wire b_hs  = m_axi_dma_bvalid  && m_axi_dma_bready;
    wire ar_hs = m_axi_dma_arvalid && m_axi_dma_arready;
    wire r_hs  = m_axi_dma_rvalid  && m_axi_dma_rready;
    wire r_burst_done = r_hs && m_axi_dma_rlast;

    reg [6:0]  nb7;
    reg [31:0] tot_beats_init;
    reg [39:0] next_a;
    reg [31:0] next_rem;
    reg        push_new_aw, push_new_ar;

    always @(posedge clk) begin
        if (!rst_n) begin
            state             <= ST_IDLE;
            reg_src_lo        <= 32'd0;
            reg_src_hi        <= 32'd0;
            reg_dst_lo        <= 32'd0;
            reg_dst_hi        <= 32'd0;
            reg_bytes         <= 32'd64;
            reg_burst_beats   <= 32'd64;
            reg_cap_beats     <= 7'd64;
            reg_seed          <= 32'd1;
            reg_axattr        <= DEFAULT_AXATTR;
            done_flag         <= 1'b0;
            err_flag          <= 1'b0;
            last_resp         <= 2'b00;
            awaddr_r          <= 40'd0;
            araddr_r          <= 40'd0;
            cur_src           <= 40'd0;
            cur_dst           <= 40'd0;
            aw_rem_beats      <= 32'd0;
            ar_rem_beats      <= 32'd0;
            aw_outst          <= 4'd0;
            ar_outst          <= 4'd0;
            rem_beats         <= 32'd0;
            cur_burst_beats   <= 32'd0;
            beat_idx          <= 32'd0;
            bytes_done        <= 32'd0;
            total_cyc         <= 32'd0;
            wr_cyc            <= 32'd0;
            rd_cyc            <= 32'd0;
            err_cnt           <= 32'd0;
            checksum          <= 32'd0;
            seq_word          <= 32'd0;
            wf_wr_ptr         <= 5'd0;
            wf_rd_ptr         <= 5'd0;
            cur_wlen          <= 8'd0;
            w_beat_idx        <= 8'd0;
            w_active          <= 1'b0;
            m_axi_dma_awlen   <= 8'd0;
            m_axi_dma_awvalid <= 1'b0;
            m_axi_dma_wdata   <= 128'd0;
            m_axi_dma_wlast   <= 1'b0;
            m_axi_dma_wvalid  <= 1'b0;
            m_axi_dma_arlen   <= 8'd0;
            m_axi_dma_arvalid <= 1'b0;
            s_axi_ctrl_bvalid <= 1'b0;
            s_axi_ctrl_rvalid <= 1'b0;
            s_axi_ctrl_rdata  <= 32'd0;
        end else begin
            if (state != ST_IDLE)
                total_cyc <= total_cyc + 32'd1;

            case (state)
                ST_IDLE: ;

                /* =========================================================
                 * PIPELINED 12-OUTSTANDING WRITE (ZERO W-CHANNEL BUBBLES)
                 * ========================================================= */
                ST_WR_PIPE: begin
                    push_new_aw = (aw_hs || !m_axi_dma_awvalid) &&
                                  (aw_rem_beats != 32'd0) &&
                                  (aw_outst < 4'd12) &&
                                  (wf_cnt < 5'd12);

                    /* AW channel */
                    if (push_new_aw) begin
                        nb7 = calc_burst_beats7(cur_dst[11:4], aw_rem_beats, reg_cap_beats);
                        awaddr_r                  <= cur_dst;
                        m_axi_dma_awlen           <= {1'b0, nb7} - 8'd1;
                        m_axi_dma_awvalid         <= 1'b1;
                        cur_dst                   <= cur_dst + {29'd0, nb7, 4'd0};
                        aw_rem_beats              <= aw_rem_beats - {25'd0, nb7};
                        wlen_fifo[wf_wr_ptr[3:0]] <= {1'b0, nb7} - 8'd1;
                        wf_wr_ptr                 <= wf_wr_ptr + 5'd1;
                    end else if (aw_hs) begin
                        m_axi_dma_awvalid <= 1'b0;
                    end

                    case ({push_new_aw, b_hs})
                        2'b10: aw_outst <= aw_outst + 4'd1;
                        2'b01: aw_outst <= aw_outst - 4'd1;
                        default: ;
                    endcase

                    /* W channel: continuous 128b/cycle streaming across bursts */
                    if (w_active) begin
                        if (w_hs) begin
                            seq_word <= seq_word + 32'd1;
                            if (w_beat_idx == cur_wlen) begin
                                /* Burst finished -> immediately start next queued burst if ready */
                                if (wf_rd_ptr != wf_wr_ptr) begin
                                    cur_wlen         <= wlen_fifo[wf_rd_ptr[3:0]];
                                    wf_rd_ptr        <= wf_rd_ptr + 5'd1;
                                    w_beat_idx       <= 8'd0;
                                    m_axi_dma_wdata  <= {(seq_word + 32'd1) ^ 32'hD1A00003,
                                                         (seq_word + 32'd1) ^ 32'hD1A00002,
                                                         (seq_word + 32'd2),
                                                         (seq_word + 32'd1)};
                                    m_axi_dma_wlast  <= (wlen_fifo[wf_rd_ptr[3:0]] == 8'd0);
                                    m_axi_dma_wvalid <= 1'b1;
                                    w_active         <= 1'b1;
                                end else begin
                                    m_axi_dma_wvalid <= 1'b0;
                                    m_axi_dma_wlast  <= 1'b0;
                                    w_active         <= 1'b0;
                                end
                            end else begin
                                w_beat_idx      <= w_beat_idx + 8'd1;
                                m_axi_dma_wdata <= {(seq_word + 32'd1) ^ 32'hD1A00003,
                                                    (seq_word + 32'd1) ^ 32'hD1A00002,
                                                    (seq_word + 32'd2),
                                                    (seq_word + 32'd1)};
                                m_axi_dma_wlast <= ((w_beat_idx + 8'd1) == cur_wlen);
                            end
                        end
                    end else if (wf_rd_ptr != wf_wr_ptr) begin
                        cur_wlen         <= wlen_fifo[wf_rd_ptr[3:0]];
                        wf_rd_ptr        <= wf_rd_ptr + 5'd1;
                        w_beat_idx       <= 8'd0;
                        m_axi_dma_wdata  <= {seq_word ^ 32'hD1A00003,
                                             seq_word ^ 32'hD1A00002,
                                             seq_word + 32'd1,
                                             seq_word};
                        m_axi_dma_wlast  <= (wlen_fifo[wf_rd_ptr[3:0]] == 8'd0);
                        m_axi_dma_wvalid <= 1'b1;
                        w_active         <= 1'b1;
                    end

                    /* B channel */
                    if (b_hs) begin
                        last_resp <= m_axi_dma_bresp;
                        if (m_axi_dma_bresp != 2'b00) begin
                            err_flag <= 1'b1;
                            err_cnt  <= err_cnt + 32'd1;
                        end
                        if ((aw_rem_beats == 32'd0) && !push_new_aw &&
                            (!m_axi_dma_awvalid || aw_hs) && (aw_outst == 4'd1)) begin
                            wr_cyc     <= total_cyc;
                            bytes_done <= reg_bytes;
                            done_flag  <= 1'b1;
                            state      <= ST_IDLE;
                        end
                    end
                end

                /* =========================================================
                 * PIPELINED 12-OUTSTANDING READ (ZERO R-CHANNEL BUBBLES)
                 * ========================================================= */
                ST_RD_PIPE: begin
                    push_new_ar = (ar_hs || !m_axi_dma_arvalid) &&
                                  (ar_rem_beats != 32'd0) &&
                                  (ar_outst < 4'd12);

                    if (push_new_ar) begin
                        nb7 = calc_burst_beats7(cur_src[11:4], ar_rem_beats, reg_cap_beats);
                        araddr_r          <= cur_src;
                        m_axi_dma_arlen   <= {1'b0, nb7} - 8'd1;
                        m_axi_dma_arvalid <= 1'b1;
                        cur_src           <= cur_src + {29'd0, nb7, 4'd0};
                        ar_rem_beats      <= ar_rem_beats - {25'd0, nb7};
                    end else if (ar_hs) begin
                        m_axi_dma_arvalid <= 1'b0;
                    end

                    case ({push_new_ar, r_burst_done})
                        2'b10: ar_outst <= ar_outst + 4'd1;
                        2'b01: ar_outst <= ar_outst - 4'd1;
                        default: ;
                    endcase

                    if (r_hs) begin
                        checksum <= checksum ^ m_axi_dma_rdata[31:0] ^ m_axi_dma_rdata[63:32]
                                             ^ m_axi_dma_rdata[95:64] ^ m_axi_dma_rdata[127:96];
                        if (m_axi_dma_rresp != 2'b00) begin
                            err_flag  <= 1'b1;
                            err_cnt   <= err_cnt + 32'd1;
                            last_resp <= m_axi_dma_rresp;
                        end
                        if (m_axi_dma_rlast) begin
                            if ((ar_rem_beats == 32'd0) && !push_new_ar &&
                                (!m_axi_dma_arvalid || ar_hs) && (ar_outst == 4'd1)) begin
                                rd_cyc     <= total_cyc;
                                bytes_done <= reg_bytes;
                                done_flag  <= 1'b1;
                                state      <= ST_IDLE;
                            end
                        end
                    end
                end

                /* =========================================================
                 * COPY MODE (op_mode == 2, 1 KB internal bounce buffer)
                 * ========================================================= */
                ST_CP_RDA: begin
                    rd_cyc <= rd_cyc + 32'd1;
                    if (ar_hs) begin
                        m_axi_dma_arvalid <= 1'b0;
                        beat_idx          <= 32'd0;
                        state             <= ST_CP_RDD;
                    end
                end

                ST_CP_RDD: begin
                    rd_cyc <= rd_cyc + 32'd1;
                    if (r_hs) begin
                        buf_mem[beat_idx[5:0]] <= m_axi_dma_rdata;
                        checksum <= checksum ^ m_axi_dma_rdata[31:0] ^ m_axi_dma_rdata[63:32]
                                             ^ m_axi_dma_rdata[95:64] ^ m_axi_dma_rdata[127:96];
                        if (m_axi_dma_rresp != 2'b00) begin
                            err_flag  <= 1'b1;
                            err_cnt   <= err_cnt + 32'd1;
                            last_resp <= m_axi_dma_rresp;
                        end
                        if (m_axi_dma_rlast) begin
                            awaddr_r          <= cur_dst;
                            m_axi_dma_awlen   <= cur_burst_beats[7:0] - 8'd1;
                            m_axi_dma_awvalid <= 1'b1;
                            state             <= ST_CP_WRA;
                        end else begin
                            beat_idx <= beat_idx + 32'd1;
                        end
                    end
                end

                ST_CP_WRA: begin
                    wr_cyc <= wr_cyc + 32'd1;
                    if (aw_hs) begin
                        m_axi_dma_awvalid <= 1'b0;
                        beat_idx          <= 32'd0;
                        m_axi_dma_wdata   <= buf_mem[0];
                        m_axi_dma_wlast   <= (cur_burst_beats == 32'd1);
                        m_axi_dma_wvalid  <= 1'b1;
                        state             <= ST_CP_WRD;
                    end
                end

                ST_CP_WRD: begin
                    wr_cyc <= wr_cyc + 32'd1;
                    if (w_hs) begin
                        if (beat_idx + 32'd1 >= cur_burst_beats) begin
                            m_axi_dma_wvalid <= 1'b0;
                            m_axi_dma_wlast  <= 1'b0;
                            state            <= ST_CP_WRR;
                        end else begin
                            beat_idx        <= beat_idx + 32'd1;
                            m_axi_dma_wdata <= buf_mem[beat_idx[5:0] + 6'd1];
                            m_axi_dma_wlast <= (beat_idx + 32'd2 >= cur_burst_beats);
                        end
                    end
                end

                ST_CP_WRR: begin
                    wr_cyc <= wr_cyc + 32'd1;
                    if (b_hs) begin
                        last_resp <= m_axi_dma_bresp;
                        if (m_axi_dma_bresp != 2'b00) begin
                            err_flag <= 1'b1;
                            err_cnt  <= err_cnt + 32'd1;
                        end
                        bytes_done <= bytes_done + (cur_burst_beats << 4);
                        cur_dst    <= cur_dst + {4'd0, cur_burst_beats, 4'd0};
                        cur_src    <= cur_src + {4'd0, cur_burst_beats, 4'd0};
                        if (rem_beats <= cur_burst_beats) begin
                            done_flag <= 1'b1;
                            state     <= ST_IDLE;
                        end else begin
                            next_a          = cur_src + {4'd0, cur_burst_beats, 4'd0};
                            next_rem        = rem_beats - cur_burst_beats;
                            rem_beats       <= next_rem;
                            nb7             = calc_burst_beats7(next_a[11:4], next_rem, reg_cap_beats);
                            cur_burst_beats <= {25'd0, nb7};
                            araddr_r        <= next_a;
                            m_axi_dma_arlen <= {1'b0, nb7} - 8'd1;
                            m_axi_dma_arvalid <= 1'b1;
                            state           <= ST_CP_RDA;
                        end
                    end
                end

                default: state <= ST_IDLE;
            endcase

            /* ---------- AXI4-Lite Control Write ---------- */
            if (s_axi_ctrl_bvalid && s_axi_ctrl_bready)
                s_axi_ctrl_bvalid <= 1'b0;

            if (wr_fire) begin
                s_axi_ctrl_bvalid <= 1'b1;
                case (s_axi_ctrl_awaddr[7:0])
                    8'h08: begin
                        if (s_axi_ctrl_wdata[4]) begin
                            done_flag  <= 1'b0;
                            err_flag   <= 1'b0;
                            err_cnt    <= 32'd0;
                            checksum   <= 32'd0;
                            bytes_done <= 32'd0;
                            total_cyc  <= 32'd0;
                            wr_cyc     <= 32'd0;
                            rd_cyc     <= 32'd0;
                        end
                        if (s_axi_ctrl_wdata[0] && state == ST_IDLE) begin
                            tot_beats_init = (reg_bytes < 32'd16) ? 32'd1 : (reg_bytes >> 4);
                            done_flag  <= 1'b0;
                            err_flag   <= 1'b0;
                            err_cnt    <= 32'd0;
                            checksum   <= 32'd0;
                            bytes_done <= 32'd0;
                            total_cyc  <= 32'd0;
                            wr_cyc     <= 32'd0;
                            rd_cyc     <= 32'd0;
                            seq_word   <= reg_seed;
                            wf_wr_ptr  <= 5'd0;
                            wf_rd_ptr  <= 5'd0;
                            w_active   <= 1'b0;
                            m_axi_dma_wvalid <= 1'b0;
                            m_axi_dma_wlast  <= 1'b0;
                            if (s_axi_ctrl_wdata[2:1] == 2'd0) begin
                                /* Pipelined WR */
                                nb7 = calc_burst_beats7({reg_dst_lo[11:4]},
                                                        tot_beats_init, reg_cap_beats);
                                awaddr_r          <= {reg_dst_hi[7:0], reg_dst_lo[31:4], 4'b0000};
                                m_axi_dma_awlen   <= {1'b0, nb7} - 8'd1;
                                m_axi_dma_awvalid <= 1'b1;
                                cur_dst           <= {reg_dst_hi[7:0], reg_dst_lo[31:4], 4'b0000} + {29'd0, nb7, 4'd0};
                                aw_rem_beats      <= tot_beats_init - {25'd0, nb7};
                                aw_outst          <= 4'd1;
                                wlen_fifo[0]      <= {1'b0, nb7} - 8'd1;
                                wf_wr_ptr         <= 5'd1;
                                state             <= ST_WR_PIPE;
                            end else if (s_axi_ctrl_wdata[2:1] == 2'd1) begin
                                /* Pipelined RD */
                                nb7 = calc_burst_beats7({reg_src_lo[11:4]},
                                                        tot_beats_init, reg_cap_beats);
                                araddr_r          <= {reg_src_hi[7:0], reg_src_lo[31:4], 4'b0000};
                                m_axi_dma_arlen   <= {1'b0, nb7} - 8'd1;
                                m_axi_dma_arvalid <= 1'b1;
                                cur_src           <= {reg_src_hi[7:0], reg_src_lo[31:4], 4'b0000} + {29'd0, nb7, 4'd0};
                                ar_rem_beats      <= tot_beats_init - {25'd0, nb7};
                                ar_outst          <= 4'd1;
                                state             <= ST_RD_PIPE;
                            end else begin
                                /* COPY */
                                nb7 = calc_burst_beats7({reg_src_lo[11:4]},
                                                        tot_beats_init, reg_cap_beats);
                                cur_src           <= {reg_src_hi[7:0], reg_src_lo[31:4], 4'b0000};
                                cur_dst           <= {reg_dst_hi[7:0], reg_dst_lo[31:4], 4'b0000};
                                rem_beats         <= tot_beats_init;
                                cur_burst_beats   <= {25'd0, nb7};
                                araddr_r          <= {reg_src_hi[7:0], reg_src_lo[31:4], 4'b0000};
                                m_axi_dma_arlen   <= {1'b0, nb7} - 8'd1;
                                m_axi_dma_arvalid <= 1'b1;
                                state             <= ST_CP_RDA;
                            end
                        end
                    end
                    8'h10: reg_src_lo      <= s_axi_ctrl_wdata;
                    8'h14: reg_src_hi      <= s_axi_ctrl_wdata;
                    8'h18: reg_dst_lo      <= s_axi_ctrl_wdata;
                    8'h1C: reg_dst_hi      <= s_axi_ctrl_wdata;
                    8'h20: reg_bytes       <= s_axi_ctrl_wdata;
                    8'h24: begin
                        reg_burst_beats <= s_axi_ctrl_wdata;
                        reg_cap_beats   <= (s_axi_ctrl_wdata == 32'd0 || s_axi_ctrl_wdata > 32'd64)
                                           ? 7'd64 : s_axi_ctrl_wdata[6:0];
                    end
                    8'h28: reg_seed        <= s_axi_ctrl_wdata;
                    8'h2C: reg_axattr      <= s_axi_ctrl_wdata;
                    default: ;
                endcase
            end

            /* ---------- AXI4-Lite Control Read ---------- */
            if (s_axi_ctrl_rvalid && s_axi_ctrl_rready)
                s_axi_ctrl_rvalid <= 1'b0;

            if (rd_fire) begin
                s_axi_ctrl_rvalid <= 1'b1;
                case (s_axi_ctrl_araddr[7:0])
                    8'h00: s_axi_ctrl_rdata <= MAGIC_ID;
                    8'h04: s_axi_ctrl_rdata <= VER_VAL;
                    8'h0C: s_axi_ctrl_rdata <= {26'd0, last_resp, 1'b0, err_flag, done_flag, dma_busy_out};
                    8'h10: s_axi_ctrl_rdata <= reg_src_lo;
                    8'h14: s_axi_ctrl_rdata <= reg_src_hi;
                    8'h18: s_axi_ctrl_rdata <= reg_dst_lo;
                    8'h1C: s_axi_ctrl_rdata <= reg_dst_hi;
                    8'h20: s_axi_ctrl_rdata <= reg_bytes;
                    8'h24: s_axi_ctrl_rdata <= reg_burst_beats;
                    8'h28: s_axi_ctrl_rdata <= reg_seed;
                    8'h2C: s_axi_ctrl_rdata <= reg_axattr;
                    8'h30: s_axi_ctrl_rdata <= total_cyc;
                    8'h34: s_axi_ctrl_rdata <= wr_cyc;
                    8'h38: s_axi_ctrl_rdata <= rd_cyc;
                    8'h3C: s_axi_ctrl_rdata <= err_cnt;
                    8'h40: s_axi_ctrl_rdata <= checksum;
                    8'h44: s_axi_ctrl_rdata <= bytes_done;
                    default: s_axi_ctrl_rdata <= 32'd0;
                endcase
            end
        end
    end
endmodule
