class packet;
    rand bit cond1, cond2, cond3, cond4, cond5;
    rand int txn_size, a, b, x, y, z;

    constraint size_c {
        if (cond1) txn_size == 1;
        else if (cond2) txn_size == 2;
        else if (cond3) txn_size == 3;
        else if (cond4) txn_size == 4;
        else if (cond5) txn_size == 6;
        else txn_size == 12;
        if (cond5) a == 4;
    }

    constraint nested_c {
        if (a) {
            x == 1;
        } else if (b) x == 2;
        else x == 3;
        if (a)
            if (b) y == 1;
            else y == 2;
        else y == 3;
    }

    constraint braces_c {
        if (cond1) {
            x == 1;
            y == 2;
            z == 3;
        } else if (cond2) {
            x == 2;
            y == 3;
        } else {
            x == 4;
            y == 7;
            z == 13;
        }
    }

    constraint nested_braces_c {
        if (cond1) {
            x >= 1;
            y == 2;
            if (cond5) x <= 7;
            else x <= 9;
            z == 3;
        } else if (cond2) {
            if (cond3) {
                x == 2;
            } else {
                y == 3;
                if (cond4) z == 41;
            }
        } else {
            x == 4;
            y == 7;
            z == 13;
        }
    }

    // with comments
    constraint nested_braces_comments_c {
        if (cond1) {  // test
            x >= 1;
            y == 2;  // test
            if (cond5) x <= 7;
            else x <= 9;  // test
            z == 3;
        } else if (cond2) {
            // main condition
            if (cond3) {
                x == 2;
            } else {
                y == 3;
                if (cond4) z == 41;
            }
        } else {
            // otherwise these constraints
            x == 4;
            y == 7;
            z == 13;
        }
    }

endclass
