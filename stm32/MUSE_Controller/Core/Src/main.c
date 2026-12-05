/* USER CODE BEGIN Header */
/**
  ******************************************************************************
  * @file           : main.c
  * @brief          : Main program body
  ******************************************************************************
  * @attention
  *
  * Copyright (c) 2026 STMicroelectronics.
  * All rights reserved.
  *
  * This software is licensed under terms that can be found in the LICENSE file
  * in the root directory of this software component.
  * If no LICENSE file comes with this software, it is provided AS-IS.
  *
  ******************************************************************************
  */
/* USER CODE END Header */
/* Includes ------------------------------------------------------------------*/
#include "main.h"

/* Private includes ----------------------------------------------------------*/
/* USER CODE BEGIN Includes */
#include "music.h"
#include "muse_fsm.h"
#include "muse_link.h"
#include "VL53L1X_api.h"

/* USER CODE END Includes */

/* Private typedef -----------------------------------------------------------*/
/* USER CODE BEGIN PTD */

/* USER CODE END PTD */

/* Private define ------------------------------------------------------------*/
/* USER CODE BEGIN PD */

/* USER CODE END PD */

/* Private macro -------------------------------------------------------------*/
/* USER CODE BEGIN PM */

/* USER CODE END PM */

/* Private variables ---------------------------------------------------------*/
I2C_HandleTypeDef hi2c1;

TIM_HandleTypeDef htim3;

UART_HandleTypeDef huart1;
UART_HandleTypeDef huart2;

/* USER CODE BEGIN PV */
static const Note test_melody[] =
{
    {262, 400},   // C4
    {294, 400},   // D4
    {330, 400},   // E4
    {349, 400},   // F4
    {392, 400},   // G4
    {440, 400},   // A4
    {494, 400},   // B4
    {523, 800},   // C5
    {0,   500},   // Rest
    {262, 1000}   // C4
};

#define IR_DEBOUNCE_MS 50U

static GPIO_PinState ir_raw = GPIO_PIN_SET;
static GPIO_PinState ir_stable = GPIO_PIN_SET;

static uint32_t ir_change_time = 0;
static volatile uint32_t capture_count = 0;

/* Mock transport for Phase 5.7 only. No actual image or AI requests. */
#define MUSE_MOCK_TRANSPORT 0
#define MOCK_CAPTURE_MS 1000U
#define MOCK_GENERATION_MS 2000U
static volatile MuseState muse_state = MUSE_IDLE;
static volatile MuseError muse_last_error = MUSE_ERR_NONE;
/* Debug fault injection: 0 = normal, 1 = capture timeout, 2 = generation timeout. */
static volatile uint8_t mock_fault = 0;

static volatile uint8_t i2c_devices[128] = {0};
static volatile uint8_t i2c_device_count = 0;
static volatile uint8_t tof_found = 0;

#define TOF_ADDRESS 0x52
#define TOF_POLL_MS 10U

static volatile uint16_t tof_sensor_id = 0;
static volatile uint16_t tof_distance_mm = 0;
static volatile uint8_t tof_range_status = 255;
static volatile uint8_t tof_initialized = 0;
static volatile int8_t tof_error = 0;
static volatile uint32_t tof_sample_count = 0;

static uint32_t tof_last_poll = 0;

#define TEMPO_MIN_DISTANCE 50U
#define TEMPO_MAX_DISTANCE 450U
#define TEMPO_LOST_TIMEOUT 250U
#define TOF_EMA_ALPHA      0.2f

static volatile float tof_filtered_mm = 0.0f;
static volatile float tempo_speed = 1.0f;
static volatile uint8_t tof_hand_present = 0;

static uint32_t tempo_last_sample = 0;
static uint32_t tempo_last_valid = 0;

/* USER CODE END PV */

/* Private function prototypes -----------------------------------------------*/
void SystemClock_Config(void);
static void MX_GPIO_Init(void);
static void MX_USART2_UART_Init(void);
static void MX_TIM3_Init(void);
static void MX_I2C1_Init(void);
static void MX_USART1_UART_Init(void);
/* USER CODE BEGIN PFP */

static bool IR_Update(void);
static void Muse_MockUpdate(void);
static void Muse_LEDUpdate(void);
static void I2C_Scan(void);

