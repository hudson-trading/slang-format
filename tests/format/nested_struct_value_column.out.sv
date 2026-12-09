// Nested fields can share the value column established by a wider outer key.
module m;
    initial begin
        drawing = '{
            bounds:         '{
                low:  point_t'{
                       x: 1,
                       y: 2
                       },
                high: 9
            },
            visible_layers: 3,
            pen:            '{width: 2}
        };
    end
endmodule
