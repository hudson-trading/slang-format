`define ENABLED      // enabled definition
`define DECL(name) logic name;      // declaration definition
`define VALUE 1      /* value definition */
module trailing_comment_spacing;
    logic ordinary; // ordinary comment
    `ifdef ENABLED      // active condition
        logic active;
    `else      // inactive alternative
        logic inactive;
    `endif      // first end
    `ifndef ENABLED      // inactive condition
        logic hidden;      // inactive declaration
    `elsif OTHER      // inactive elsif
        logic other;
    `else      // active alternative
        logic visible;
    `endif      // second end
    `ifdef OTHER      // adjacent condition
        logic optional_value;
    `endif      /* final end */
    logic final_value;
endmodule
`undef ENABLED      // undef comment