static void ToF_Init(void);
static void ToF_Update(void);

static void Tempo_Update(void);

/* USER CODE END PFP */

/* Private user code ---------------------------------------------------------*/
/* USER CODE BEGIN 0 */

/* USER CODE END 0 */

/**
  * @brief  The application entry point.
  * @retval int
  */
int main(void)
{

  /* USER CODE BEGIN 1 */

  /* USER CODE END 1 */

  /* MCU Configuration--------------------------------------------------------*/

  /* Reset of all peripherals, Initializes the Flash interface and the Systick. */
  HAL_Init();

  /* USER CODE BEGIN Init */

  /* USER CODE END Init */

  /* Configure the system clock */
  SystemClock_Config();

  /* USER CODE BEGIN SysInit */

  /* USER CODE END SysInit */

  /* Initialize all configured peripherals */
  MX_GPIO_Init();
  MX_USART2_UART_Init();
  MX_TIM3_Init();
  MX_I2C1_Init();
  MX_USART1_UART_Init();
  /* USER CODE BEGIN 2 */

  if (Music_Init(&htim3) != HAL_OK)
  {
      Error_Handler();
  }

  HAL_Delay(100);

  ToF_Init();

  Muse_Init();
  if (Muse_LinkInit(&huart1) != HAL_OK) Error_Handler();
  /* Require a new falling edge, including when IR is held at boot. */
  ir_raw = HAL_GPIO_ReadPin(IR_SENSOR_GPIO_Port, IR_SENSOR_Pin);
  ir_stable = ir_raw;
  ir_change_time = HAL_GetTick();
  Muse_LEDUpdate();

  /* USER CODE END 2 */

  /* Infinite loop */
  /* USER CODE BEGIN WHILE */
  while (1)
  {
    /* USER CODE END WHILE */

    /* USER CODE BEGIN 3 */
    /* Always track IR edges, but discard them when the system is busy. */
    if (IR_Update() && Muse_RequestCapture())
    {
        capture_count++;
        if (!Muse_LinkCapture()) Muse_TransportFailed();
    }

    Muse_LinkUpdate();
    ToF_Update();
    Tempo_Update();

    /* Advance playback with the previous speed before applying a new one. */
    Muse_Update();
#if MUSE_MOCK_TRANSPORT
    Muse_MockUpdate();
#endif
    if (Muse_GetState() == MUSE_PLAYING)
        Music_SetSpeed(tempo_speed);

    muse_state = Muse_GetState();
    muse_last_error = Muse_GetLastError();
    Muse_LEDUpdate();
  }
  /* USER CODE END 3 */
}

/**
  * @brief System Clock Configuration
  * @retval None
  */
void SystemClock_Config(void)
{
  RCC_OscInitTypeDef RCC_OscInitStruct = {0};
  RCC_ClkInitTypeDef RCC_ClkInitStruct = {0};

  /** Configure the main internal regulator output voltage
  */
  __HAL_RCC_PWR_CLK_ENABLE();
  __HAL_PWR_VOLTAGESCALING_CONFIG(PWR_REGULATOR_VOLTAGE_SCALE1);

  /** Initializes the RCC Oscillators according to the specified parameters
  * in the RCC_OscInitTypeDef structure.
  */
  RCC_OscInitStruct.OscillatorType = RCC_OSCILLATORTYPE_HSI;
  RCC_OscInitStruct.HSIState = RCC_HSI_ON;
  RCC_OscInitStruct.HSICalibrationValue = RCC_HSICALIBRATION_DEFAULT;
  RCC_OscInitStruct.PLL.PLLState = RCC_PLL_ON;
  RCC_OscInitStruct.PLL.PLLSource = RCC_PLLSOURCE_HSI;
  RCC_OscInitStruct.PLL.PLLM = 16;
  RCC_OscInitStruct.PLL.PLLN = 336;
  RCC_OscInitStruct.PLL.PLLP = RCC_PLLP_DIV4;
  RCC_OscInitStruct.PLL.PLLQ = 4;
  if (HAL_RCC_OscConfig(&RCC_OscInitStruct) != HAL_OK)
  {
    Error_Handler();
  }

  /** Initializes the CPU, AHB and APB buses clocks
  */
  RCC_ClkInitStruct.ClockType = RCC_CLOCKTYPE_HCLK|RCC_CLOCKTYPE_SYSCLK
                              |RCC_CLOCKTYPE_PCLK1|RCC_CLOCKTYPE_PCLK2;
  RCC_ClkInitStruct.SYSCLKSource = RCC_SYSCLKSOURCE_PLLCLK;
  RCC_ClkInitStruct.AHBCLKDivider = RCC_SYSCLK_DIV1;
  RCC_ClkInitStruct.APB1CLKDivider = RCC_HCLK_DIV2;
  RCC_ClkInitStruct.APB2CLKDivider = RCC_HCLK_DIV1;

  if (HAL_RCC_ClockConfig(&RCC_ClkInitStruct, FLASH_LATENCY_2) != HAL_OK)
  {
    Error_Handler();
  }
}

