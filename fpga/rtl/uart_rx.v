// 8N1 UART receiver. `valid` pulses for one clock with each received byte.
module uart_rx #(
    parameter CLKS_PER_BIT = 6  // 27 MHz / 4.5 Mbaud
) (
    input  wire       clk,
    input  wire       rx,
    output reg  [7:0] data = 8'd0,
    output reg        valid = 1'b0
);
    reg [2:0]  rx_s = 3'b111;   // synchroniser + previous level
    reg        active = 1'b0;
    reg [3:0]  bitn = 4'd0;     // 0 start, 1..8 data, 9 stop
    reg [15:0] cnt = 16'd0;

    always @(posedge clk) begin
        rx_s  <= {rx_s[1:0], rx};
        valid <= 1'b0;
        if (!active) begin
            if (rx_s[2] && !rx_s[1]) begin        // falling edge: start bit
                active <= 1'b1;
                bitn   <= 4'd0;
                cnt    <= CLKS_PER_BIT / 2;       // aim for the middle of each bit
            end
        end else if (cnt == CLKS_PER_BIT - 1) begin
            cnt <= 16'd0;
            if (bitn == 4'd0) begin
                if (rx_s[1]) active <= 1'b0;      // glitch, not a start bit
            end else if (bitn <= 4'd8) begin
                data <= {rx_s[1], data[7:1]};     // LSB first
            end else begin
                active <= 1'b0;
                valid  <= rx_s[1];                // stop bit must be high
            end
            bitn <= bitn + 4'd1;
        end else begin
            cnt <= cnt + 16'd1;
        end
    end
endmodule
