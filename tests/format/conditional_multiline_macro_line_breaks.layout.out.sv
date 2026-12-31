// A macro call that wraps over lines inside a conditional block must not absorb
// the line breaks around it.
`ifndef EXAMPLE_SV
    `define EXAMPLE_SV

    `define EXCLUDE(name, point) ignore_bins name = binsof(point) intersect {0};

    bit x, y;

    covergroup followed_by_bins;
        xy: cross x, y {
            `EXCLUDE(skip_x,
            x)
            ignore_bins skip_y = binsof (y) intersect {0};
        }
    endgroup

    covergroup followed_by_macro;
        xy: cross x, y {
        `EXCLUDE(skip_x,
        x)
        `EXCLUDE(skip_y, y)
        }
    endgroup

`endif
