module checks;
    `ifdef CHECKS
        `include "checks.svh"
initial begin
    a = 1;
end
        `CHECK(a)
    `endif
endmodule
