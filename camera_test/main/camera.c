#include "camera.h"

#include <string.h>

#include "driver/gpio.h"
#include "esp_attr.h"
#include "esp_cam_ctlr.h"
#include "esp_cam_ctlr_dvp.h"
#include "esp_check.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "hal/cam_ll.h"
#include "soc/gpio_reg.h"
#include "soc/soc.h"

static const char *TAG = "camera";

static const int PIN_GPIO[CAM_PIN_COUNT] = {4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14};
static const char *const PIN_NAME[CAM_PIN_COUNT] = {"D2", "D3", "D4", "D5", "D6", "D7",
                                                     "D8", "D9", "PCLK", "VSYNC", "HREF"};

/* Triple buffering: DMA fills one buffer, `ready` is the newest complete frame,
   `reading` is held by the consumer. The ISR never touches ready/reading. */
#define NBUF 3
static uint8_t *s_buf[NBUF];
static int s_dma = -1, s_ready = -1, s_reading = -1;
static uint32_t s_seq;
static camera_stats_t s_stats;
static int64_t s_last_frame_us;
static uint32_t s_period_us; /* smoothed frame period; integer only, the FPU is off-limits in ISRs */
static esp_cam_ctlr_handle_t s_cam;

static void watchdog_task(void *arg);
static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;
static SemaphoreHandle_t s_frame_sem;

/* Called when a frame ends, *before* on_trans_finished reports that frame. The buffer
   DMA just filled (s_dma) is about to become `ready`, so the next one must be neither
   it nor the consumer's; the previous `ready` frame is about to be superseded and may be reused. */
static bool IRAM_ATTR on_get_new_trans(esp_cam_ctlr_handle_t h, esp_cam_ctlr_trans_t *trans, void *arg)
{
    portENTER_CRITICAL_ISR(&s_mux);
    int done = s_dma;
    for (int i = 0; i < NBUF; i++) {
        if (i != done && i != s_reading) {
            s_dma = i;
            if (s_ready == i) {
                s_ready = -1; /* invalidate before DMA reuses the buffer */
            }
            break;
        }
    }
    trans->buffer = s_buf[s_dma];
    trans->buflen = CAM_FRAME_BYTES;
    portEXIT_CRITICAL_ISR(&s_mux);
    return false;
}

static bool IRAM_ATTR on_trans_finished(esp_cam_ctlr_handle_t h, esp_cam_ctlr_trans_t *trans, void *arg)
{
    BaseType_t woken = pdFALSE;
    portENTER_CRITICAL_ISR(&s_mux);
    s_stats.last_size = trans->received_size;
    if (trans->received_size == CAM_FRAME_BYTES) {
        for (int i = 0; i < NBUF; i++) {
            if (s_buf[i] == trans->buffer) {
                s_ready = i;
            }
        }
        s_seq++;
        s_stats.frames++;
        int64_t now = esp_timer_get_time();
        if (s_last_frame_us) {
            uint32_t p = (uint32_t)(now - s_last_frame_us);
            s_period_us = s_period_us ? (s_period_us * 7 + p) / 8 : p;
        }
        s_last_frame_us = now;
    } else {
        s_stats.short_frames++;
    }
    portEXIT_CRITICAL_ISR(&s_mux);
    if (trans->received_size == CAM_FRAME_BYTES) {
        xSemaphoreGiveFromISR(s_frame_sem, &woken);
    }
    return woken == pdTRUE;
}

void camera_check_pins(uint32_t ms, cam_pin_report_t out[CAM_PIN_COUNT])
{
    uint32_t toggles[CAM_PIN_COUNT] = {0}, highs[CAM_PIN_COUNT] = {0}, samples = 0;
    uint32_t prev = REG_READ(GPIO_IN_REG);
    int64_t end = esp_timer_get_time() + (int64_t)ms * 1000;
    while (esp_timer_get_time() < end) {
        for (int k = 0; k < 256; k++) {
            uint32_t v = REG_READ(GPIO_IN_REG);
            uint32_t changed = v ^ prev;
            prev = v;
            samples++;
            for (int i = 0; i < CAM_PIN_COUNT; i++) {
                toggles[i] += (changed >> PIN_GPIO[i]) & 1;
                highs[i] += (v >> PIN_GPIO[i]) & 1;
            }
        }
    }
    for (int i = 0; i < CAM_PIN_COUNT; i++) {
        out[i] = (cam_pin_report_t){PIN_GPIO[i], PIN_NAME[i], toggles[i], (uint16_t)(highs[i] * 1000ULL / samples)};
    }
}

