#include "camera_upload.h"
#include "camera.h"
#include "esp_jpeg_enc.h"
#include "esp_heap_caps.h"
#include "netpie.h"
#include "esp_random.h"
#include "mbedtls/base64.h"
#include <stdio.h>
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/task.h"
#include <inttypes.h>
#include <stdint.h>
#include <string.h>

#define CHUNK_TOPIC "@msg/muse/image/chunk"
#define CHUNK_SIZE 1024
#define TEST_ATTEMPTS 3
#define JPG_MAX (256 * 1024)
#define UPLOAD_INTERVAL_MS 10000
static const char *TAG = "MUSE_UPLOAD";
static EventGroupHandle_t s_wifi_events;
static EventBits_t s_connected_bit;

static uint32_t fnv1a(const uint8_t *data, size_t len)
{
    uint32_t hash = 2166136261u;
    for (size_t i = 0; i < len; ++i) hash = (hash ^ data[i]) * 16777619u;
    return hash;
}

static bool upload_jpeg(const uint8_t *jpg, int length, const char *id)
{
    char b64[4 * ((CHUNK_SIZE + 2) / 3) + 1];
    char payload[1700];
    int total = (length + CHUNK_SIZE - 1) / CHUNK_SIZE;
    uint32_t hash = fnv1a(jpg, length);
    for (int i = 0; i < total; ++i) {
        int offset = i * CHUNK_SIZE;
        int n = length - offset;
        if (n > CHUNK_SIZE) n = CHUNK_SIZE;
        size_t out = 0;
        if (mbedtls_base64_encode((unsigned char *)b64, sizeof(b64), &out, jpg + offset, n) != 0) return false;
        b64[out] = 0;
        int written = snprintf(payload, sizeof(payload),
            "{\"image_id\":\"%s\",\"chunk_index\":%d,\"total_chunks\":%d,\"size\":%d,\"fnv1a\":\"%08" PRIx32 "\",\"data\":\"%s\"}",
            id, i, total, length, hash, b64);
        if (written < 0 || written >= sizeof(payload)) return false;
        if (!netpie_publish_confirmed(CHUNK_TOPIC, payload, written)) return false;
        ESP_LOGI(TAG, "CHUNK_ACK id=%s %d/%d", id, i+1, total);
    }
    return netpie_wait_image_ack(id, pdMS_TO_TICKS(15000));
}

static void upload_task(void *arg)
{
    uint8_t *raw = NULL, *jpg = NULL;
    jpeg_enc_handle_t enc = NULL;
    xEventGroupWaitBits(s_wifi_events, s_connected_bit, pdFALSE, pdTRUE, portMAX_DELAY);
    ESP_LOGI(TAG, "Wi-Fi ready; PSRAM free=%u bytes", (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
    raw = heap_caps_aligned_alloc(16, CAM_FRAME_BYTES, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    jpg = heap_caps_aligned_alloc(16, JPG_MAX, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!raw || !jpg) {
        ESP_LOGE(TAG, "Cannot allocate camera buffers; check PSRAM configuration");
        goto failed;
    }
    jpeg_enc_config_t cfg = DEFAULT_JPEG_ENC_CONFIG();
    cfg.width = CAM_W;
    cfg.height = CAM_H;
    cfg.src_type = JPEG_PIXEL_FORMAT_RGB565_BE;
    cfg.subsampling = JPEG_SUBSAMPLE_420;
    cfg.quality = 80;
    if (jpeg_enc_open(&cfg, &enc) != JPEG_ERR_OK) {
        ESP_LOGE(TAG, "jpeg_enc_open failed");
        goto failed;
    }
    esp_err_t camera_err = camera_start();
    if (camera_err != ESP_OK) {
        ESP_LOGE(TAG, "camera_start failed: %s", esp_err_to_name(camera_err));
        goto failed;
    }
    ESP_LOGI(TAG, "Camera ready; MQTT destination: %s", CHUNK_TOPIC);
    uint32_t boot_nonce = esp_random();
    vTaskDelay(pdMS_TO_TICKS(1000));
    for (unsigned attempt = 0; attempt < TEST_ATTEMPTS; ++attempt) {
        xEventGroupWaitBits(s_wifi_events, s_connected_bit, pdFALSE, pdTRUE, portMAX_DELAY);
        if (!netpie_wait_ready(pdMS_TO_TICKS(20000))) {
            ESP_LOGW(TAG, "MQTT not ready");
            continue;
        }
        uint32_t seq = 0;
        const uint8_t *frame = camera_get_frame(&seq, 2000);
        if (!frame) {
            ESP_LOGW(TAG, "No frame; retrying");
            vTaskDelay(pdMS_TO_TICKS(1000));
            continue;
        }
        memcpy(raw, frame, CAM_FRAME_BYTES);
        camera_release();
        int length = 0;
        int64_t start = esp_timer_get_time();
        jpeg_error_t jpeg_err = jpeg_enc_process(enc, raw, CAM_FRAME_BYTES, jpg, JPG_MAX, &length);
        if (jpeg_err != JPEG_ERR_OK || length < 4 || length > JPG_MAX ||
            jpg[0] != 0xff || jpg[1] != 0xd8 || jpg[length-2] != 0xff || jpg[length-1] != 0xd9) {
            ESP_LOGE(TAG, "JPEG encode failed: err=%d len=%d", (int)jpeg_err, length);
            vTaskDelay(pdMS_TO_TICKS(1000));
            continue;
        }
        ESP_LOGI(TAG, "JPEG seq=%" PRIu32 " bytes=%d encode=%.1f ms", seq, length, (esp_timer_get_time()-start)/1000.0);
        if ((xEventGroupGetBits(s_wifi_events) & s_connected_bit) == s_connected_bit) {
            char id[17];
            snprintf(id, sizeof(id), "%08" PRIx32 "%08" PRIx32, boot_nonce, seq);
            start = esp_timer_get_time();
            if (upload_jpeg(jpg, length, id)) {
                ESP_LOGI(TAG, "UPLOAD_OK id=%s bytes=%d upload=%.1f ms (backend ACK)", id, length, (esp_timer_get_time()-start)/1000.0);
            } else {
                ESP_LOGW(TAG, "UPLOAD_FAILED id=%s (chunk or backend ACK timeout)", id);
            }
        }
        vTaskDelay(pdMS_TO_TICKS(UPLOAD_INTERVAL_MS));
    }
    ESP_LOGI(TAG, "Test attempts complete; reset to capture again");
failed:
    if (enc) jpeg_enc_close(enc);
    heap_caps_free(raw);
    heap_caps_free(jpg);
    vTaskDelete(NULL);
}

esp_err_t camera_upload_start(EventGroupHandle_t wifi_events, EventBits_t connected_bit)
{
    if (!wifi_events || !connected_bit) return ESP_ERR_INVALID_ARG;
    s_wifi_events = wifi_events;
    s_connected_bit = connected_bit;
    return xTaskCreate(upload_task, "camera_upload", 8192, NULL, 4, NULL) == pdPASS ? ESP_OK : ESP_ERR_NO_MEM;
}
