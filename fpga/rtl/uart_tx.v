// 8N1 UART transmitter. Pulse `start` for one clock while !busy.
module uart_tx #(
    parameter CLKS_PER_BIT = 234  // 27 MHz / 115200
) (
    input  wire       clk,
    input  wire [7:0] data,
    input  wire       start,
    output reg        tx = 1'b1,
    output wire       busy
);
    reg [8:0]  shift = 9'h1FF;  // data bits then stop bit, LSB first
    reg [3:0]  left = 4'd0;     // bits still to send after the current one
    reg [15:0] cnt = 16'd0;
    reg        active = 1'b0;

    assign busy = active;

    always @(posedge clk) begin
        if (!active) begin
            if (start) begin
                tx     <= 1'b0;  // start bit
                shift  <= {1'b1, data};
                left   <= 4'd9;
                cnt    <= 16'd0;
                active <= 1'b1;
            end
        end else if (cnt == CLKS_PER_BIT - 1) begin
            cnt <= 16'd0;
            if (left == 4'd0) begin
                active <= 1'b0;  // stop bit finished
            end else begin
                tx    <= shift[0];
                shift <= {1'b1, shift[8:1]};
                left  <= left - 4'd1;
            end
        end else begin
            cnt <= cnt + 16'd1;
        end
    end
endmodule