esp_err_t camera_start(void)
{
    s_frame_sem = xSemaphoreCreateBinary();
    ESP_RETURN_ON_FALSE(s_frame_sem, ESP_ERR_NO_MEM, TAG, "semaphore");

    /* The pins only ever become inputs, so the ESP32 can't fight the camera. */
    esp_cam_ctlr_dvp_pin_config_t pins = {
        .data_width = CAM_CTLR_DATA_WIDTH_8,
        .data_io = {4, 5, 6, 7, 8, 9, 10, 11},
        .pclk_io = 12,
        .vsync_io = 13,
        .de_io = 14,
        .xclk_io = GPIO_NUM_NC, /* the FPGA clocks the sensor */
    };
    esp_cam_ctlr_dvp_config_t cfg = {
        .ctlr_id = 0,
        .clk_src = CAM_CLK_SRC_DEFAULT,
        .h_res = CAM_W,
        .v_res = CAM_H,
        .input_data_color_type = CAM_CTLR_COLOR_RGB565,
        .cam_data_width = 8,
        .bk_buffer_dis = 1,
        .external_xtal = 1,
        .dma_burst_size = 64,
        .pin = &pins,
    };
    esp_cam_ctlr_handle_t cam;
    ESP_RETURN_ON_ERROR(esp_cam_new_dvp_ctlr(&cfg, &cam), TAG, "DVP controller");
    /* Jumper wires pick up crosstalk; VSYNC ends each frame, so filter out short glitches
       (the driver leaves this off; it takes effect at the next cam_update in start). */
    cam_ll_enable_vsync_filter(CAM_LL_GET_HW(0), true);
    cam_ll_set_vsync_filter_thres(CAM_LL_GET_HW(0), 7);

    for (int i = 0; i < NBUF; i++) {
        s_buf[i] = esp_cam_ctlr_alloc_buffer(cam, CAM_FRAME_BYTES, MALLOC_CAP_SPIRAM);
        ESP_RETURN_ON_FALSE(s_buf[i], ESP_ERR_NO_MEM, TAG, "frame buffer %d", i);
    }
    esp_cam_ctlr_evt_cbs_t cbs = {
        .on_get_new_trans = on_get_new_trans,
        .on_trans_finished = on_trans_finished,
    };
    ESP_RETURN_ON_ERROR(esp_cam_ctlr_register_event_callbacks(cam, &cbs, NULL), TAG, "callbacks");
    ESP_RETURN_ON_ERROR(esp_cam_ctlr_enable(cam), TAG, "enable");
    ESP_RETURN_ON_ERROR(esp_cam_ctlr_start(cam), TAG, "start");
    s_cam = cam;
    ESP_RETURN_ON_FALSE(xTaskCreate(watchdog_task, "cam_wdog", 3072, NULL, 2, NULL) == pdPASS, ESP_ERR_NO_MEM, TAG,
                        "watchdog task");
    ESP_LOGI(TAG, "DVP capture %dx%d RGB565 on GPIO4-14", CAM_W, CAM_H);
    return ESP_OK;
}

const uint8_t *camera_get_frame(uint32_t *seq, uint32_t timeout_ms)
{
    if (xSemaphoreTake(s_frame_sem, pdMS_TO_TICKS(timeout_ms)) != pdTRUE) {
        return NULL;
    }
    const uint8_t *frame = NULL;
    portENTER_CRITICAL(&s_mux);
    if (s_ready >= 0) {
        s_reading = s_ready;
        s_ready = -1;
        frame = s_buf[s_reading];
        *seq = s_seq;
    }
    portEXIT_CRITICAL(&s_mux);
    return frame;
}

void camera_release(void)
{
    portENTER_CRITICAL(&s_mux);
    s_reading = -1;
    portEXIT_CRITICAL(&s_mux);
}

void camera_get_stats(camera_stats_t *out)
{
    portENTER_CRITICAL(&s_mux);
    *out = s_stats;
    uint32_t period = s_period_us;
    int64_t last = s_last_frame_us;
    portEXIT_CRITICAL(&s_mux);
    bool stale = !last || esp_timer_get_time() - last > 2000000;
    out->fps = (period && !stale) ? 1e6f / (float)period : 0.0f;
}

/* If the camera wasn't running when capture started (or stopped for a while),
   restart the controller so it picks the stream up again. */
static void watchdog_task(void *arg)
{
    uint32_t last_frames = 0;
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(3000));
        camera_stats_t st;
        camera_get_stats(&st);
        if (st.frames == last_frames) {
            /* stop() also halts streaming and start() doesn't resume it; only enable() does */
            esp_cam_ctlr_stop(s_cam);
            esp_cam_ctlr_disable(s_cam);
            esp_cam_ctlr_enable(s_cam);
            esp_cam_ctlr_start(s_cam);
            portENTER_CRITICAL(&s_mux);
            s_stats.restarts++;
            portEXIT_CRITICAL(&s_mux);
        }
        last_frames = st.frames;
    }
}
