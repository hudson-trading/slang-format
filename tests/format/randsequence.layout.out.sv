module tb;
    bit [31:0] last_addr;

    initial begin
        randsequence (main)
            main: init loop finish;
            init: {
                $display("Initialize");
            };
            loop: repeat (3) action;
            action: read := 3 | write := 1;  // Weighted choice (3:1 ratio)
            finish: {
                $display("Done");
            };
        endsequence
    end

    initial begin
        randsequence (stream)
            stream: init repeat ($urandom_range(3, 5)) init;

            init: {
                bit [31:0] base_addr;
                base_addr = $urandom_range(32'h0000_1000, 32'h0000_F000) & ~32'h3;
                last_addr = base_addr;
                $display("[%0t] INIT: Starting burst at 0x%08h", $time, base_addr);
                #10;
            };

        endsequence
    end
endmodule
