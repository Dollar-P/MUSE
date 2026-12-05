#pragma once
#include <stdbool.h>
#include <stddef.h>
#include "freertos/FreeRTOS.h"
void netpie_start(void);
bool netpie_wait_ready(TickType_t timeout);
bool netpie_publish_confirmed(const char *topic, const char *payload, int len);
bool netpie_wait_image_ack(const char *id, TickType_t timeout);
