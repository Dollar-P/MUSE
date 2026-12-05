#include "muse_uart_test.h"
#include "main.h"
#include <string.h>

volatile uint32_t uart_test_sent = 0;
volatile uint32_t uart_test_ok = 0;
volatile uint32_t uart_test_fail = 0;

/* Standalone blocking diagnostic; never called in the production FSM loop. */
void Muse_UART_Test_Run(UART_HandleTypeDef *uart)
{
    uint8_t ping[] = "PING\n";
    uint8_t rx[5];
    for (;;) {
        /* Drop stale bytes and clear overrun before each request (F4 HAL). */
        __HAL_UART_CLEAR_OREFLAG(uart);
        memset(rx, 0, sizeof(rx));
        uart_test_sent++;
        HAL_GPIO_WritePin(STATUS_LED_GPIO_Port, STATUS_LED_Pin, GPIO_PIN_RESET);
        if (HAL_UART_Transmit(uart, ping, sizeof(ping) - 1U, 100U) == HAL_OK &&
            HAL_UART_Receive(uart, rx, sizeof(rx), 300U) == HAL_OK &&
            memcmp(rx, "PONG\n", sizeof(rx)) == 0) {
            uart_test_ok++;
            HAL_GPIO_WritePin(STATUS_LED_GPIO_Port, STATUS_LED_Pin, GPIO_PIN_SET);
        } else {
            uart_test_fail++;
        }
        HAL_Delay(500U);
        HAL_GPIO_WritePin(STATUS_LED_GPIO_Port, STATUS_LED_Pin, GPIO_PIN_RESET);
        HAL_Delay(500U);
    }
}
