#include <inttypes.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "camera.h"
#include "esp_jpeg_enc.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#define JPG_MAX (256 * 1024)
#define CHUNK 384
static const char *TAG = "MUSE_JPEG";
static const char b64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

static void send_jpeg(const uint8_t *data, size_t size, uint32_t seq)
{
    uint32_t hash = 2166136261u;
    for (size_t i = 0; i < size; ++i) hash = (hash ^ data[i]) * 16777619u;
    printf("MUSE_JPEG_BEGIN %" PRIu32 " %u %08" PRIx32 "\n", seq, (unsigned)size, hash);
    char line[CHUNK * 4 / 3 + 1];
    for (size_t off = 0; off < size; off += CHUNK) {
        size_t len = size - off < CHUNK ? size - off : CHUNK;
        size_t j = 0;
        for (size_t i = 0; i < len; i += 3) {
            uint32_t n = (uint32_t)data[off+i] << 16;
            if (i+1 < len) n |= (uint32_t)data[off+i+1] << 8;
            if (i+2 < len) n |= data[off+i+2];
            line[j++] = b64[(n >> 18) & 63];
            line[j++] = b64[(n >> 12) & 63];
            line[j++] = i+1 < len ? b64[(n >> 6) & 63] : '=';
            line[j++] = i+2 < len ? b64[n & 63] : '=';
        }
        line[j] = '\0';
        printf("MUSE_DATA %s\n", line);
        fflush(stdout);
        vTaskDelay(1);
    }
    printf("MUSE_JPEG_END %" PRIu32 "\n", seq);
    fflush(stdout);
}

void app_main(void)
{
    uint8_t *raw = heap_caps_aligned_alloc(16, CAM_FRAME_BYTES, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    uint8_t *jpg = heap_caps_aligned_alloc(16, JPG_MAX, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!raw || !jpg) {
        ESP_LOGE(TAG, "Unable to allocate JPEG buffers");
        heap_caps_free(raw); heap_caps_free(jpg);
        return;
    }
    jpeg_enc_config_t cfg = DEFAULT_JPEG_ENC_CONFIG();
    cfg.width = CAM_W;
    cfg.height = CAM_H;
    cfg.src_type = JPEG_PIXEL_FORMAT_RGB565_BE;
    cfg.subsampling = JPEG_SUBSAMPLE_420;
    cfg.quality = 80;
    jpeg_enc_handle_t enc = NULL;
    if (jpeg_enc_open(&cfg, &enc) != JPEG_ERR_OK) {
        ESP_LOGE(TAG, "jpeg_enc_open failed");
        heap_caps_free(raw); heap_caps_free(jpg);
        return;
    }
    ESP_ERROR_CHECK(camera_start());
    ESP_LOGI(TAG, "JPEG test ready: %dx%d, quality=80", CAM_W, CAM_H);
    vTaskDelay(pdMS_TO_TICKS(3000));
    for (;;) {
        uint32_t seq = 0;
        const uint8_t *frame = camera_get_frame(&seq, 2000);
        if (!frame) {
            ESP_LOGW(TAG, "No frame available");
            vTaskDelay(pdMS_TO_TICKS(1000));
            continue;
        }
        memcpy(raw, frame, CAM_FRAME_BYTES);
        camera_release();
        int out_len = 0;
        int64_t start = esp_timer_get_time();
        jpeg_error_t err = jpeg_enc_process(enc, raw, CAM_FRAME_BYTES, jpg, JPG_MAX, &out_len);
        int64_t elapsed = esp_timer_get_time() - start;
        if (err == JPEG_ERR_OK && out_len >= 4 && out_len <= JPG_MAX &&
            jpg[0] == 0xff && jpg[1] == 0xd8 && jpg[out_len-2] == 0xff && jpg[out_len-1] == 0xd9) {
            ESP_LOGI(TAG, "JPEG seq=%" PRIu32 " raw=%u jpeg=%d encode=%.1f ms ratio=%.1fx", seq,
                     (unsigned)CAM_FRAME_BYTES, out_len, elapsed / 1000.0, (double)CAM_FRAME_BYTES / out_len);
            send_jpeg(jpg, out_len, seq);
        } else {
            ESP_LOGE(TAG, "JPEG encode failed or invalid markers: err=%d len=%d", (int)err, out_len);
        }
        vTaskDelay(pdMS_TO_TICKS(3000));
    }
}
