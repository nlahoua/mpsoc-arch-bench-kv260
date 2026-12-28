// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
`timescale 1ns / 1ps
/*
 * Lean Direct-Wired 128-bit AXI4 Full Burst BRAM Slave (32 KB @ 0xB000_0000).
 * 1-beat/cycle (II=1) burst write AND pipelined burst read with 1-entry skid buffer
 * so M_AXI_HPM1_FPD hits true silicon peak bandwidth with zero SmartConnect overhead.
 */
module k26c_axi4_bram128 (
    (* X_INTERFACE_INFO = "xilinx.com:signal:clock:1.0 clk CLK" *)
    (* X_INTERFACE_PARAMETER = "ASSOCIATED_BUSIF s_axi, ASSOCIATED_RESET rst_n" *)
    input  wire         clk,
    (* X_INTERFACE_INFO = "xilinx.com:signal:reset:1.0 rst_n RST" *)
    (* X_INTERFACE_PARAMETER = "POLARITY ACTIVE_LOW" *)
    input  wire         rst_n,

    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 s_axi AWID" *)
    (* X_INTERFACE_PARAMETER = "PROTOCOL AXI4, DATA_WIDTH 128, ADDR_WIDTH 40, ID_WIDTH 16, AWUSER_WIDTH 16, ARUSER_WIDTH 16, MAX_BURST_LENGTH 256, HAS_BURST 1, HAS_LOCK 1, HAS_CACHE 1, HAS_PROT 1, HAS_QOS 1, HAS_WSTRB 1, HAS_BRESP 1, HAS_RRESP 1" *)
    input  wire [15:0]  s_axi_awid,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 s_axi AWADDR" *)
    input  wire [39:0]  s_axi_awaddr,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 s_axi AWLEN" *)
    input  wire [7:0]   s_axi_awlen,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 s_axi AWSIZE" *)
    input  wire [2:0]   s_axi_awsize,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 s_axi AWBURST" *)
    input  wire [1:0]   s_axi_awburst,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 s_axi AWLOCK" *)
    input  wire         s_axi_awlock,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 s_axi AWCACHE" *)
    input  wire [3:0]   s_axi_awcache,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 s_axi AWPROT" *)
    input  wire [2:0]   s_axi_awprot,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 s_axi AWQOS" *)
    input  wire [3:0]   s_axi_awqos,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 s_axi AWUSER" *)
    input  wire [15:0]  s_axi_awuser,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 s_axi AWVALID" *)
    input  wire         s_axi_awvalid,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 s_axi AWREADY" *)
    output wire         s_axi_awready,

    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 s_axi WDATA" *)
    input  wire [127:0] s_axi_wdata,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 s_axi WSTRB" *)
    input  wire [15:0]  s_axi_wstrb,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 s_axi WLAST" *)
    input  wire         s_axi_wlast,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 s_axi WVALID" *)
    input  wire         s_axi_wvalid,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 s_axi WREADY" *)
    output wire         s_axi_wready,

    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 s_axi BID" *)
    output reg  [15:0]  s_axi_bid,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 s_axi BRESP" *)
    output wire [1:0]   s_axi_bresp,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 s_axi BVALID" *)
    output reg          s_axi_bvalid,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 s_axi BREADY" *)
    input  wire         s_axi_bready,

    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 s_axi ARID" *)
    input  wire [15:0]  s_axi_arid,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 s_axi ARADDR" *)
    input  wire [39:0]  s_axi_araddr,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 s_axi ARLEN" *)
    input  wire [7:0]   s_axi_arlen,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 s_axi ARSIZE" *)
    input  wire [2:0]   s_axi_arsize,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 s_axi ARBURST" *)
    input  wire [1:0]   s_axi_arburst,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 s_axi ARLOCK" *)
    input  wire         s_axi_arlock,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 s_axi ARCACHE" *)
    input  wire [3:0]   s_axi_arcache,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 s_axi ARPROT" *)
    input  wire [2:0]   s_axi_arprot,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 s_axi ARQOS" *)
    input  wire [3:0]   s_axi_arqos,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 s_axi ARUSER" *)
    input  wire [15:0]  s_axi_aruser,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 s_axi ARVALID" *)
    input  wire         s_axi_arvalid,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 s_axi ARREADY" *)
    output wire         s_axi_arready,

    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 s_axi RID" *)
    output reg  [15:0]  s_axi_rid,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 s_axi RDATA" *)
    output reg  [127:0] s_axi_rdata,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 s_axi RRESP" *)
    output wire [1:0]   s_axi_rresp,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 s_axi RLAST" *)
    output reg          s_axi_rlast,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 s_axi RVALID" *)
    output reg          s_axi_rvalid,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 s_axi RREADY" *)
    input  wire         s_axi_rready
);
    assign s_axi_bresp = 2'b00;
    assign s_axi_rresp = 2'b00;

    localparam [1:0] ST_IDLE   = 2'd0,
                     ST_WR     = 2'd1,
                     ST_WR_RSP = 2'd2,
                     ST_RD     = 2'd3;

    reg [1:0]   state;
    reg [10:0]  cur_addr, rd_issue_addr;
    reg [7:0]   beat_cnt, len_reg, rd_issue_cnt;
    reg [15:0]  id_reg;

    /* 1-beat/cycle pipelined read stage + 1-entry skid buffer */
    reg         ram_d_vld, ram_d_last;
    reg         skid_vld, skid_last;
    reg [127:0] skid_data;

    assign s_axi_awready = (state == ST_IDLE);
    assign s_axi_wready  = (state == ST_WR);
    assign s_axi_arready = (state == ST_IDLE) && !s_axi_awvalid;

    wire wr_fire = (state == ST_WR) && s_axi_wvalid;

    /* Can we advance the output register RDATA/RVALID this cycle? */
    wire out_accept = (!s_axi_rvalid || s_axi_rready);
    wire can_issue_rd = (state == ST_RD) && (rd_issue_cnt <= len_reg) &&
                        !(skid_vld && ram_d_vld && !out_accept) &&
                        !(s_axi_rvalid && !s_axi_rready && ram_d_vld);

    wire [10:0]  ram_addr = (state == ST_WR) ? cur_addr : rd_issue_addr;
    wire [15:0]  ram_we   = wr_fire ? s_axi_wstrb : 16'd0;
    wire         ram_en   = wr_fire || can_issue_rd;
    wire [127:0] ram_dout;

    xpm_memory_spram #(
        .ADDR_WIDTH_A(11),
        .AUTO_SLEEP_TIME(0),
        .BYTE_WRITE_WIDTH_A(8),
        .CASCADE_HEIGHT(0),
        .ECC_MODE("no_ecc"),
        .MEMORY_INIT_FILE("none"),
        .MEMORY_INIT_PARAM("0"),
        .MEMORY_OPTIMIZATION("true"),
        .MEMORY_PRIMITIVE("block"),
        .MEMORY_SIZE(262144),
        .MESSAGE_CONTROL(0),
        .READ_DATA_WIDTH_A(128),
        .READ_LATENCY_A(1),
        .READ_RESET_VALUE_A("0"),
        .RST_MODE_A("SYNC"),
        .SIM_ASSERT_CHK(0),
        .USE_MEM_INIT(0),
        .WAKEUP_TIME("disable_sleep"),
        .WRITE_DATA_WIDTH_A(128),
        .WRITE_MODE_A("read_first")
    ) u_spram (
        .clka(clk), .rsta(~rst_n), .ena(ram_en), .wea(ram_we),
        .addra(ram_addr), .dina(s_axi_wdata), .douta(ram_dout),
        .regcea(1'b1), .injectsbiterra(1'b0), .injectdbiterra(1'b0),
        .sbiterra(), .dbiterra(),
        .sleep(1'b0)
    );

    always @(posedge clk) begin
        if (!rst_n) begin
            state         <= ST_IDLE;
            cur_addr      <= 11'd0;
            rd_issue_addr <= 11'd0;
            beat_cnt      <= 8'd0;
            rd_issue_cnt  <= 8'd0;
            len_reg       <= 8'd0;
            id_reg        <= 16'd0;
            s_axi_bid     <= 16'd0;
            s_axi_bvalid  <= 1'b0;
            s_axi_rid     <= 16'd0;
            s_axi_rdata   <= 128'd0;
            s_axi_rlast   <= 1'b0;
            s_axi_rvalid  <= 1'b0;
            ram_d_vld     <= 1'b0;
            ram_d_last    <= 1'b0;
            skid_vld      <= 1'b0;
            skid_last     <= 1'b0;
            skid_data     <= 128'd0;
        end else begin
            case (state)
                ST_IDLE: begin
                    ram_d_vld <= 1'b0;
                    skid_vld  <= 1'b0;
                    if (s_axi_awvalid) begin
                        id_reg   <= s_axi_awid;
                        cur_addr <= s_axi_awaddr[14:4];
                        len_reg  <= s_axi_awlen;
                        beat_cnt <= 8'd0;
                        state    <= ST_WR;
                    end else if (s_axi_arvalid) begin
                        id_reg        <= s_axi_arid;
                        rd_issue_addr <= s_axi_araddr[14:4];
                        len_reg       <= s_axi_arlen;
                        rd_issue_cnt  <= 8'd0;
                        beat_cnt      <= 8'd0;
                        state         <= ST_RD;
                    end
                end

                ST_WR: begin
                    if (s_axi_wvalid) begin
                        cur_addr <= cur_addr + 11'd1;
                        if (s_axi_wlast || beat_cnt == len_reg) begin
                            s_axi_bid    <= id_reg;
                            s_axi_bvalid <= 1'b1;
                            state        <= ST_WR_RSP;
                        end else begin
                            beat_cnt <= beat_cnt + 8'd1;
                        end
                    end
                end

                ST_WR_RSP: begin
                    if (s_axi_bready) begin
                        s_axi_bvalid <= 1'b0;
                        state        <= ST_IDLE;
                    end
                end

                ST_RD: begin
                    /* Pipeline output: skid_vld > ram_d_vld */
                    if (out_accept) begin
                        if (skid_vld) begin
                            s_axi_rid    <= id_reg;
                            s_axi_rdata  <= skid_data;
                            s_axi_rlast  <= skid_last;
                            s_axi_rvalid <= 1'b1;
                            if (ram_d_vld) begin
                                skid_data <= ram_dout;
                                skid_last <= ram_d_last;
                                skid_vld  <= 1'b1;
                            end else begin
                                skid_vld  <= 1'b0;
                            end
                        end else if (ram_d_vld) begin
                            s_axi_rid    <= id_reg;
                            s_axi_rdata  <= ram_dout;
                            s_axi_rlast  <= ram_d_last;
                            s_axi_rvalid <= 1'b1;
                        end else begin
                            s_axi_rvalid <= 1'b0;
                            s_axi_rlast  <= 1'b0;
                        end
                    end else if (ram_d_vld && !skid_vld) begin
                        /* Output stalled: park incoming RAM beat in skid buffer */
                        skid_data <= ram_dout;
                        skid_last <= ram_d_last;
                        skid_vld  <= 1'b1;
                    end

                    /* Issue next BRAM read at II=1 */
                    if (can_issue_rd) begin
                        ram_d_vld     <= 1'b1;
                        ram_d_last    <= (rd_issue_cnt == len_reg);
                        rd_issue_addr <= rd_issue_addr + 11'd1;
                        rd_issue_cnt  <= rd_issue_cnt + 8'd1;
                    end else if (!skid_vld || out_accept) begin
                        ram_d_vld <= 1'b0;
                    end

                    /* Return to IDLE on accepted RLAST */
                    if (s_axi_rvalid && s_axi_rready && s_axi_rlast) begin
                        s_axi_rvalid <= 1'b0;
                        s_axi_rlast  <= 1'b0;
                        ram_d_vld    <= 1'b0;
                        skid_vld     <= 1'b0;
                        state        <= ST_IDLE;
                    end
                end

                default: state <= ST_IDLE;
            endcase
        end
    end
endmodule
