/**
  *
  * Copyright (c) 2023 STMicroelectronics.
  * All rights reserved.
  *
  * This software is licensed under terms that can be found in the LICENSE file
  * in the root directory of this software component.
  * If no LICENSE file comes with this software, it is provided AS-IS.
  *
  ******************************************************************************
  */

#include "vl53l1_platform.h"
#include "stm32f4xx_hal.h"
#include <stddef.h>
#include <stdint.h>

extern I2C_HandleTypeDef hi2c1;

#define VL53L1_I2C_TIMEOUT_MS 20U

/* dev is already the shifted I2C address (0x52 by default). */
int8_t VL53L1_WriteMulti(uint16_t dev, uint16_t index,
                         uint8_t *pdata, uint32_t count)
{
    if (pdata == NULL || count == 0U || count > UINT16_MAX)
        return -1;

    return (HAL_I2C_Mem_Write(&hi2c1, dev, index,
                             I2C_MEMADD_SIZE_16BIT, pdata,
                             (uint16_t)count, VL53L1_I2C_TIMEOUT_MS)
            == HAL_OK) ? 0 : -1;
}

int8_t VL53L1_ReadMulti(uint16_t dev, uint16_t index,
                        uint8_t *pdata, uint32_t count)
{
    if (pdata == NULL || count == 0U || count > UINT16_MAX)
        return -1;

    return (HAL_I2C_Mem_Read(&hi2c1, dev, index,
                            I2C_MEMADD_SIZE_16BIT, pdata,
                            (uint16_t)count, VL53L1_I2C_TIMEOUT_MS)
            == HAL_OK) ? 0 : -1;
}

int8_t VL53L1_WrByte(uint16_t dev, uint16_t index, uint8_t data)
{
    return VL53L1_WriteMulti(dev, index, &data, 1U);
}

int8_t VL53L1_WrWord(uint16_t dev, uint16_t index, uint16_t data)
{
    uint8_t buf[2] = {
        (uint8_t)(data >> 8), (uint8_t)data
    };
    return VL53L1_WriteMulti(dev, index, buf, 2U);
}

int8_t VL53L1_WrDWord(uint16_t dev, uint16_t index, uint32_t data)
{
    uint8_t buf[4] = {
        (uint8_t)(data >> 24), (uint8_t)(data >> 16),
        (uint8_t)(data >> 8), (uint8_t)data
    };
    return VL53L1_WriteMulti(dev, index, buf, 4U);
}

int8_t VL53L1_RdByte(uint16_t dev, uint16_t index, uint8_t *data)
{
    return VL53L1_ReadMulti(dev, index, data, 1U);
}

int8_t VL53L1_RdWord(uint16_t dev, uint16_t index, uint16_t *data)
{
    uint8_t buf[2];
    if (data == NULL)
        return -1;

    int8_t status = VL53L1_ReadMulti(dev, index, buf, 2U);
    if (status == 0)
        *data = ((uint16_t)buf[0] << 8) | (uint16_t)buf[1];
    return status;
}

int8_t VL53L1_RdDWord(uint16_t dev, uint16_t index, uint32_t *data)
{
    uint8_t buf[4];
    if (data == NULL)
        return -1;

    int8_t status = VL53L1_ReadMulti(dev, index, buf, 4U);
    if (status == 0)
        *data = ((uint32_t)buf[0] << 24) | ((uint32_t)buf[1] << 16) |
                ((uint32_t)buf[2] << 8) | (uint32_t)buf[3];
    return status;
}

int8_t VL53L1_WaitMs(uint16_t dev, int32_t wait_ms)
{
    (void)dev;
    if (wait_ms < 0)
        return -1;

    HAL_Delay((uint32_t)wait_ms);
    return 0;
}
