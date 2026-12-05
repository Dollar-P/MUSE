// SCCB (I2C-compatible) master for OmniVision sensors with 16-bit register addresses.
//   write: S [DEV W] A [ADDR_H] A [ADDR_L] A [DATA] A P
//   read:  S [DEV W] A [ADDR_H] A [ADDR_L] A P S [DEV R] A [DATA] NA P
// SCL is driven push-pull (the sensor never stretches the clock); SDA is open-drain:
// sda_low = 1 pulls it low, 0 releases it to the pull-up.
module sccb_master #(
    parameter       QUARTER = 68,     // clk cycles per quarter SCL period: 27 MHz -> ~100 kHz
    parameter [6:0] DEV     = 7'h3C   // OV3660 / OV2640 / OV5640
) (
    input  wire        clk,
    input  wire        start,         // pulse for one clock while !busy
    input  wire        rd,            // 1 = read, 0 = write
    input  wire [15:0] addr,
    input  wire [7:0]  wdata,
    output reg         busy = 1'b0,
    output reg  [7:0]  rdata = 8'd0,
    output reg         nack = 1'b0,   // a byte was not acknowledged in the last transaction
    output reg         scl = 1'b1,
    output reg         sda_low = 1'b0,
    input  wire        sda_in         // synchronised SDA level
);
    localparam OP_START = 2'd0, OP_STOP = 2'd1, OP_WBYTE = 2'd2, OP_RBYTE = 2'd3;

    reg        is_rd = 1'b0;
    reg [15:0] a = 16'd0;
    reg [7:0]  d = 8'd0;
    reg [3:0]  opi = 4'd0;    // step within the transaction
    reg [1:0]  phase = 2'd0;  // quarter of the current SCL period
    reg [3:0]  bitn = 4'd0;   // 0..7 data bits, 8 = acknowledge slot
    reg [7:0]  q = 8'd0;

    // The transaction as a list of steps.
    reg [1:0] op;
    reg [7:0] ob;
    reg       last;
    always @(*) begin
        ob = 8'h00;
        last = 1'b0;
        case ({is_rd, opi})
            {1'b0, 4'd0}, {1'b1, 4'd0}, {1'b1, 4'd5}: op = OP_START;
            {1'b0, 4'd1}, {1'b1, 4'd1}: begin op = OP_WBYTE; ob = {DEV, 1'b0}; end
            {1'b0, 4'd2}, {1'b1, 4'd2}: begin op = OP_WBYTE; ob = a[15:8]; end
            {1'b0, 4'd3}, {1'b1, 4'd3}: begin op = OP_WBYTE; ob = a[7:0]; end
            {1'b0, 4'd4}: begin op = OP_WBYTE; ob = d; end
            {1'b1, 4'd4}: op = OP_STOP;
            {1'b1, 4'd6}: begin op = OP_WBYTE; ob = {DEV, 1'b1}; end
            {1'b1, 4'd7}: op = OP_RBYTE;
            default: begin op = OP_STOP; last = 1'b1; end
        endcase
    end

    always @(posedge clk) begin
        if (!busy) begin
            if (start) begin
                busy  <= 1'b1;
                is_rd <= rd;
                a     <= addr;
                d     <= wdata;
                opi   <= 4'd0;
                phase <= 2'd0;
                bitn  <= 4'd0;
                q     <= 8'd0;
                nack  <= 1'b0;
            end
        end else if (q != QUARTER - 1) begin
            q <= q + 8'd1;
        end else begin
            q <= 8'd0;
            phase <= phase + 2'd1;
            case (op)
                OP_START: case (phase)
                    2'd0: begin scl <= 1'b1; sda_low <= 1'b0; end
                    2'd1: sda_low <= 1'b1;   // SDA falls while SCL is high
                    2'd2: scl <= 1'b0;
                    default: ;
                endcase
                OP_STOP: case (phase)
                    2'd0: begin scl <= 1'b0; sda_low <= 1'b1; end
                    2'd1: scl <= 1'b1;
                    2'd2: sda_low <= 1'b0;   // SDA rises while SCL is high
                    default: ;
                endcase
                default: case (phase)        // one bit of a byte
                    2'd0: begin
                        scl <= 1'b0;
                        sda_low <= (op == OP_WBYTE && bitn != 4'd8) ? ~ob[3'd7 - bitn[2:0]] : 1'b0;
                    end
                    2'd1: scl <= 1'b1;
                    2'd2: begin
                        if (bitn == 4'd8) begin
                            if (op == OP_WBYTE && sda_in) nack <= 1'b1;
                        end else if (op == OP_RBYTE) begin
                            rdata <= {rdata[6:0], sda_in};
                        end
                    end
                    default: scl <= 1'b0;
                endcase
            endcase
            if (phase == 2'd3) begin
                if ((op == OP_WBYTE || op == OP_RBYTE) && bitn != 4'd8) begin
                    bitn <= bitn + 4'd1;
                end else begin
                    bitn <= 4'd0;
                    opi  <= opi + 4'd1;
                end
                if (last) busy <= 1'b0;
            end
        end
    end
endmodule