/**
  * @brief I2C1 Initialization Function
  * @param None
  * @retval None
  */
static void MX_I2C1_Init(void)
{

  /* USER CODE BEGIN I2C1_Init 0 */

  /* USER CODE END I2C1_Init 0 */

  /* USER CODE BEGIN I2C1_Init 1 */

  /* USER CODE END I2C1_Init 1 */
  hi2c1.Instance = I2C1;
  hi2c1.Init.ClockSpeed = 100000;
  hi2c1.Init.DutyCycle = I2C_DUTYCYCLE_2;
  hi2c1.Init.OwnAddress1 = 0;
  hi2c1.Init.AddressingMode = I2C_ADDRESSINGMODE_7BIT;
  hi2c1.Init.DualAddressMode = I2C_DUALADDRESS_DISABLE;
  hi2c1.Init.OwnAddress2 = 0;
  hi2c1.Init.GeneralCallMode = I2C_GENERALCALL_DISABLE;
  hi2c1.Init.NoStretchMode = I2C_NOSTRETCH_DISABLE;
  if (HAL_I2C_Init(&hi2c1) != HAL_OK)
  {
    Error_Handler();
  }
  /* USER CODE BEGIN I2C1_Init 2 */

  /* USER CODE END I2C1_Init 2 */

}

/**
  * @brief TIM3 Initialization Function
  * @param None
  * @retval None
  */
static void MX_TIM3_Init(void)
{

  /* USER CODE BEGIN TIM3_Init 0 */

  /* USER CODE END TIM3_Init 0 */

  TIM_ClockConfigTypeDef sClockSourceConfig = {0};
  TIM_MasterConfigTypeDef sMasterConfig = {0};
  TIM_OC_InitTypeDef sConfigOC = {0};

  /* USER CODE BEGIN TIM3_Init 1 */

  /* USER CODE END TIM3_Init 1 */
  htim3.Instance = TIM3;
  htim3.Init.Prescaler = 83;
  htim3.Init.CounterMode = TIM_COUNTERMODE_UP;
  htim3.Init.Period = 499;
  htim3.Init.ClockDivision = TIM_CLOCKDIVISION_DIV1;
  htim3.Init.AutoReloadPreload = TIM_AUTORELOAD_PRELOAD_DISABLE;
  if (HAL_TIM_Base_Init(&htim3) != HAL_OK)
  {
    Error_Handler();
  }
  sClockSourceConfig.ClockSource = TIM_CLOCKSOURCE_INTERNAL;
  if (HAL_TIM_ConfigClockSource(&htim3, &sClockSourceConfig) != HAL_OK)
  {
    Error_Handler();
  }
  if (HAL_TIM_PWM_Init(&htim3) != HAL_OK)
  {
    Error_Handler();
  }
  sMasterConfig.MasterOutputTrigger = TIM_TRGO_RESET;
  sMasterConfig.MasterSlaveMode = TIM_MASTERSLAVEMODE_DISABLE;
  if (HAL_TIMEx_MasterConfigSynchronization(&htim3, &sMasterConfig) != HAL_OK)
  {
    Error_Handler();
  }
  sConfigOC.OCMode = TIM_OCMODE_PWM1;
  sConfigOC.Pulse = 0;
  sConfigOC.OCPolarity = TIM_OCPOLARITY_HIGH;
  sConfigOC.OCFastMode = TIM_OCFAST_DISABLE;
  if (HAL_TIM_PWM_ConfigChannel(&htim3, &sConfigOC, TIM_CHANNEL_1) != HAL_OK)
  {
    Error_Handler();
  }
  /* USER CODE BEGIN TIM3_Init 2 */

  /* USER CODE END TIM3_Init 2 */
  HAL_TIM_MspPostInit(&htim3);

}

