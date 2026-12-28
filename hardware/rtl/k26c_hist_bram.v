// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
`timescale 1ns / 1ps
/*
 * 64-Bin 100%-Coverage Hardware Latency Histogram in BRAM (II=1)
 * Adapted from reference project ode_hist_bram.v for K26C Architecture Evaluation.
 */
module k26c_hist_bram #(
    parameter [3:0] DEFAULT_SHIFT = 4'd2 /* 2^2 = 4 cycles/bin = 20 ns/bin @ 200 MHz */
) (
    input  wire        clk,
    input  wire        rst_n,
    input  wire        clear,
    input  wire [3:0]  bin_shift,
    input  wire        sample_valid,
    input  wire [31:0] sample_cycles,
    input  wire [31:0] deadline_cycles,
    input  wire [5:0]  rd_addr,
    output wire [31:0] rd_data,
    output reg  [31:0] total_count,
    output reg  [31:0] min_val,
    output reg  [31:0] max_val,
    output reg  [31:0] miss_count
);
    (* ram_style = "distributed" *) reg [31:0] bins [0:63];

    integer i;
    initial begin
        for (i = 0; i < 64; i = i + 1)
            bins[i] = 32'd0;
    end

    reg        clr_active;
    reg [5:0]  clr_addr;
    wire [3:0] eff_shift = (bin_shift == 4'd0) ? 4'd0 : bin_shift;
    wire [31:0] shifted  = sample_cycles >> eff_shift;
    wire [5:0]  wr_bin   = (shifted > 32'd63) ? 6'd63 : shifted[5:0];

    reg [31:0] rd_reg;
    assign rd_data = rd_reg;

    always @(posedge clk) begin
        if (!rst_n) begin
            total_count <= 32'd0;
            min_val     <= 32'hFFFFFFFF;
            max_val     <= 32'd0;
            miss_count  <= 32'd0;
            clr_active  <= 1'b1;
            clr_addr    <= 6'd0;
            rd_reg      <= 32'd0;
        end else if (clear) begin
            total_count <= 32'd0;
            min_val     <= 32'hFFFFFFFF;
            max_val     <= 32'd0;
            miss_count  <= 32'd0;
            clr_active  <= 1'b1;
            clr_addr    <= 6'd0;
            rd_reg      <= 32'd0;
        end else if (clr_active) begin
            bins[clr_addr] <= 32'd0;
            if (clr_addr == 6'd63)
                clr_active <= 1'b0;
            else
                clr_addr <= clr_addr + 6'd1;
            rd_reg <= 32'd0;
        end else begin
            if (sample_valid) begin
                bins[wr_bin] <= bins[wr_bin] + 32'd1;
                total_count  <= total_count + 32'd1;
                if (sample_cycles < min_val)
                    min_val <= sample_cycles;
                if (sample_cycles > max_val)
                    max_val <= sample_cycles;
                if (deadline_cycles != 32'd0 && sample_cycles > deadline_cycles)
                    miss_count <= miss_count + 32'd1;
            end
            rd_reg <= bins[rd_addr];
        end
    end
endmodule
