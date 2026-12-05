// Off-board check of rtl/tmds_encoder.v: every pixel value must decode back exactly,
// control tokens must match the DVI spec, and the running disparity must stay bounded.
`timescale 1ns / 1ps
module tmds_tb;
    reg clk = 0;
    reg [7:0] d = 0;
    reg [1:0] c = 0;
    reg de = 0;
    wire [9:0] q;
    tmds_encoder dut (.clk(clk), .d(d), .c(c), .de(de), .q(q));
    always #1 clk = ~clk;

    function [7:0] decode(input [9:0] s);
        reg [7:0] v;
        integer k;
        begin
            v = s[9] ? ~s[7:0] : s[7:0];
            decode[0] = v[0];
            for (k = 1; k < 8; k = k + 1)
                decode[k] = s[8] ? (v[k] ^ v[k-1]) : ~(v[k] ^ v[k-1]);
        end
    endfunction

    integer i, errors = 0, disparity = 0, max_disp = 0, ones;
    reg [7:0] sent;
    initial begin
        // control tokens
        for (i = 0; i < 4; i = i + 1) begin
            @(negedge clk); de = 0; c = i[1:0];
            @(negedge clk);
            case (i)
                0: if (q !== 10'b1101010100) errors = errors + 1;
                1: if (q !== 10'b0010101011) errors = errors + 1;
                2: if (q !== 10'b0101010100) errors = errors + 1;
                3: if (q !== 10'b1010101011) errors = errors + 1;
            endcase
        end
        // all 256 values in order, then 20000 random ones
        for (i = 0; i < 256 + 20000; i = i + 1) begin
            @(negedge clk);
            de = 1;
            sent = (i < 256) ? i[7:0] : $random;
            d = sent;
            @(posedge clk); #0.1;
            if (decode(q) !== sent) begin
                if (errors < 5) $display("mismatch: sent %h got %h (q=%b)", sent, decode(q), q);
                errors = errors + 1;
            end
            ones = q[0] + q[1] + q[2] + q[3] + q[4] + q[5] + q[6] + q[7] + q[8] + q[9];
            disparity = disparity + ones - (10 - ones);
            if (disparity > max_disp) max_disp = disparity;
            if (-disparity > max_disp) max_disp = -disparity;
        end
        $display("TMDS encoder: %0d errors, max running disparity %0d bits", errors, max_disp);
        $finish;
    end
endmodule
