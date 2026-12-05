// Plays the OV3660 init ROM over SCCB, then reads the chip ID (0x300A/0x300B, expect 0x3660).
module cam_init #(
    parameter CLK_HZ = 27_000_000
) (
    input  wire        clk,
    output reg         done = 1'b0,
    output reg  [15:0] chip_id = 16'd0,
    output reg  [7:0]  nacks = 8'd0,   // writes the sensor did not acknowledge (saturates)
    // SCCB master
    output reg         sccb_start = 1'b0,
    output reg         sccb_rd = 1'b0,
    output reg  [15:0] sccb_addr = 16'd0,
    output reg  [7:0]  sccb_wdata = 8'd0,
    input  wire        sccb_busy,
    input  wire [7:0]  sccb_rdata,
    input  wire        sccb_nack
);
`include "ov3660_init.vh"

    localparam MS = CLK_HZ / 1000;
    localparam S_POWER = 3'd0, S_FETCH = 3'd1, S_WAIT = 3'd2, S_DELAY = 3'd3,
               S_ID_HI = 3'd4, S_ID_LO = 3'd5, S_DONE = 3'd6;

    reg [2:0]  state = S_POWER;
    reg [2:0]  after_wait = S_FETCH;
    reg [8:0]  idx = 9'd0;
    reg [31:0] timer = 32'd0;
    reg        launched = 1'b0;

    wire [25:0] entry = ov3660_rom(idx);
    wire [1:0]  op    = entry[25:24];

    always @(posedge clk) begin
        sccb_start <= 1'b0;
        case (state)
            S_POWER: begin                       // let the sensor power up with XCLK running
                timer <= timer + 32'd1;
                if (timer == 50 * MS) begin
                    timer <= 32'd0;
                    state <= S_FETCH;
                end
            end
            S_FETCH: begin
                case (op)
                    2'd0: begin
                        sccb_rd    <= 1'b0;
                        sccb_addr  <= entry[23:8];
                        sccb_wdata <= entry[7:0];
                        sccb_start <= 1'b1;
                        launched   <= 1'b0;
                        after_wait <= S_FETCH;
                        state      <= S_WAIT;
                    end
                    2'd1: begin
                        timer <= entry[7:0] * MS;
                        state <= S_DELAY;
                    end
                    default: state <= S_ID_HI;
                endcase
            end
            S_WAIT: begin                        // busy rises the cycle after start
                launched <= 1'b1;
                if (launched && !sccb_busy) begin
                    if (after_wait == S_FETCH) begin
                        if (sccb_nack && nacks != 8'hFF) nacks <= nacks + 8'd1;
                        idx <= idx + 9'd1;
                    end else if (after_wait == S_ID_LO) begin
                        chip_id[15:8] <= sccb_rdata;
                    end else begin
                        chip_id[7:0] <= sccb_rdata;
                    end
                    state <= after_wait;
                end
            end
            S_DELAY: begin
                if (timer == 32'd0) begin
                    idx   <= idx + 9'd1;
                    state <= S_FETCH;
                end else begin
                    timer <= timer - 32'd1;
                end
            end
            S_ID_HI, S_ID_LO: begin
                sccb_rd    <= 1'b1;
                sccb_addr  <= (state == S_ID_HI) ? 16'h300A : 16'h300B;
                sccb_start <= 1'b1;
                launched   <= 1'b0;
                after_wait <= (state == S_ID_HI) ? S_ID_LO : S_DONE;
                state      <= S_WAIT;
            end
            default: done <= 1'b1;
        endcase
    end
endmodule
