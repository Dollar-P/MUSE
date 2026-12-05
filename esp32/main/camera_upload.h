#pragma once
#include "esp_err.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
esp_err_t camera_upload_start(EventGroupHandle_t wifi_events, EventBits_t connected_bit);
