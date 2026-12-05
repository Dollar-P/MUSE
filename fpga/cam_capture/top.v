// OV3660 -> Tang Nano 4K -> ESP32 still-image capture.
//
// The FPGA configures the sensor (RGB565, 320x240), then streams the picture to the
// ESP32 over a 4.5 Mbaud UART on header pin 48. It has no frame memory, so each frame
// it sends one vertical stripe (SLEN bytes of every LSTEP-th line); the stripe moves
// across the image frame by frame, and the ESP32 assembles the full picture.
//
// Packets (little-endian), checksum = XOR of every byte after the 0xA5 0x5A sync:
//   line   A5 5A 01 frame line_lo line_hi x0_lo x0_hi len data[len] xor
//   status A5 5A 02 flags id_hi id_lo nacks bpl_lo bpl_hi lpf_lo lpf_hi
//                   lp_lo lp_hi fp0 fp1 fp2 fp3 skipped frame xor
//     flags: bit0 init done, bit1 chip id = 0x3660, bit2 VSYNC level during video
//     bpl: bytes per line, lpf: lines per frame, lp/fp: line/frame period in 27 MHz clocks
module top (
    input  wire       clk,          // 27 MHz
    output wire       led,
    output wire       flash_cs_n,   // keep the config flash deselected (pin 2)
    output wire       link_tx,      // to ESP32 GPIO16
    output wire       cam_xclk,
    input  wire       cam_pclk,
    input  wire       cam_href,
    input  wire       cam_vsync,
    input  wire [7:0] cam_d,        // sensor D[9:2]
    output wire       cam_scl,
    inout  wire       cam_sda
);
    localparam SLEN  = 128;         // bytes per line per stripe (64 pixels)
    localparam LSTEP = 2;           // lines captured per frame: 1 = every line, 2 = every 2nd line (lines can come faster than one packet)

    assign flash_cs_n = 1'b1;

    // ---- 13.5 MHz sensor clock -> 6.75 MHz PCLK with the ROM's PLL settings ----
    reg xclk = 1'b0;
    always @(posedge clk) xclk <= ~xclk;
    assign cam_xclk = xclk;

    // ---- sensor configuration ----
    wire sccb_start, sccb_rd, sccb_busy, sccb_nack, sda_low;
    wire [15:0] sccb_addr;
    wire [7:0] sccb_wdata, sccb_rdata;
    reg [1:0] sda_s = 2'b11;
    always @(posedge clk) sda_s <= {sda_s[0], cam_sda};
    assign cam_sda = sda_low ? 1'b0 : 1'bz;

    sccb_master u_sccb (
        .clk(clk), .start(sccb_start), .rd(sccb_rd), .addr(sccb_addr), .wdata(sccb_wdata),
        .busy(sccb_busy), .rdata(sccb_rdata), .nack(sccb_nack),
        .scl(cam_scl), .sda_low(sda_low), .sda_in(sda_s[1])
    );

    wire init_done;
    wire [15:0] chip_id;
    wire [7:0] nacks;
    cam_init u_init (
        .clk(clk), .done(init_done), .chip_id(chip_id), .nacks(nacks),
        .sccb_start(sccb_start), .sccb_rd(sccb_rd), .sccb_addr(sccb_addr), .sccb_wdata(sccb_wdata),
        .sccb_busy(sccb_busy), .sccb_rdata(sccb_rdata), .sccb_nack(sccb_nack)
    );
    wire id_ok = chip_id == 16'h3660;

    // ---- sample the DVP bus at 27 MHz (4x PCLK) ----
    reg [2:0] pclk_s = 3'd0;
    reg [1:0] href_s = 2'd0, vs_s = 2'd0;
    reg [7:0] d_s0 = 8'd0, d_s1 = 8'd0;
    always @(posedge clk) begin
        pclk_s <= {pclk_s[1:0], cam_pclk};
        href_s <= {href_s[0], cam_href};
        vs_s   <= {vs_s[0], cam_vsync};
        d_s0   <= cam_d;
        d_s1   <= d_s0;
    end
    wire pclk_rise = pclk_s[1] & ~pclk_s[2];
    wire href = href_s[1];
    wire vs = vs_s[1];

    // ---- measurement, stripe capture and packet output (one clock domain) ----
    reg        href_d = 1'b0, vs_d = 1'b0;
    reg        vs_active = 1'b0;       // VSYNC level while lines are sent
    reg [15:0] lines_in_level = 16'd0;
    reg [15:0] byte_cnt = 16'd0;
    reg [15:0] line_idx = 16'd0;
    reg [15:0] bpl = 16'd0, lpf = 16'd0;
    reg [15:0] line_tmr = 16'd0, line_period = 16'd0;
    reg [31:0] frame_tmr = 32'd0, frame_period = 32'd0;
    reg [7:0]  frame = 8'd0, skipped = 8'd0, skipped_last = 8'd0;  // lines dropped (link busy)
    reg [15:0] x0 = 16'd0;
    reg        phase_sel = 1'b0;
    reg        cap_line = 1'b0;        // capturing the current line into buf
    reg        buf_full = 1'b0;
    reg [15:0] buf_line = 16'd0, buf_x0 = 16'd0;
    reg [7:0]  buf_mem [0:SLEN-1];
    reg        status_req = 1'b0;

    // packet sender
    reg        sending = 1'b0;
    reg        ptype_line = 1'b0;
    reg [7:0]  pidx = 8'd0, plen = 8'd0, csum = 8'd0;
    reg        tx_start = 1'b0;
    reg [7:0]  tx_data = 8'd0;
    wire       tx_busy;

    wire [15:0] cap_off = byte_cnt - x0;
    wire        in_stripe = byte_cnt >= x0 && byte_cnt < x0 + SLEN;
    wire        line_selected = (line_idx[0] == phase_sel) || (LSTEP == 1);
    wire        frame_start = (vs != vs_d) && (vs == vs_active);

    reg [7:0] cur;
    always @(*) begin
        if (ptype_line) begin
            case (pidx)
                8'd0: cur = 8'hA5;  8'd1: cur = 8'h5A;  8'd2: cur = 8'h01;
                8'd3: cur = frame;
                8'd4: cur = buf_line[7:0];  8'd5: cur = buf_line[15:8];
                8'd6: cur = buf_x0[7:0];    8'd7: cur = buf_x0[15:8];
                8'd8: cur = SLEN;
                default: cur = (pidx == plen - 8'd1) ? csum : buf_mem[pidx - 8'd9];
            endcase
        end else begin
            case (pidx)
                8'd0: cur = 8'hA5;  8'd1: cur = 8'h5A;  8'd2: cur = 8'h02;
                8'd3: cur = {5'd0, vs_active, id_ok, init_done};
                8'd4: cur = chip_id[15:8];  8'd5: cur = chip_id[7:0];
                8'd6: cur = nacks;
                8'd7: cur = bpl[7:0];          8'd8: cur = bpl[15:8];
                8'd9: cur = lpf[7:0];          8'd10: cur = lpf[15:8];
                8'd11: cur = line_period[7:0]; 8'd12: cur = line_period[15:8];
                8'd13: cur = frame_period[7:0];  8'd14: cur = frame_period[15:8];
                8'd15: cur = frame_period[23:16]; 8'd16: cur = frame_period[31:24];
                8'd17: cur = skipped_last;
                8'd18: cur = frame;
                default: cur = csum;
            endcase
        end
    end

    always @(posedge clk) begin
        href_d   <= href;
        vs_d     <= vs;
        tx_start <= 1'b0;
        if (line_tmr != 16'hFFFF) line_tmr <= line_tmr + 16'd1;
        frame_tmr <= frame_tmr + 32'd1;

        // ---- frame boundaries: VSYNC polarity is learned from where the lines are ----
        if (vs != vs_d) begin
            if (lines_in_level > 16'd16) vs_active <= vs_d;
            lines_in_level <= 16'd0;
        end
        if (frame_start) begin
            lpf          <= line_idx;
            line_idx     <= 16'd0;
            frame        <= frame + 8'd1;
            frame_period <= frame_tmr;
            frame_tmr    <= 32'd0;
            status_req   <= 1'b1;
            skipped_last <= skipped;
            skipped      <= 8'd0;
            // next part of the picture
            if (phase_sel == LSTEP - 1 || LSTEP == 1) begin
                phase_sel <= 1'b0;
                x0 <= (x0 + 2 * SLEN > bpl || bpl == 16'd0) ? 16'd0 : x0 + SLEN;
            end else begin
                phase_sel <= 1'b1;
            end
        end

        // ---- lines ----
        if (href && !href_d) begin
            line_period <= line_tmr;
            line_tmr    <= 16'd0;
            cap_line    <= init_done && line_selected && !buf_full;
            if (init_done && line_selected && buf_full && skipped != 8'hFF) skipped <= skipped + 8'd1;
        end
        if (!href) begin
            byte_cnt <= 16'd0;
            if (href_d) begin                       // line just ended
                bpl            <= byte_cnt;
                lines_in_level <= lines_in_level + 16'd1;
                if (!frame_start) line_idx <= line_idx + 16'd1;
                if (cap_line) begin
                    buf_full <= 1'b1;
                    buf_line <= line_idx;
                    buf_x0   <= x0;
                    cap_line <= 1'b0;
                end
            end
        end else if (pclk_rise) begin
            byte_cnt <= byte_cnt + 16'd1;
            if (cap_line && in_stripe) buf_mem[cap_off[$clog2(SLEN)-1:0]] <= d_s1;
        end

        // ---- packet output ----
        if (!sending) begin
            if (status_req) begin
                status_req <= 1'b0;
                ptype_line <= 1'b0;
                plen <= 8'd20;
                pidx <= 8'd0;
                csum <= 8'd0;
                sending <= 1'b1;
            end else if (buf_full) begin
                ptype_line <= 1'b1;
                plen <= 8'd10 + SLEN;
                pidx <= 8'd0;
                csum <= 8'd0;
                sending <= 1'b1;
            end
        end else if (!tx_busy && !tx_start) begin
            if (pidx == plen) begin
                sending <= 1'b0;
                if (ptype_line) buf_full <= 1'b0;
            end else begin
                tx_data  <= cur;
                tx_start <= 1'b1;
                if (pidx >= 8'd2) csum <= csum ^ cur;
                pidx <= pidx + 8'd1;
            end
        end
    end

    uart_tx #(.CLKS_PER_BIT(6)) u_tx (    // 27 MHz / 6 = 4.5 Mbaud
        .clk(clk), .data(tx_data), .start(tx_start), .tx(link_tx), .busy(tx_busy)
    );

    // ---- LED: slow blink while configuring, toggles every 8 frames when streaming,
    //      fast blink if the chip ID is wrong ----
    reg [23:0] blink = 24'd0;
    always @(posedge clk) blink <= blink + 24'd1;
    assign led = !init_done ? blink[23] : (!id_ok ? blink[21] : frame[3]);
endmodule