/**
  * @brief USART1 Initialization Function
  * @param None
  * @retval None
  */
static void MX_USART1_UART_Init(void)
{

  /* USER CODE BEGIN USART1_Init 0 */

  /* USER CODE END USART1_Init 0 */

  /* USER CODE BEGIN USART1_Init 1 */

  /* USER CODE END USART1_Init 1 */
  huart1.Instance = USART1;
  huart1.Init.BaudRate = 115200;
  huart1.Init.WordLength = UART_WORDLENGTH_8B;
  huart1.Init.StopBits = UART_STOPBITS_1;
  huart1.Init.Parity = UART_PARITY_NONE;
  huart1.Init.Mode = UART_MODE_TX_RX;
  huart1.Init.HwFlowCtl = UART_HWCONTROL_NONE;
  huart1.Init.OverSampling = UART_OVERSAMPLING_16;
  if (HAL_UART_Init(&huart1) != HAL_OK)
  {
    Error_Handler();
  }
  /* USER CODE BEGIN USART1_Init 2 */

  /* USER CODE END USART1_Init 2 */

}

/**
  * @brief USART2 Initialization Function
  * @param None
  * @retval None
  */
static void MX_USART2_UART_Init(void)
{

  /* USER CODE BEGIN USART2_Init 0 */

  /* USER CODE END USART2_Init 0 */

  /* USER CODE BEGIN USART2_Init 1 */

  /* USER CODE END USART2_Init 1 */
  huart2.Instance = USART2;
  huart2.Init.BaudRate = 115200;
  huart2.Init.WordLength = UART_WORDLENGTH_8B;
  huart2.Init.StopBits = UART_STOPBITS_1;
  huart2.Init.Parity = UART_PARITY_NONE;
  huart2.Init.Mode = UART_MODE_TX_RX;
  huart2.Init.HwFlowCtl = UART_HWCONTROL_NONE;
  huart2.Init.OverSampling = UART_OVERSAMPLING_16;
  if (HAL_UART_Init(&huart2) != HAL_OK)
  {
    Error_Handler();
  }
  /* USER CODE BEGIN USART2_Init 2 */

  /* USER CODE END USART2_Init 2 */

}

/**
  * @brief GPIO Initialization Function
  * @param None
  * @retval None
  */
static void MX_GPIO_Init(void)
{
  GPIO_InitTypeDef GPIO_InitStruct = {0};
  /* USER CODE BEGIN MX_GPIO_Init_1 */

  /* USER CODE END MX_GPIO_Init_1 */

  /* GPIO Ports Clock Enable */
  __HAL_RCC_GPIOC_CLK_ENABLE();
  __HAL_RCC_GPIOH_CLK_ENABLE();
  __HAL_RCC_GPIOA_CLK_ENABLE();
  __HAL_RCC_GPIOB_CLK_ENABLE();

  /*Configure GPIO pin Output Level */
  HAL_GPIO_WritePin(STATUS_LED_GPIO_Port, STATUS_LED_Pin, GPIO_PIN_RESET);

  /*Configure GPIO pin : B1_Pin */
  GPIO_InitStruct.Pin = B1_Pin;
  GPIO_InitStruct.Mode = GPIO_MODE_IT_FALLING;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  HAL_GPIO_Init(B1_GPIO_Port, &GPIO_InitStruct);

  /*Configure GPIO pin : STATUS_LED_Pin */
  GPIO_InitStruct.Pin = STATUS_LED_Pin;
  GPIO_InitStruct.Mode = GPIO_MODE_OUTPUT_PP;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_LOW;
  HAL_GPIO_Init(STATUS_LED_GPIO_Port, &GPIO_InitStruct);

  /*Configure GPIO pin : IR_SENSOR_Pin */
  GPIO_InitStruct.Pin = IR_SENSOR_Pin;
  GPIO_InitStruct.Mode = GPIO_MODE_INPUT;
  GPIO_InitStruct.Pull = GPIO_PULLUP;
  HAL_GPIO_Init(IR_SENSOR_GPIO_Port, &GPIO_InitStruct);

  /* USER CODE BEGIN MX_GPIO_Init_2 */

  /* USER CODE END MX_GPIO_Init_2 */
}

