module checks;
    `ifdef CHECKS
        `include "checks.svh"

        /* checks begin */
    `CHECK(a)
    `CHECK(b)
        /* checks end */
    `endif
endmodule
