// Off-board check of rtl/uart_rx.v at 6 clocks per bit, with the sender's bit time
// off by -1.5 %, 0 and +1.5 % and a random phase per byte.
`timescale 1ns / 1ps
module uart_rx_tb;
    reg clk = 0;
    always #18.518 clk = ~clk;  // 27 MHz

    reg rx = 1;
    wire [7:0] data;
    wire valid;
    uart_rx #(.CLKS_PER_BIT(6)) dut (.clk(clk), .rx(rx), .data(data), .valid(valid));

    integer errors = 0, got = 0, sent = 0;
    reg [7:0] expect_q [0:4095];
    integer head = 0, tail = 0;
    always @(posedge clk) if (valid) begin
        if (data !== expect_q[tail]) begin
            if (errors < 5) $display("mismatch: expected %h got %h", expect_q[tail], data);
            errors = errors + 1;
        end
        tail = tail + 1;
        got = got + 1;
    end

    task send(input [7:0] b, input real bit_ns);
        integer k;
        begin
            expect_q[head] = b;
            head = head + 1;
            sent = sent + 1;
            rx = 0; #(bit_ns);
            for (k = 0; k < 8; k = k + 1) begin rx = b[k]; #(bit_ns); end
            rx = 1; #(bit_ns);
        end
    endtask

    integer i, s;
    real bit_ns;
    initial begin
        #1000;
        for (s = 0; s < 3; s = s + 1) begin
            bit_ns = 222.222 * (s == 0 ? 0.985 : (s == 1 ? 1.0 : 1.015));
            for (i = 0; i < 600; i = i + 1) begin
                #($urandom % 37);               // random phase against the clock
                send($random, bit_ns);
                if (i % 7 == 0) #(bit_ns * 3);  // some idle gaps
            end
        end
        #5000;
        $display("UART RX: sent %0d, received %0d, errors %0d", sent, got, errors);
        $finish;
    end
endmodule