/* USER CODE BEGIN 4 */

static bool IR_Update(void)
{
    uint32_t now = HAL_GetTick();

    GPIO_PinState reading = HAL_GPIO_ReadPin(
        IR_SENSOR_GPIO_Port,
        IR_SENSOR_Pin
    );

    if (reading != ir_raw)
    {
        ir_raw = reading;
        ir_change_time = now;
    }

    if ((uint32_t)(now - ir_change_time) >= IR_DEBOUNCE_MS)
    {
        if (ir_raw != ir_stable)
        {
            ir_stable = ir_raw;

            if (ir_stable == GPIO_PIN_RESET)
            {
                return true;
            }
        }
    }
    return false;
}

static void I2C_Scan(void)
{
    i2c_device_count = 0;
    tof_found = 0;

    for (uint16_t addr = 0x08; addr <= 0x77; addr++)
    {
        HAL_StatusTypeDef status = HAL_I2C_IsDeviceReady(
            &hi2c1,
            addr << 1,
            2,
            10
        );

        if (status == HAL_OK)
        {
            i2c_devices[i2c_device_count++] = addr;

            if (addr == 0x29)
            {
                tof_found = 1;
            }
        }
    }
}

static void ToF_Init(void)
{
    uint8_t boot_state = 0;
    uint16_t sensor_id = 0;
    uint32_t start = HAL_GetTick();

    tof_initialized = 0;

    // Wait for sensor boot
    while (boot_state == 0)
    {
        tof_error = VL53L1X_BootState(
            TOF_ADDRESS, &boot_state
        );

        if (tof_error != 0)
            return;

        if (HAL_GetTick() - start >= 1000U)
        {
            tof_error = -1;
            return;
        }

        HAL_Delay(2);
    }

    // Read sensor ID
    tof_error = VL53L1X_GetSensorId(
        TOF_ADDRESS, &sensor_id
    );

    if (tof_error != 0)
        return;

    tof_sensor_id = sensor_id;

    if (sensor_id != 0xEACC)
    {
        tof_error = -2;
        return;
    }

    // Initialize sensor
    tof_error = VL53L1X_SensorInit(TOF_ADDRESS);
    if (tof_error != 0)
        return;

    // Short distance mode
    tof_error = VL53L1X_SetDistanceMode(
        TOF_ADDRESS, 1
    );
    if (tof_error != 0)
        return;

    // Measurement timing budget
    tof_error = VL53L1X_SetTimingBudgetInMs(
        TOF_ADDRESS, 20
    );
    if (tof_error != 0)
        return;

    // Measurement interval
    tof_error = VL53L1X_SetInterMeasurementInMs(
        TOF_ADDRESS, 30
    );
    if (tof_error != 0)
        return;

    // Start continuous ranging
    tof_error = VL53L1X_StartRanging(
        TOF_ADDRESS
    );
    if (tof_error != 0)
        return;

    tof_initialized = 1;
}

static void ToF_Update(void)
{
    if (!tof_initialized)
        return;

    uint32_t now = HAL_GetTick();

    if (now - tof_last_poll < TOF_POLL_MS)
        return;

    tof_last_poll = now;

    uint8_t ready = 0;
    uint8_t range_status = 255;
    uint16_t distance = 0;

    // Check if measurement is ready
    tof_error = VL53L1X_CheckForDataReady(
        TOF_ADDRESS, &ready
    );

    if (tof_error != 0 || ready == 0)
        return;

    // Read distance
    tof_error = VL53L1X_GetDistance(
        TOF_ADDRESS, &distance
    );

    if (tof_error != 0)
        return;

    // Check measurement validity
    tof_error = VL53L1X_GetRangeStatus(
        TOF_ADDRESS, &range_status
    );

    if (tof_error != 0)
        return;

    // Prepare for next measurement
    tof_error = VL53L1X_ClearInterrupt(
        TOF_ADDRESS
    );

    if (tof_error != 0)
        return;

    tof_range_status = range_status;
    tof_distance_mm = distance;
    tof_sample_count++;
}

