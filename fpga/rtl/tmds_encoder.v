// DVI 1.0 TMDS encoder: 8-bit pixel -> 10-bit DC-balanced symbol, one per clock.
// During blanking (de = 0) it sends the control token for c = {C1, C0}
// (channel 0 carries {VSYNC, HSYNC}). Output bit 0 is transmitted first.
module tmds_encoder (
    input  wire       clk,
    input  wire [7:0] d,
    input  wire [1:0] c,
    input  wire       de,
    output reg  [9:0] q = 10'b1101010100
);
    // Stage 1: minimise transitions (XOR or XNOR chain).
    wire [3:0] n1d = d[0] + d[1] + d[2] + d[3] + d[4] + d[5] + d[6] + d[7];
    wire use_xnor = (n1d > 4'd4) || (n1d == 4'd4 && !d[0]);
    wire [8:0] qm;
    assign qm[0] = d[0];
    genvar i;
    generate
        for (i = 1; i < 8; i = i + 1) begin : chain
            assign qm[i] = use_xnor ? ~(qm[i-1] ^ d[i]) : (qm[i-1] ^ d[i]);
        end
    endgenerate
    assign qm[8] = ~use_xnor;

    // Stage 2: keep the running disparity near zero.
    wire [3:0] n1q = qm[0] + qm[1] + qm[2] + qm[3] + qm[4] + qm[5] + qm[6] + qm[7];
    wire signed [4:0] diff = $signed({1'b0, n1q}) - 5'sd4 - 5'sd4 + $signed({1'b0, n1q});  // ones - zeros
    reg  signed [4:0] cnt = 5'sd0;

    always @(posedge clk) begin
        if (!de) begin
            cnt <= 5'sd0;
            case (c)
                2'b00: q <= 10'b1101010100;
                2'b01: q <= 10'b0010101011;
                2'b10: q <= 10'b0101010100;
                default: q <= 10'b1010101011;
            endcase
        end else if (cnt == 5'sd0 || diff == 5'sd0) begin
            q   <= {~qm[8], qm[8], qm[8] ? qm[7:0] : ~qm[7:0]};
            cnt <= qm[8] ? cnt + diff : cnt - diff;
        end else if ((cnt > 5'sd0 && diff > 5'sd0) || (cnt < 5'sd0 && diff < 5'sd0)) begin
            q   <= {1'b1, qm[8], ~qm[7:0]};
            cnt <= cnt + (qm[8] ? 5'sd2 : 5'sd0) - diff;
        end else begin
            q   <= {1'b0, qm[8], qm[7:0]};
            cnt <= cnt - (qm[8] ? 5'sd0 : 5'sd2) + diff;
        end
    end
endmodule
