// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
`timescale 1ns / 1ps
/*
 * Lean True Dual-Port 16 KB BRAM IPC (replaces 2x axi_bram_ctrl + blk_mem_gen).
 *   s_axi_a (0xA004_0000): Cortex-A53 FPD (AXI4-Lite 32-bit, 16 KB)
 *   s_axi_b (0x8001_0000): Cortex-R5F_0 LPD (AXI4-Lite 32-bit, 16 KB)
 */
module k26c_ipc_dp_bram (
    (* X_INTERFACE_INFO = "xilinx.com:signal:clock:1.0 clk CLK" *)
    (* X_INTERFACE_PARAMETER = "ASSOCIATED_BUSIF s_axi_a:s_axi_b, ASSOCIATED_RESET rst_n" *)
    input  wire        clk,
    (* X_INTERFACE_INFO = "xilinx.com:signal:reset:1.0 rst_n RST" *)
    (* X_INTERFACE_PARAMETER = "POLARITY ACTIVE_LOW" *)
    input  wire        rst_n,

    /* Port A: A53 FPD (0xA004_0000, 16 KB) */
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 s_axi_a AWADDR" *)
    (* X_INTERFACE_PARAMETER = "PROTOCOL AXI4LITE, DATA_WIDTH 32, ADDR_WIDTH 14" *)
    input  wire [13:0] s_axi_a_awaddr,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 s_axi_a AWPROT" *)
    input  wire [2:0]  s_axi_a_awprot,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 s_axi_a AWVALID" *)
    input  wire        s_axi_a_awvalid,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 s_axi_a AWREADY" *)
    output wire        s_axi_a_awready,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 s_axi_a WDATA" *)
    input  wire [31:0] s_axi_a_wdata,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 s_axi_a WSTRB" *)
    input  wire [3:0]  s_axi_a_wstrb,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 s_axi_a WVALID" *)
    input  wire        s_axi_a_wvalid,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 s_axi_a WREADY" *)
    output wire        s_axi_a_wready,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 s_axi_a BRESP" *)
    output wire [1:0]  s_axi_a_bresp,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 s_axi_a BVALID" *)
    output reg         s_axi_a_bvalid,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 s_axi_a BREADY" *)
    input  wire        s_axi_a_bready,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 s_axi_a ARADDR" *)
    input  wire [13:0] s_axi_a_araddr,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 s_axi_a ARPROT" *)
    input  wire [2:0]  s_axi_a_arprot,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 s_axi_a ARVALID" *)
    input  wire        s_axi_a_arvalid,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 s_axi_a ARREADY" *)
    output wire        s_axi_a_arready,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 s_axi_a RDATA" *)
    output reg  [31:0] s_axi_a_rdata,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 s_axi_a RRESP" *)
    output wire [1:0]  s_axi_a_rresp,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 s_axi_a RVALID" *)
    output reg         s_axi_a_rvalid,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 s_axi_a RREADY" *)
    input  wire        s_axi_a_rready,

    /* Port B: R5F_0 LPD (0x8001_0000, 16 KB) */
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 s_axi_b AWADDR" *)
    (* X_INTERFACE_PARAMETER = "PROTOCOL AXI4LITE, DATA_WIDTH 32, ADDR_WIDTH 14" *)
    input  wire [13:0] s_axi_b_awaddr,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 s_axi_b AWPROT" *)
    input  wire [2:0]  s_axi_b_awprot,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 s_axi_b AWVALID" *)
    input  wire        s_axi_b_awvalid,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 s_axi_b AWREADY" *)
    output wire        s_axi_b_awready,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 s_axi_b WDATA" *)
    input  wire [31:0] s_axi_b_wdata,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 s_axi_b WSTRB" *)
    input  wire [3:0]  s_axi_b_wstrb,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 s_axi_b WVALID" *)
    input  wire        s_axi_b_wvalid,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 s_axi_b WREADY" *)
    output wire        s_axi_b_wready,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 s_axi_b BRESP" *)
    output wire [1:0]  s_axi_b_bresp,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 s_axi_b BVALID" *)
    output reg         s_axi_b_bvalid,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 s_axi_b BREADY" *)
    input  wire        s_axi_b_bready,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 s_axi_b ARADDR" *)
    input  wire [13:0] s_axi_b_araddr,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 s_axi_b ARPROT" *)
    input  wire [2:0]  s_axi_b_arprot,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 s_axi_b ARVALID" *)
    input  wire        s_axi_b_arvalid,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 s_axi_b ARREADY" *)
    output wire        s_axi_b_arready,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 s_axi_b RDATA" *)
    output reg  [31:0] s_axi_b_rdata,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 s_axi_b RRESP" *)
    output wire [1:0]  s_axi_b_rresp,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 s_axi_b RVALID" *)
    output reg         s_axi_b_rvalid,
    (* X_INTERFACE_INFO = "xilinx.com:interface:aximm:1.0 s_axi_b RREADY" *)
    input  wire        s_axi_b_rready
);
    assign s_axi_a_bresp = 2'b00;
    assign s_axi_a_rresp = 2'b00;
    assign s_axi_b_bresp = 2'b00;
    assign s_axi_b_rresp = 2'b00;

    /* Port A control (read has priority when both arrive; separate AW/W latches) */
    reg        a_rd_pend, a_aw_seen, a_w_seen;
    reg [11:0] a_aw_addr_r;
    reg [31:0] a_w_data_r;
    reg [3:0]  a_w_strb_r;

    assign s_axi_a_arready = !s_axi_a_rvalid && !a_rd_pend;
    wire   a_rd_fire       = s_axi_a_arvalid && s_axi_a_arready;
    assign s_axi_a_awready = !s_axi_a_bvalid && !a_aw_seen;
    assign s_axi_a_wready  = !s_axi_a_bvalid && !a_w_seen;

    wire a_have_aw = a_aw_seen || (s_axi_a_awvalid && s_axi_a_awready);
    wire a_have_w  = a_w_seen  || (s_axi_a_wvalid  && s_axi_a_wready);
    wire a_wr_do   = a_have_aw && a_have_w && !a_rd_fire && !s_axi_a_bvalid;

    wire [11:0] bram_addra = a_rd_fire ? s_axi_a_araddr[13:2]
                                       : (a_aw_seen ? a_aw_addr_r : s_axi_a_awaddr[13:2]);
    wire [31:0] bram_dina  = a_w_seen ? a_w_data_r : s_axi_a_wdata;
    wire [3:0]  bram_wea   = a_wr_do  ? (a_w_seen ? a_w_strb_r : s_axi_a_wstrb) : 4'b0000;
    wire        bram_ena   = a_rd_fire || a_wr_do;
    wire [31:0] bram_douta;

    /* Port B control */
    reg        b_rd_pend, b_aw_seen, b_w_seen;
    reg [11:0] b_aw_addr_r;
    reg [31:0] b_w_data_r;
    reg [3:0]  b_w_strb_r;

    assign s_axi_b_arready = !s_axi_b_rvalid && !b_rd_pend;
    wire   b_rd_fire       = s_axi_b_arvalid && s_axi_b_arready;
    assign s_axi_b_awready = !s_axi_b_bvalid && !b_aw_seen;
    assign s_axi_b_wready  = !s_axi_b_bvalid && !b_w_seen;

    wire b_have_aw = b_aw_seen || (s_axi_b_awvalid && s_axi_b_awready);
    wire b_have_w  = b_w_seen  || (s_axi_b_wvalid  && s_axi_b_wready);
    wire b_wr_do   = b_have_aw && b_have_w && !b_rd_fire && !s_axi_b_bvalid;

    wire [11:0] bram_addrb = b_rd_fire ? s_axi_b_araddr[13:2]
                                       : (b_aw_seen ? b_aw_addr_r : s_axi_b_awaddr[13:2]);
    wire [31:0] bram_dinb  = b_w_seen ? b_w_data_r : s_axi_b_wdata;
    wire [3:0]  bram_web   = b_wr_do  ? (b_w_seen ? b_w_strb_r : s_axi_b_wstrb) : 4'b0000;
    wire        bram_enb   = b_rd_fire || b_wr_do;
    wire [31:0] bram_doutb;

    xpm_memory_tdpram #(
        .ADDR_WIDTH_A(12),
        .ADDR_WIDTH_B(12),
        .AUTO_SLEEP_TIME(0),
        .BYTE_WRITE_WIDTH_A(8),
        .BYTE_WRITE_WIDTH_B(8),
        .CASCADE_HEIGHT(0),
        .CLOCKING_MODE("common_clock"),
        .ECC_MODE("no_ecc"),
        .MEMORY_INIT_FILE("none"),
        .MEMORY_INIT_PARAM("0"),
        .MEMORY_OPTIMIZATION("true"),
        .MEMORY_PRIMITIVE("block"),
        .MEMORY_SIZE(131072),
        .MESSAGE_CONTROL(0),
        .READ_DATA_WIDTH_A(32),
        .READ_DATA_WIDTH_B(32),
        .READ_LATENCY_A(1),
        .READ_LATENCY_B(1),
        .READ_RESET_VALUE_A("0"),
        .READ_RESET_VALUE_B("0"),
        .RST_MODE_A("SYNC"),
        .RST_MODE_B("SYNC"),
        .SIM_ASSERT_CHK(0),
        .USE_EMBEDDED_CONSTRAINT(0),
        .USE_MEM_INIT(0),
        .WAKEUP_TIME("disable_sleep"),
        .WRITE_DATA_WIDTH_A(32),
        .WRITE_DATA_WIDTH_B(32),
        .WRITE_MODE_A("read_first"),
        .WRITE_MODE_B("read_first")
    ) u_tdpram (
        .clka(clk), .rsta(~rst_n), .ena(bram_ena), .wea(bram_wea),
        .addra(bram_addra), .dina(bram_dina), .douta(bram_douta),
        .regcea(1'b1), .injectsbiterra(1'b0), .injectdbiterra(1'b0),
        .sbiterra(), .dbiterra(),
        .clkb(clk), .rstb(~rst_n), .enb(bram_enb), .web(bram_web),
        .addrb(bram_addrb), .dinb(bram_dinb), .doutb(bram_doutb),
        .regceb(1'b1), .injectsbiterrb(1'b0), .injectdbiterrb(1'b0),
        .sbiterrb(), .dbiterrb(),
        .sleep(1'b0)
    );

    always @(posedge clk) begin
        if (!rst_n) begin
            a_rd_pend <= 1'b0; a_aw_seen <= 1'b0; a_w_seen <= 1'b0;
            a_aw_addr_r <= 12'd0; a_w_data_r <= 32'd0; a_w_strb_r <= 4'd0;
            s_axi_a_bvalid <= 1'b0; s_axi_a_rvalid <= 1'b0; s_axi_a_rdata <= 32'd0;

            b_rd_pend <= 1'b0; b_aw_seen <= 1'b0; b_w_seen <= 1'b0;
            b_aw_addr_r <= 12'd0; b_w_data_r <= 32'd0; b_w_strb_r <= 4'd0;
            s_axi_b_bvalid <= 1'b0; s_axi_b_rvalid <= 1'b0; s_axi_b_rdata <= 32'd0;
        end else begin
            /* Port A FSM */
            if (s_axi_a_bvalid && s_axi_a_bready) s_axi_a_bvalid <= 1'b0;
            if (s_axi_a_rvalid && s_axi_a_rready) s_axi_a_rvalid <= 1'b0;

            if (a_rd_fire) begin
                a_rd_pend <= 1'b1;
            end else if (a_rd_pend) begin
                a_rd_pend      <= 1'b0;
                s_axi_a_rdata  <= bram_douta;
                s_axi_a_rvalid <= 1'b1;
            end

            if (s_axi_a_awvalid && s_axi_a_awready) begin
                a_aw_seen   <= 1'b1;
                a_aw_addr_r <= s_axi_a_awaddr[13:2];
            end
            if (s_axi_a_wvalid && s_axi_a_wready) begin
                a_w_seen   <= 1'b1;
                a_w_data_r <= s_axi_a_wdata;
                a_w_strb_r <= s_axi_a_wstrb;
            end
            if (a_wr_do) begin
                a_aw_seen      <= 1'b0;
                a_w_seen       <= 1'b0;
                s_axi_a_bvalid <= 1'b1;
            end

            /* Port B FSM */
            if (s_axi_b_bvalid && s_axi_b_bready) s_axi_b_bvalid <= 1'b0;
            if (s_axi_b_rvalid && s_axi_b_rready) s_axi_b_rvalid <= 1'b0;

            if (b_rd_fire) begin
                b_rd_pend <= 1'b1;
            end else if (b_rd_pend) begin
                b_rd_pend      <= 1'b0;
                s_axi_b_rdata  <= bram_doutb;
                s_axi_b_rvalid <= 1'b1;
            end

            if (s_axi_b_awvalid && s_axi_b_awready) begin
                b_aw_seen   <= 1'b1;
                b_aw_addr_r <= s_axi_b_awaddr[13:2];
            end
            if (s_axi_b_wvalid && s_axi_b_wready) begin
                b_w_seen   <= 1'b1;
                b_w_data_r <= s_axi_b_wdata;
                b_w_strb_r <= s_axi_b_wstrb;
            end
            if (b_wr_do) begin
                b_aw_seen      <= 1'b0;
                b_w_seen       <= 1'b0;
                s_axi_b_bvalid <= 1'b1;
            end
        end
    end
endmodule