static void Tempo_Update(void)
{
    uint32_t now = HAL_GetTick();

    // Return to normal speed if hand is lost
    if (tof_hand_present &&
        (now - tempo_last_valid >= TEMPO_LOST_TIMEOUT))
    {
        tof_hand_present = 0;
        tempo_speed = 1.0f;
    }

    // Process each new measurement only once
    if (tof_sample_count == tempo_last_sample)
        return;

    tempo_last_sample = tof_sample_count;

    // Reject invalid measurements
    if (tof_range_status != 0)
        return;

    uint16_t distance = tof_distance_mm;

    // Reject measurements outside control zone
    if (distance < TEMPO_MIN_DISTANCE ||
        distance > TEMPO_MAX_DISTANCE)
        return;

    tempo_last_valid = now;

    // Exponential Moving Average
    if (!tof_hand_present)
    {
        tof_filtered_mm = (float)distance;
        tof_hand_present = 1;
    }
    else
    {
        tof_filtered_mm =
            TOF_EMA_ALPHA * distance +
            (1.0f - TOF_EMA_ALPHA) * tof_filtered_mm;
    }

    // Distance-to-tempo mapping
    if (tof_filtered_mm <= 250.0f)
    {
        tempo_speed =
            2.0f - (tof_filtered_mm - 50.0f) / 200.0f;
    }
    else
    {
        tempo_speed =
            1.0f - (tof_filtered_mm - 250.0f) / 400.0f;
    }
}


static void Muse_MockUpdate(void)
{
    uint32_t elapsed = Muse_StateElapsed();
    if (Muse_GetState() == MUSE_CAPTURING &&
        mock_fault != 1U && elapsed >= MOCK_CAPTURE_MS)
    {
        Muse_ImageUploaded();
    }
    else if (Muse_GetState() == MUSE_GENERATING &&
             mock_fault != 2U && elapsed >= MOCK_GENERATION_MS)
    {
        Muse_MelodyReceived(test_melody,
            sizeof(test_melody) / sizeof(test_melody[0]));
    }
}

static void Muse_LEDUpdate(void)
{
    uint32_t elapsed = Muse_StateElapsed();
    GPIO_PinState led = GPIO_PIN_RESET;
    switch (Muse_GetState())
    {
    case MUSE_IDLE: break;
    case MUSE_CAPTURING:
        led = ((elapsed / 125U) % 2U == 0U) ? GPIO_PIN_SET : GPIO_PIN_RESET;
        break;
    case MUSE_GENERATING:
        led = ((elapsed / 400U) % 2U == 0U) ? GPIO_PIN_SET : GPIO_PIN_RESET;
        break;
    case MUSE_PLAYING: led = GPIO_PIN_SET; break;
    case MUSE_ERROR:
        led = ((elapsed / 80U) % 2U == 0U) ? GPIO_PIN_SET : GPIO_PIN_RESET;
        break;
    }
    HAL_GPIO_WritePin(STATUS_LED_GPIO_Port, STATUS_LED_Pin, led);
}

/* USER CODE END 4 */

/**
  * @brief  This function is executed in case of error occurrence.
  * @retval None
  */
void Error_Handler(void)
{
  /* USER CODE BEGIN Error_Handler_Debug */
  /* User can add his own implementation to report the HAL error return state */
  __disable_irq();
  while (1)
  {
  }
  /* USER CODE END Error_Handler_Debug */
}
#ifdef USE_FULL_ASSERT
/**
  * @brief  Reports the name of the source file and the source line number
  *         where the assert_param error has occurred.
  * @param  file: pointer to the source file name
  * @param  line: assert_param error line source number
  * @retval None
  */
void assert_failed(uint8_t *file, uint32_t line)
{
  /* USER CODE BEGIN 6 */
  /* User can add his own implementation to report the file name and line number,
     ex: printf("Wrong parameters value: file %s on line %d\r\n", file, line) */
  /* USER CODE END 6 */
}
#endif /* USE_FULL_ASSERT */
