#include "muse_uart_test.h"
#include <stdbool.h>
#include <stdint.h>
#include <string.h>
#include "driver/uart.h"
#include "esp_err.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#define MUSE_UART UART_NUM_1
static const char *TAG = "muse_uart_test";

void muse_uart_test_run(void)
{
    const uart_config_t cfg = {
        .baud_rate = 115200,
        .data_bits = UART_DATA_8_BITS,
        .parity = UART_PARITY_DISABLE,
        .stop_bits = UART_STOP_BITS_1,
        .flow_ctrl = UART_HW_FLOWCTRL_DISABLE,
        .source_clk = UART_SCLK_DEFAULT,
    };
    ESP_ERROR_CHECK(uart_param_config(MUSE_UART, &cfg));
    ESP_ERROR_CHECK(uart_set_pin(MUSE_UART, 17, 18,
                                UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE));
    ESP_ERROR_CHECK(uart_driver_install(MUSE_UART, 1024, 0, 0, NULL, 0));
    ESP_LOGI(TAG, "UART1 ready: TX=17 RX=18 115200 8N1; waiting for PING");
    char line[32];
    size_t len = 0;
    bool discard = false;
    for (;;) {
        uint8_t data[64];
        int n = uart_read_bytes(MUSE_UART, data, sizeof(data), pdMS_TO_TICKS(100));
        for (int i = 0; i < n; ++i) {
            uint8_t c = data[i];
            if (c == '\n') {
                if (!discard && len == 4 && memcmp(line, "PING", 4) == 0) {
                    int written = uart_write_bytes(MUSE_UART, "PONG\n", 5);
                    ESP_LOGI(TAG, "RX PING; TX PONG (%d bytes)", written);
                } else {
                    ESP_LOGW(TAG, "Ignored malformed line");
                }
                len = 0;
                discard = false;
            } else if (!discard) {
                if (len < sizeof(line)) line[len++] = (char)c;
                else discard = true;
            }
        }
    }
}
