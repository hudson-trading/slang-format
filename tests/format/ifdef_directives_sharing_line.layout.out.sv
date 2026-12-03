// Conditional directives that share a line (`else `ifdef, `endif `endif)
// format like the same directives written one per line.

module active_outer;
    `ifndef OUTER
        logic a;
    `else
        `ifdef INNER
            logic b;
        `else
            logic c;
        `endif
    `endif
endmodule
