// A long type name and a multiline parameter list can precede two inline shorthand ports.
module m;
    sample_monitor #(
        .LEVEL (3),
        .COUNT (8)
    ) probe (
        .tick,
        .enable
    );

    sample_monitor #(
        .LEVEL (3),
        .COUNT (8)
    ) full_probe (
        .tick,
        .enable,
        .done
    );
endmodule
