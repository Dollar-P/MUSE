#ifndef MUSE_LINK_H
#define MUSE_LINK_H
#include "stm32f4xx_hal.h"
#include <stdbool.h>
HAL_StatusTypeDef Muse_LinkInit(UART_HandleTypeDef *uart);
bool Muse_LinkCapture(void);
void Muse_LinkUpdate(void);
#endif
