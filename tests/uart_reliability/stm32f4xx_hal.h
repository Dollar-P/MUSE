#ifndef TEST_HAL_H
#define TEST_HAL_H
#include <stdint.h>
#include <stddef.h>
typedef enum {HAL_OK, HAL_ERROR, HAL_BUSY, HAL_TIMEOUT} HAL_StatusTypeDef;
typedef struct {uint32_t RxState, ErrorCode;} UART_HandleTypeDef;
typedef struct {int dummy;} TIM_HandleTypeDef;
#define HAL_UART_STATE_READY 0x20U
#define __HAL_UART_CLEAR_OREFLAG(h) ((void)(h))
uint32_t HAL_GetTick(void);
HAL_StatusTypeDef HAL_UART_Receive_IT(UART_HandleTypeDef *,uint8_t *,uint16_t);
HAL_StatusTypeDef HAL_UART_Transmit(UART_HandleTypeDef *,uint8_t *,uint16_t,uint32_t);
#endif
