// Nested positional patterns and records form rows of the enclosing array.
package tables;
    localparam int grid[3][3] = '{'{1, 20, -3}, '{400, 5, 6}, '{7, 8000, 9}};

    typedef struct packed {
        int tag;
        int value;
    } entry_t;
    localparam entry_t entries[3] = '{
        entry_t'{
            tag:   1,
            value: 32'hff
        },  // First entry
        entry_t'{
            tag:   200,
            value: 0
        },
        entry_t'{
            tag:   3,
            value: 17
        }
    };

    localparam int     unpacked_rows[2][2] = {{1, 23}, {456, 7}};
    localparam entry_t pairs[2] = '{'{
            tag:   1,
            value: 2
        }, '{
            tag:   100,
            value: 3
        }};

    localparam int     flat[3]   = '{1, 200, 3};
    localparam entry_t one_entry = '{
        tag:   1,
        value: 3
    };
endpackage
