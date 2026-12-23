`define FEATURE_A
module top (
    input  logic        clk,
    input  logic        rst_n,
`ifdef FEATURE_A
    output logic [15:0] wide_bus,
`endif
    input  logic        z
);
endmodule
