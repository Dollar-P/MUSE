#pragma once

#include <stdint.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/* OV3660 frames straight from the camera bus. The Tang Nano 4K configures the
   sensor and drives its clock; the ESP32-S3 taps the 8-bit DVP bus (11 wires)
   and DMAs every frame into PSRAM.

     Tang Nano header  1-17 1-19 1-20 1-18 1-16 1-23 3-39 3-40 | 3-41 3-43  3-42
     camera            D2   D3   D4   D5   D6   D7   D8   D9   | PCLK VSYNC HREF
     ESP32-S3 GPIO     4    5    6    7    8    9    10   11   | 12   13    14   */

#define CAM_W 320
#define CAM_H 240
#define CAM_FRAME_BYTES (CAM_W * CAM_H * 2) /* RGB565, big-endian (high byte first) */
#define CAM_PIN_COUNT 11

typedef struct {
    int gpio;
    const char *name;
    uint32_t toggles;      /* level changes seen during the check */
    uint16_t high_permille; /* share of samples that read high */
} cam_pin_report_t;

typedef struct {
    uint32_t frames;       /* complete frames received */
    uint32_t short_frames; /* frames that ended early (bad sync or wiring) */
    uint32_t restarts;     /* capture restarts after 3 s without frames */
    uint32_t last_size;
    float fps;
} camera_stats_t;

esp_err_t camera_start(void);

/* Samples the 11 bus pins for `ms` and counts level changes. Blocks for `ms`. */
void camera_check_pins(uint32_t ms, cam_pin_report_t out[CAM_PIN_COUNT]);

/* Newest complete frame (waits up to timeout_ms for one newer than the last call).
   The buffer stays valid until camera_release(); returns NULL on timeout. */
const uint8_t *camera_get_frame(uint32_t *seq, uint32_t timeout_ms);
void camera_release(void);

void camera_get_stats(camera_stats_t *out);

#ifdef __cplusplus
}
#endif
