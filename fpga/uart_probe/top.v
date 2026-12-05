// Finds out whether the BL702 USB-serial port (/dev/ttyUSB1) reaches pin 44.
// Blinks the LED and sends "TN4K pin44 OK n\r\n" ten times a second at 115200 baud.
// Pin 46 is only an input, so nothing ever fights whatever drives it.
module top (
    input  wire clk,      // 27 MHz
    output wire led,
    output wire uart_tx,  // pin 44
    input  wire uart_rx   // pin 46, unused
);
    reg [24:0] blink = 25'd0;
    always @(posedge clk) blink <= blink + 25'd1;
    assign led = blink[24];

    localparam MSG_LEN = 16;
    reg [3:0] digit = 4'd0;
    reg [4:0] idx = 5'd0;
    reg [21:0] gap = 22'd0;  // ~0.1 s between messages
    reg sending = 1'b0;
    reg start = 1'b0;
    wire busy;
    reg [7:0] ch;

    always @(*) begin
        case (idx)
            5'd0: ch = "T";  5'd1: ch = "N";  5'd2: ch = "4";  5'd3: ch = "K";
            5'd4: ch = " ";  5'd5: ch = "p";  5'd6: ch = "i";  5'd7: ch = "n";
            5'd8: ch = "4";  5'd9: ch = "4";  5'd10: ch = " "; 5'd11: ch = "O";
            5'd12: ch = "K"; 5'd13: ch = " "; 5'd14: ch = "0" + digit;
            5'd15: ch = "\n";
            default: ch = "?";
        endcase
    end

    always @(posedge clk) begin
        start <= 1'b0;
        if (!sending) begin
            gap <= gap + 22'd1;
            if (gap == 22'd2_700_000) begin
                gap <= 22'd0;
                idx <= 5'd0;
                sending <= 1'b1;
            end
        end else if (!busy && !start) begin
            if (idx == MSG_LEN) begin
                sending <= 1'b0;
                digit <= (digit == 4'd9) ? 4'd0 : digit + 4'd1;
            end else begin
                start <= 1'b1;
            end
        end else if (start) begin
            idx <= idx + 5'd1;
        end
    end

    uart_tx #(.CLKS_PER_BIT(234)) u_tx (
        .clk(clk), .data(ch), .start(start), .tx(uart_tx), .busy(busy)
    );
endmodule
