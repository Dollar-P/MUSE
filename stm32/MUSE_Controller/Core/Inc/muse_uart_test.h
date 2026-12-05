#ifndef MUSE_UART_TEST_H
#define MUSE_UART_TEST_H
#include "stm32f4xx_hal.h"
extern volatile uint32_t uart_test_sent, uart_test_ok, uart_test_fail;
void Muse_UART_Test_Run(UART_HandleTypeDef *uart);
#endif
