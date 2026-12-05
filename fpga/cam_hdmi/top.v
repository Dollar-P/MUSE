// Tang Nano 4K: OV3660 setup + HDMI (DVI) live preview with detection boxes from the ESP32.
//
// One clock domain: the PLL makes 135 MHz for the TMDS serialisers and CLKDIV /5 gives the
// 27 MHz pixel clock, which also runs the camera logic and the UARTs.
//
//   camera 320x240 RGB565 --(every 2nd pixel and line)--> 160x120 RGB332 framebuffer (block RAM)
//   framebuffer --(x4)--> 640x480 picture centred in 720x480 @ 60 Hz HDMI, boxes drawn on top
//   ESP32 --(pin 47, 4.5 Mbaud)--> box packets: A5 5A 10 n {x1_lo x1_hi y1 x2_lo x2_hi y2 score}*n xor
//   status --(pin 48, 4.5 Mbaud, 10 Hz)--> ESP32
//
// Status packet, checksum = XOR of bytes 2..29:
//   A5 5A 03 flags id_hi id_lo nacks bpl_lo bpl_hi lpf_lo lpf_hi lp_lo lp_hi fp0 fp1 fp2 fp3
//   data_xor cam_frame hdmi_lo hdmi_hi boxpk_lo boxpk_hi flags2 bist_lo bist_hi nbox
//   box0_x1_lo box0_x1_hi box0_y1 xor
//   flags:  bit0 init done, bit1 chip id 0x3660, bit2 VSYNC level during video, bit3 PLL locked
//   flags2: bit0 framebuffer self-test done, bit1 it passed
module top (
    input  wire       clk,          // 27 MHz crystal: PLL input only
    output wire       led,
    output wire       flash_cs_n,   // keep the config flash deselected (pin 2)
    output wire       link_tx,      // status to ESP32 GPIO16 (pin 48)
    input  wire       link_rx,      // boxes from ESP32 GPIO15 (pin 47)
    output wire       cam_xclk,
    input  wire       cam_pclk,
    input  wire       cam_href,
    input  wire       cam_vsync,
    input  wire [7:0] cam_d,        // sensor D[9:2]
    output wire       cam_scl,
    inout  wire       cam_sda,
    output wire       tmds_clk_p,
    output wire       tmds_clk_n,
    output wire [2:0] tmds_d_p,     // 0 blue (+sync), 1 green, 2 red
    output wire [2:0] tmds_d_n
);
    assign flash_cs_n = 1'b1;

    // ---------------- clocks ----------------
    wire clk_x5, pll_lock, pclk;
    PLLVR pll (
        .CLKOUT(clk_x5), .LOCK(pll_lock), .CLKIN(clk), .CLKFB(1'b0),
        .RESET(1'b0), .RESET_P(1'b0),
        .FBDSEL(6'd0), .IDSEL(6'd0), .ODSEL(6'd0),
        .DUTYDA(4'd0), .PSDA(4'd0), .FDLY(4'd0), .VREN(1'b1)
    );
    defparam pll.FCLKIN = "27";
    defparam pll.DYN_IDIV_SEL = "false";
    defparam pll.IDIV_SEL = 0;            // /1
    defparam pll.DYN_FBDIV_SEL = "false";
    defparam pll.FBDIV_SEL = 4;           // x5 -> 135 MHz
    defparam pll.DYN_ODIV_SEL = "false";
    defparam pll.ODIV_SEL = 8; // VCO = 1080 MHz
    defparam pll.PSDA_SEL = "0000";
    defparam pll.DYN_DA_EN = "false";
    defparam pll.DUTYDA_SEL = "1000";
    defparam pll.CLKOUT_FT_DIR = 1'b1;
    defparam pll.CLKOUTP_FT_DIR = 1'b1;
    defparam pll.CLKOUT_DLY_STEP = 0;
    defparam pll.CLKOUTP_DLY_STEP = 0;
    defparam pll.CLKFB_SEL = "internal";
    defparam pll.CLKOUT_BYPASS = "false";
    defparam pll.CLKOUTP_BYPASS = "false";
    defparam pll.CLKOUTD_BYPASS = "false";
    defparam pll.DYN_SDIV_SEL = 2;
    defparam pll.CLKOUTD_SRC = "CLKOUT";
    defparam pll.CLKOUTD3_SRC = "CLKOUT";
    defparam pll.DEVICE = "GW1NSR-4C";

    CLKDIV #(.DIV_MODE("5")) clk_div (
        .CLKOUT(pclk), .HCLKIN(clk_x5), .RESETN(pll_lock), .CALIB(1'b0)
    );

    // reset released 32 pixel clocks after the PLL locks
    reg [1:0] lock_s = 2'b00;
    reg [4:0] rst_cnt = 5'd0;
    reg       rst_n = 1'b0;
    always @(posedge pclk) begin
        lock_s <= {lock_s[0], pll_lock};
        if (!lock_s[1]) begin
            rst_cnt <= 5'd0;
            rst_n <= 1'b0;
        end else if (rst_cnt != 5'd31) begin
            rst_cnt <= rst_cnt + 5'd1;
        end else begin
            rst_n <= 1'b1;
        end
    end

    // ---------------- camera: clock + configuration ----------------
    reg xclk = 1'b0;                      // 13.5 MHz -> 6.75 MHz PCLK with the ROM's PLL settings
    always @(posedge pclk) xclk <= ~xclk;
    assign cam_xclk = xclk;

    wire sccb_start, sccb_rd, sccb_busy, sccb_nack, sda_low;
    wire [15:0] sccb_addr;
    wire [7:0] sccb_wdata, sccb_rdata;
    reg [1:0] sda_s = 2'b11;
    always @(posedge pclk) sda_s <= {sda_s[0], cam_sda};
    assign cam_sda = sda_low ? 1'b0 : 1'bz;

    sccb_master u_sccb (
        .clk(pclk), .start(sccb_start), .rd(sccb_rd), .addr(sccb_addr), .wdata(sccb_wdata),
        .busy(sccb_busy), .rdata(sccb_rdata), .nack(sccb_nack),
        .scl(cam_scl), .sda_low(sda_low), .sda_in(sda_s[1])
    );

    wire init_done;
    wire [15:0] chip_id;
    wire [7:0] nacks;
    cam_init u_init (
        .clk(pclk), .done(init_done), .chip_id(chip_id), .nacks(nacks),
        .sccb_start(sccb_start), .sccb_rd(sccb_rd), .sccb_addr(sccb_addr), .sccb_wdata(sccb_wdata),
        .sccb_busy(sccb_busy), .sccb_rdata(sccb_rdata), .sccb_nack(sccb_nack)
    );
    wire id_ok = chip_id == 16'h3660;

    // ---------------- camera stream (sampled at 4x PCLK) ----------------
    reg [2:0] pclk_s = 3'd0;
    reg [1:0] href_s = 2'd0, vs_s = 2'd0;
    reg [7:0] d_s0 = 8'd0, d_s1 = 8'd0;
    always @(posedge pclk) begin
        pclk_s <= {pclk_s[1:0], cam_pclk};
        href_s <= {href_s[0], cam_href};
        vs_s   <= {vs_s[0], cam_vsync};
        d_s0   <= cam_d;
        d_s1   <= d_s0;
    end
    wire pix_edge = pclk_s[1] & ~pclk_s[2];
    wire href = href_s[1];
    wire vs = vs_s[1];

    reg        href_d = 1'b0, vs_d = 1'b0, vs_active = 1'b0;
    reg [15:0] lines_in_level = 16'd0, byte_cnt = 16'd0, line_idx = 16'd0;
    reg [15:0] bpl = 16'd0, lpf = 16'd0, line_tmr = 16'd0, line_period = 16'd0;
    reg [31:0] frame_tmr = 32'd0, frame_period = 32'd0;
    reg [7:0]  cam_frame = 8'd0, data_xor = 8'd0, data_xor_last = 8'd0;
    reg [7:0]  pix_hi = 8'd0;              // first byte of the current RGB565 pixel
    wire       frame_start = (vs != vs_d) && (vs == vs_active);

    // framebuffer write port (camera side)
    reg        cam_we = 1'b0;
    reg [14:0] cam_waddr = 15'd0;
    reg [7:0]  cam_wdata = 8'd0;
    wire [7:0] fx_w = byte_cnt[9:2];      // 4 bytes per kept pixel: every 2nd RGB565 pixel
    wire [6:0] fy_w = line_idx[7:1];      // every 2nd line

    always @(posedge pclk) begin
        href_d <= href;
        vs_d <= vs;
        cam_we <= 1'b0;
        if (line_tmr != 16'hFFFF) line_tmr <= line_tmr + 16'd1;
        frame_tmr <= frame_tmr + 32'd1;
        if (vs != vs_d) begin
            if (lines_in_level > 16'd16) vs_active <= vs_d;
            lines_in_level <= 16'd0;
        end
        if (frame_start) begin
            lpf <= line_idx;
            line_idx <= 16'd0;
            cam_frame <= cam_frame + 8'd1;
            frame_period <= frame_tmr;
            frame_tmr <= 32'd0;
            data_xor_last <= data_xor;
            data_xor <= 8'd0;
        end
        if (href && !href_d) begin
            line_period <= line_tmr;
            line_tmr <= 16'd0;
        end
        if (!href) begin
            byte_cnt <= 16'd0;
            if (href_d) begin
                bpl <= byte_cnt;
                lines_in_level <= lines_in_level + 16'd1;
                if (!frame_start) line_idx <= line_idx + 16'd1;
            end
        end else if (pix_edge) begin
            byte_cnt <= byte_cnt + 16'd1;
            data_xor <= data_xor ^ d_s1;
            if (!byte_cnt[0]) begin
                pix_hi <= d_s1;
            end else if (!byte_cnt[1] && !line_idx[0] && line_idx < 16'd240 && byte_cnt < 16'd640) begin
                // RGB565 {hi, lo} -> RGB332 {R[4:2], G[5:3], B[4:3]}
                cam_we    <= 1'b1;
                cam_waddr <= {fy_w, 7'd0} + {2'd0, fy_w, 5'd0} + {7'd0, fx_w};
                cam_wdata <= {pix_hi[7:5], pix_hi[2:0], d_s1[4:3]};
            end
        end
    end

    // ---------------- framebuffer: 160x120 RGB332 in block RAM ----------------
    localparam FB_W = 160, FB_H = 120, FB_SIZE = FB_W * FB_H;
    reg [7:0]  fb [0:FB_SIZE-1];
    reg [7:0]  fb_q = 8'd0;
    reg        fb_we;
    reg [14:0] fb_waddr, fb_raddr;
    reg [7:0]  fb_wdata;

    // Self-test after reset: write a pattern everywhere, read it back, count mismatches.
    localparam B_WRITE = 2'd0, B_READ = 2'd1, B_DONE = 2'd2;
    reg [1:0]  bist_state = B_WRITE;
    reg [14:0] bist_addr = 15'd0, bist_addr_d = 15'd0;
    reg        bist_check = 1'b0;
    reg [15:0] bist_errors = 16'd0;
    wire       bist_done = bist_state == B_DONE;
    function [7:0] pattern(input [14:0] a);
        pattern = a[7:0] ^ {1'b0, a[14:8]} ^ 8'h5A;
    endfunction

    wire [14:0] disp_raddr;
    always @(*) begin
        if (bist_state == B_WRITE) begin
            fb_we = rst_n; fb_waddr = bist_addr; fb_wdata = pattern(bist_addr);
        end else begin
            fb_we = cam_we && bist_done && init_done; fb_waddr = cam_waddr; fb_wdata = cam_wdata;
        end
        fb_raddr = (bist_state == B_READ) ? bist_addr : disp_raddr;
    end

    always @(posedge pclk) begin
        if (fb_we) fb[fb_waddr] <= fb_wdata;
        fb_q <= fb[fb_raddr];
    end

    always @(posedge pclk) begin
        bist_check  <= 1'b0;
        bist_addr_d <= bist_addr;
        if (bist_check && fb_q != pattern(bist_addr_d) && bist_errors != 16'hFFFF)
            bist_errors <= bist_errors + 16'd1;
        if (rst_n) case (bist_state)
            B_WRITE: begin
                bist_addr <= (bist_addr == FB_SIZE - 1) ? 15'd0 : bist_addr + 15'd1;
                if (bist_addr == FB_SIZE - 1) bist_state <= B_READ;
            end
            B_READ: begin
                bist_check <= 1'b1;
                bist_addr  <= bist_addr + 15'd1;
                if (bist_addr == FB_SIZE - 1) bist_state <= B_DONE;
            end
            default: ;
        endcase
    end
    // bist_check is registered one clock after the read address, matching fb_q's latency
    // (address at cycle n -> fb_q valid at n+1 -> compared at n+1 with bist_addr_d).

    // ---------------- boxes from the ESP32 ----------------
    localparam MAXB = 8;
    wire [7:0] rx_data;
    wire       rx_valid;
    uart_rx #(.CLKS_PER_BIT(6)) u_rx (.clk(pclk), .rx(link_rx), .data(rx_data), .valid(rx_valid));

    reg [8:0]  bx1 [0:MAXB-1], bx2 [0:MAXB-1];   // camera pixels, 0..319
    reg [7:0]  by1 [0:MAXB-1], by2 [0:MAXB-1];   // 0..239
    reg [8:0]  sx1 [0:MAXB-1], sx2 [0:MAXB-1];   // shadow copy while a packet arrives
    reg [7:0]  sy1 [0:MAXB-1], sy2 [0:MAXB-1];
    reg [3:0]  nbox = 4'd0, sn = 4'd0;
    reg [15:0] box_pkts = 16'd0;
    reg [24:0] box_age = 25'd0;                  // clear boxes after ~1.2 s without packets

    localparam P_A5 = 3'd0, P_5A = 3'd1, P_TYPE = 3'd2, P_N = 3'd3, P_BODY = 3'd4, P_SUM = 3'd5;
    reg [2:0] pst = P_A5;
    reg [2:0] bi = 3'd0;       // box index
    reg [2:0] bk = 3'd0;       // byte within box (0..6)
    reg [7:0] pxor = 8'd0, lo = 8'd0;
    integer k;

    always @(posedge pclk) begin
        if (box_age != 25'h1FFFFFF) box_age <= box_age + 25'd1;
        else nbox <= 4'd0;
        if (rx_valid) begin
            case (pst)
                P_A5: if (rx_data == 8'hA5) pst <= P_5A;
                P_5A: pst <= (rx_data == 8'h5A) ? P_TYPE : (rx_data == 8'hA5 ? P_5A : P_A5);
                P_TYPE: begin
                    pxor <= rx_data;
                    pst <= (rx_data == 8'h10) ? P_N : P_A5;
                end
                P_N: begin
                    pxor <= pxor ^ rx_data;
                    sn <= rx_data[3:0];
                    bi <= 3'd0;
                    bk <= 3'd0;
                    if (rx_data > MAXB) pst <= P_A5;
                    else pst <= (rx_data == 8'd0) ? P_SUM : P_BODY;
                end
                P_BODY: begin
                    pxor <= pxor ^ rx_data;
                    case (bk)
                        3'd0: lo <= rx_data;
                        3'd1: sx1[bi] <= {rx_data[0], lo};
                        3'd2: sy1[bi] <= rx_data;
                        3'd3: lo <= rx_data;
                        3'd4: sx2[bi] <= {rx_data[0], lo};
                        3'd5: sy2[bi] <= rx_data;
                        default: ;                     // score, unused
                    endcase
                    if (bk == 3'd6) begin
                        bk <= 3'd0;
                        bi <= bi + 3'd1;
                        if ({1'b0, bi} + 4'd1 == sn) pst <= P_SUM;
                    end else begin
                        bk <= bk + 3'd1;
                    end
                end
                default: begin                         // checksum: commit the whole set at once
                    if (rx_data == pxor) begin
                        for (k = 0; k < MAXB; k = k + 1) begin
                            bx1[k] <= sx1[k]; by1[k] <= sy1[k];
                            bx2[k] <= sx2[k]; by2[k] <= sy2[k];
                        end
                        nbox <= sn;
                        box_pkts <= box_pkts + 16'd1;
                        box_age <= 25'd0;
                    end
                    pst <= P_A5;
                end
            endcase
        end
    end

    // ---------------- HDMI: 720x480 @ 59.94 Hz (CEA-861 480p, 27 MHz) ----------------
    localparam H_ACTIVE = 720, H_FP = 16, H_SYNC = 62, H_TOTAL = 858;
    localparam V_ACTIVE = 480, V_FP = 9,  V_SYNC = 6,  V_TOTAL = 525;
    localparam IMG_X0 = 40;                     // 640-wide picture centred in 720

    reg [9:0]  hx = 10'd0, hy = 10'd0;
    reg [15:0] hdmi_frames = 16'd0;
    always @(posedge pclk) begin
        if (!rst_n) begin
            hx <= 10'd0;
            hy <= 10'd0;
        end else begin
            hx <= (hx == H_TOTAL - 1) ? 10'd0 : hx + 10'd1;
            if (hx == H_TOTAL - 1) hy <= (hy == V_TOTAL - 1) ? 10'd0 : hy + 10'd1;
            if (hx == 10'd0 && hy == 10'd0) hdmi_frames <= hdmi_frames + 16'd1;
        end
    end

    // stage 0: timing + framebuffer address
    wire       de_c = (hx < H_ACTIVE) && (hy < V_ACTIVE);
    wire       hs_c = ~((hx >= H_ACTIVE + H_FP) && (hx < H_ACTIVE + H_FP + H_SYNC));  // negative
    wire       vs_c = ~((hy >= V_ACTIVE + V_FP) && (hy < V_ACTIVE + V_FP + V_SYNC));
    wire       img_c = (hx >= IMG_X0) && (hx < IMG_X0 + 640) && (hy < V_ACTIVE);
    wire [9:0] ix = hx - IMG_X0;                 // 0..639 inside the picture
    wire [7:0] fx_r = ix[9:2];
    wire [6:0] fy_r = hy[8:2];
    assign disp_raddr = {fy_r, 7'd0} + {2'd0, fy_r, 5'd0} + {7'd0, fx_r};

    // stage 1: framebuffer data is ready (fb_q); test the boxes in camera pixels
    reg       s1_de = 1'b0, s1_hs = 1'b1, s1_vs = 1'b1, s1_img = 1'b0;
    reg [8:0] s1_cx = 9'd0;                      // camera x = (hx - 40) / 2
    reg [7:0] s1_cy = 8'd0;                      // camera y = hy / 2
    always @(posedge pclk) begin
        s1_de <= de_c; s1_hs <= hs_c; s1_vs <= vs_c; s1_img <= img_c;
        s1_cx <= ix[9:1];
        s1_cy <= hy[8:1];
    end

    reg hit;
    integer b;
    always @(*) begin
        hit = 1'b0;
        for (b = 0; b < MAXB; b = b + 1) begin
            if (b < nbox &&
                s1_cx >= bx1[b] && s1_cx <= bx2[b] && s1_cy >= by1[b] && s1_cy <= by2[b] &&
                (s1_cx <= bx1[b] + 9'd1 || s1_cx + 9'd1 >= bx2[b] ||
                 s1_cy <= by1[b] + 8'd1 || s1_cy + 8'd1 >= by2[b]))
                hit = 1'b1;
        end
    end

    // RGB332 -> RGB888
    wire [23:0] cam_rgb = {fb_q[7:5], fb_q[7:5], fb_q[7:6],
                           fb_q[4:2], fb_q[4:2], fb_q[4:3],
                           fb_q[1:0], fb_q[1:0], fb_q[1:0], fb_q[1:0]};

    // stage 2: pixel to the encoders
    reg de_r = 1'b0, hs_r = 1'b1, vs_r = 1'b1;
    reg [23:0] rgb_r = 24'd0;
    always @(posedge pclk) begin
        de_r <= s1_de;
        hs_r <= s1_hs;
        vs_r <= s1_vs;
        if (!s1_de || !s1_img) rgb_r <= 24'd0;
        else if (hit)          rgb_r <= 24'hFF2BD6;   // same magenta as the web page
        else                   rgb_r <= cam_rgb;
    end

    wire [9:0] sym_b, sym_g, sym_r;
    tmds_encoder enc_b (.clk(pclk), .d(rgb_r[7:0]),   .c({vs_r, hs_r}), .de(de_r), .q(sym_b));
    tmds_encoder enc_g (.clk(pclk), .d(rgb_r[15:8]),  .c(2'b00),        .de(de_r), .q(sym_g));
    tmds_encoder enc_r (.clk(pclk), .d(rgb_r[23:16]), .c(2'b00),        .de(de_r), .q(sym_r));

    wire [2:0] ser;
    wire [9:0] syms [0:2];
    assign syms[0] = sym_b;
    assign syms[1] = sym_g;
    assign syms[2] = sym_r;
    genvar ch;
    generate
        for (ch = 0; ch < 3; ch = ch + 1) begin : serialisers
            OSER10 ser10 (
                .Q(ser[ch]),
                .D0(syms[ch][0]), .D1(syms[ch][1]), .D2(syms[ch][2]), .D3(syms[ch][3]), .D4(syms[ch][4]),
                .D5(syms[ch][5]), .D6(syms[ch][6]), .D7(syms[ch][7]), .D8(syms[ch][8]), .D9(syms[ch][9]),
                .PCLK(pclk), .FCLK(clk_x5), .RESET(~rst_n)
            );
            defparam ser10.GSREN = "false";
            defparam ser10.LSREN = "true";
        end
    endgenerate

    // All four HDMI pairs are true LVDS pins on the GW1NS-4.
    TLVDS_OBUF tmds_buf [3:0] (
        .I({pclk, ser}),
        .O({tmds_clk_p, tmds_d_p}),
        .OB({tmds_clk_n, tmds_d_n})
    );

    // ---------------- status to the ESP32, 10 times a second ----------------
    localparam ST_LEN = 31;
    reg [21:0] st_tmr = 22'd0;
    reg        sending = 1'b0, tx_start = 1'b0;
    reg [4:0]  pidx = 5'd0;
    reg [7:0]  csum = 8'd0, tx_data = 8'd0;
    wire       tx_busy;

    reg [7:0] cur;
    always @(*) begin
        case (pidx)
            5'd0:  cur = 8'hA5;
            5'd1:  cur = 8'h5A;
            5'd2:  cur = 8'h03;
            5'd3:  cur = {4'd0, lock_s[1], vs_active, id_ok, init_done};
            5'd4:  cur = chip_id[15:8];
            5'd5:  cur = chip_id[7:0];
            5'd6:  cur = nacks;
            5'd7:  cur = bpl[7:0];
            5'd8:  cur = bpl[15:8];
            5'd9:  cur = lpf[7:0];
            5'd10: cur = lpf[15:8];
            5'd11: cur = line_period[7:0];
            5'd12: cur = line_period[15:8];
            5'd13: cur = frame_period[7:0];
            5'd14: cur = frame_period[15:8];
            5'd15: cur = frame_period[23:16];
            5'd16: cur = frame_period[31:24];
            5'd17: cur = data_xor_last;
            5'd18: cur = cam_frame;
            5'd19: cur = hdmi_frames[7:0];
            5'd20: cur = hdmi_frames[15:8];
            5'd21: cur = box_pkts[7:0];
            5'd22: cur = box_pkts[15:8];
            5'd23: cur = {6'd0, bist_errors == 16'd0, bist_done};
            5'd24: cur = bist_errors[7:0];
            5'd25: cur = bist_errors[15:8];
            5'd26: cur = {4'd0, nbox};
            5'd27: cur = bx1[0][7:0];
            5'd28: cur = {7'd0, bx1[0][8]};
            5'd29: cur = by1[0];
            default: cur = csum;
        endcase
    end

    always @(posedge pclk) begin
        tx_start <= 1'b0;
        if (!sending) begin
            st_tmr <= st_tmr + 22'd1;
            if (st_tmr == 22'd2_700_000) begin
                st_tmr <= 22'd0;
                pidx <= 5'd0;
                csum <= 8'd0;
                sending <= 1'b1;
            end
        end else if (!tx_busy && !tx_start) begin
            if (pidx == ST_LEN) begin
                sending <= 1'b0;
            end else begin
                tx_data <= cur;
                tx_start <= 1'b1;
                if (pidx >= 5'd2) csum <= csum ^ cur;
                pidx <= pidx + 5'd1;
            end
        end
    end

    uart_tx #(.CLKS_PER_BIT(6)) u_tx (    // 27 MHz / 6 = 4.5 Mbaud
        .clk(pclk), .data(tx_data), .start(tx_start), .tx(link_tx), .busy(tx_busy)
    );

    // LED: on while boxes are shown, otherwise toggles every 32 HDMI frames (~1 Hz)
    assign led = !rst_n ? 1'b1 : (nbox != 4'd0 ? 1'b0 : hdmi_frames[5]);
endmodule
