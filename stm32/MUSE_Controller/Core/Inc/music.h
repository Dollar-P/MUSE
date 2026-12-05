#ifndef MUSIC_H
#define MUSIC_H

#include "stm32f4xx_hal.h"
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

typedef struct
{
    uint16_t frequency;
    uint32_t duration;
} Note;

HAL_StatusTypeDef Music_Init(TIM_HandleTypeDef *htim);

bool Music_Play(const Note *notes, size_t count);
void Music_Update(void);
void Music_Stop(void);
bool Music_IsPlaying(void);

void Music_SetSpeed(float speed);

#endif
