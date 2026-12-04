// Pairs of string literals can wrap between entries and keep the braces on the text lines.
module gallery;
    label_panel
      view (
        .caption ({
                      "Select the foreground or background palette. ",
                      "Press the highlighted key to select a different color for this layer."
                  }),
        .hint    ({"left", "right"}),
        .title   ({"Palette"})
    );

    localparam string labels[2] = '{
        "Move the selection to the previous column",
        "Move the selection to the next column"
    };
    localparam label_t actions = '{
        left:  "back",
        right: "next"
    };
    localparam label_t help = '{
        left:  "Move the selection to the previous column",
        right: "Move the selection to the next column"
    };

    localparam string annotated = {
        "Northern lights",  // First segment.
        " after dark"
    };
endmodule
