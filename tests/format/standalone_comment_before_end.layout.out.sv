// Standalone comments at the end of a case arm belong inside its block.
module m;
    always_comb case (sel)
        0: begin
            // Hold the current value.
        end
        1: begin
            value = 1;

            /* Last action in this arm. */
        end
        2: begin  // Opening comment.
        end  // Closing comment.
        default: begin end
    endcase
endmodule
