// A blank line between named arguments keeps the call's continuation indent.
module m;
    initial swatch =
        palette_pkg::mix(
            .strength(3),

        .red      (1),  // Warm tone.
            .blue (2)
        );
endmodule
