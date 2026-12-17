module top;

    bit [14:0] two;
    bit [1:0]  three;
    bit [9:0]  seventy_seven;
    int        val_a;
    int        value_b;
    int        a, b, cc, dddd;

    assign two           = 15'd2;
    assign three         = 2'd3;    // comment 1
    assign seventy_seven = 10'd77;  // comment 2

    assign val_a   = int'(two);
    assign value_b = int'(three);


    assign a = val_a;
    assign b = value_b;

    assign cc   = a + b;
    assign dddd = cc + 1;

endmodule
