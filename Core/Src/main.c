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
#include <stdio.h>
#include <string.h>
#include <stdbool.h>
/* USER CODE END Includes */

/* Private typedef -----------------------------------------------------------*/
/* USER CODE BEGIN PTD */

/* USER CODE END PTD */

/* Private define ------------------------------------------------------------*/
/* USER CODE BEGIN PD */
#define OLED_I2C_ADDR           (0x3CU << 1)
#define BMP280_I2C_ADDR_LOW     (0x76U << 1)
#define BMP280_I2C_ADDR_HIGH    (0x77U << 1)

#define OLED_WIDTH              128U
#define OLED_HEIGHT             64U
/* Если дисплей 1.3" на SH1106 — замените 0x00U на 0x02U */
#define OLED_COL_OFFSET         0x00U
#define WEATHER_UPDATE_MS       2500U
/* USER CODE END PD */

/* Private macro -------------------------------------------------------------*/
/* USER CODE BEGIN PM */

/* USER CODE END PM */

/* Private variables ---------------------------------------------------------*/
I2C_HandleTypeDef hi2c1;
I2C_HandleTypeDef hi2c2;

/* USER CODE BEGIN PV */
typedef struct {
    uint16_t dig_T1; int16_t dig_T2; int16_t dig_T3;
    uint16_t dig_P1; int16_t dig_P2; int16_t dig_P3; int16_t dig_P4;
    int16_t  dig_P5; int16_t dig_P6; int16_t dig_P7; int16_t dig_P8; int16_t dig_P9;
} BMP280_Calib_t;

static uint8_t        oled_buf[OLED_WIDTH * (OLED_HEIGHT / 8U)];
static uint16_t       bmp_addr    = 0U;
static uint8_t        bmp_chip_id = 0U;
static int32_t        bmp_t_fine  = 0;
static BMP280_Calib_t bmp_calib;
/* USER CODE END PV */

/* Private function prototypes -----------------------------------------------*/
void SystemClock_Config(void);
static void MX_GPIO_Init(void);
static void MX_I2C1_Init(void);
static void MX_I2C2_Init(void);
/* USER CODE BEGIN PFP */

/* USER CODE END PFP */

/* Private user code ---------------------------------------------------------*/
/* USER CODE BEGIN 0 */
static void fmt_fixed1(char *buf, size_t size, float val)
{
    int32_t scaled = (int32_t)(val >= 0.0f ? (val * 10.0f + 0.5f) : (val * 10.0f - 0.5f));
    const char *sign = (scaled < 0) ? "-" : "";
    if (scaled < 0) scaled = -scaled;
    snprintf(buf, size, "%s%ld.%ld", sign, (long)(scaled / 10), (long)(scaled % 10));
}

/* ---------- OLED SSD1306 / SH1106 (I2C1: PB6 SCL, PB7 SDA) ---------- */
static HAL_StatusTypeDef OLED_Cmd(uint8_t cmd)
{
    return HAL_I2C_Mem_Write(&hi2c1, OLED_I2C_ADDR, 0x00U,
                             I2C_MEMADD_SIZE_8BIT, &cmd, 1U, 100U);
}

static void OLED_Clear(void)
{
    memset(oled_buf, 0, sizeof(oled_buf));
}

static void OLED_SetPixel(uint8_t x, uint8_t y, uint8_t on)
{
    if (x >= OLED_WIDTH || y >= OLED_HEIGHT) return;
    uint16_t idx = x + (y / 8U) * OLED_WIDTH;
    uint8_t  bit = (uint8_t)(1U << (y & 7U));
    if (on) oled_buf[idx] |= bit;
    else    oled_buf[idx] &= (uint8_t)(~bit);
}

static void OLED_DrawHLine(uint8_t x, uint8_t y, uint8_t len)
{
    for (uint8_t i = 0U; i < len; i++) {
        OLED_SetPixel((uint8_t)(x + i), y, 1U);
    }
}

static HAL_StatusTypeDef OLED_Update(void)
{
    for (uint8_t page = 0U; page < 8U; page++) {
        if (OLED_Cmd((uint8_t)(0xB0U + page)) != HAL_OK) return HAL_ERROR;
        if (OLED_Cmd(OLED_COL_OFFSET) != HAL_OK)         return HAL_ERROR;
        if (OLED_Cmd(0x10U) != HAL_OK)                   return HAL_ERROR;
        if (HAL_I2C_Mem_Write(&hi2c1, OLED_I2C_ADDR, 0x40U,
                              I2C_MEMADD_SIZE_8BIT,
                              &oled_buf[page * OLED_WIDTH],
                              OLED_WIDTH, 100U) != HAL_OK) {
            return HAL_ERROR;
        }
    }
    return HAL_OK;
}

static bool OLED_Init(void)
{
    HAL_Delay(50U);
    if (HAL_I2C_IsDeviceReady(&hi2c1, OLED_I2C_ADDR, 2U, 100U) != HAL_OK) {
        return false;
    }
    static const uint8_t cfg[] = {
        0xAEU, 0x20U, 0x02U, 0xC8U, 0xA1U, 0xA8U, 0x3FU, 0xD3U,
        0x00U, 0x40U, 0x81U, 0xCFU, 0xA4U, 0xA6U, 0xD5U, 0x80U,
        0xD9U, 0xF1U, 0xDAU, 0x12U, 0xDBU, 0x40U, 0x8DU, 0x14U, 0xAFU
    };
    for (uint32_t i = 0U; i < sizeof(cfg); i++) {
        if (OLED_Cmd(cfg[i]) != HAL_OK) return false;
    }
    OLED_Clear();
    return (OLED_Update() == HAL_OK);
}

static void OLED_GetGlyph(char c, uint8_t g[5])
{
    if (c >= 'a' && c <= 'z') c = (char)(c - 'a' + 'A');
    static const struct { char ch; uint8_t col[5]; } tbl[] = {
        {' ', {0x00,0x00,0x00,0x00,0x00}}, {':', {0x00,0x24,0x00,0x00,0x00}},
        {'.', {0x00,0x40,0x00,0x00,0x00}}, {'-', {0x08,0x08,0x08,0x08,0x00}},
        {'%', {0x62,0x64,0x08,0x13,0x23}}, {'/', {0x40,0x20,0x10,0x08,0x04}},
        {'!', {0x00,0x00,0x5F,0x00,0x00}},
        {'0', {0x3E,0x45,0x49,0x51,0x3E}}, {'1', {0x00,0x42,0x7F,0x40,0x00}},
        {'2', {0x62,0x51,0x49,0x49,0x46}}, {'3', {0x22,0x41,0x49,0x49,0x36}},
        {'4', {0x18,0x14,0x12,0x7F,0x10}}, {'5', {0x2F,0x49,0x49,0x49,0x31}},
        {'6', {0x3E,0x49,0x49,0x49,0x32}}, {'7', {0x01,0x71,0x09,0x05,0x03}},
        {'8', {0x36,0x49,0x49,0x49,0x36}}, {'9', {0x26,0x49,0x49,0x49,0x3E}},
        {'A', {0x7E,0x11,0x11,0x11,0x7E}}, {'B', {0x7F,0x49,0x49,0x49,0x36}},
        {'C', {0x3E,0x41,0x41,0x41,0x22}}, {'D', {0x7F,0x41,0x41,0x22,0x1C}},
        {'E', {0x7F,0x49,0x49,0x49,0x41}}, {'F', {0x7F,0x09,0x09,0x09,0x01}},
        {'G', {0x3E,0x41,0x49,0x49,0x3A}}, {'H', {0x7F,0x08,0x08,0x08,0x7F}},
        {'I', {0x00,0x41,0x7F,0x41,0x00}}, {'K', {0x7F,0x08,0x14,0x22,0x41}},
        {'L', {0x7F,0x40,0x40,0x40,0x40}}, {'M', {0x7F,0x02,0x0C,0x02,0x7F}},
        {'N', {0x7F,0x04,0x08,0x10,0x7F}}, {'O', {0x3E,0x41,0x41,0x41,0x3E}},
        {'P', {0x7F,0x09,0x09,0x09,0x06}}, {'R', {0x7F,0x09,0x19,0x29,0x46}},
        {'S', {0x26,0x49,0x49,0x49,0x32}}, {'T', {0x01,0x01,0x7F,0x01,0x01}},
        {'U', {0x3F,0x40,0x40,0x40,0x3F}}, {'V', {0x1F,0x20,0x40,0x20,0x1F}},
        {'W', {0x3F,0x40,0x38,0x40,0x3F}}, {'X', {0x63,0x14,0x08,0x14,0x63}},
        {'Y', {0x07,0x08,0x70,0x08,0x07}}, {'Z', {0x61,0x51,0x49,0x45,0x43}}
    };
    for (uint32_t i = 0U; i < (sizeof(tbl) / sizeof(tbl[0])); i++) {
        if (tbl[i].ch == c) {
            memcpy(g, tbl[i].col, 5U);
            return;
        }
    }
    memset(g, 0, 5U);
}

static void OLED_DrawString(uint8_t x, uint8_t y, const char *s)
{
    uint8_t cx = x;
    uint8_t g[5];
    while (*s != '\0' && (cx + 6U) <= OLED_WIDTH) {
        OLED_GetGlyph(*s++, g);
        for (uint8_t col = 0U; col < 5U; col++) {
            for (uint8_t row = 0U; row < 7U; row++) {
                OLED_SetPixel((uint8_t)(cx + col), (uint8_t)(y + row),
                              (g[col] & (1U << row)) ? 1U : 0U);
            }
        }
        cx = (uint8_t)(cx + 6U);
    }
}

/* ---------- BMP280 (I2C2: PB10 SCL, PB3 SDA на F401CCU6) ---------- */
static bool BMP280_Init(void)
{
    if (HAL_I2C_IsDeviceReady(&hi2c2, BMP280_I2C_ADDR_LOW, 2U, 100U) == HAL_OK) {
        bmp_addr = BMP280_I2C_ADDR_LOW;
    } else if (HAL_I2C_IsDeviceReady(&hi2c2, BMP280_I2C_ADDR_HIGH, 2U, 100U) == HAL_OK) {
        bmp_addr = BMP280_I2C_ADDR_HIGH;
    } else {
        return false;
    }

    if (HAL_I2C_Mem_Read(&hi2c2, bmp_addr, 0xD0U, I2C_MEMADD_SIZE_8BIT, &bmp_chip_id, 1U, 100U) != HAL_OK) {
        return false;
    }
    if (bmp_chip_id != 0x58U) {
        return false; /* Ожидается Chip ID 0x58 (BMP280) */
    }

    uint8_t rst = 0xB6U;
    HAL_I2C_Mem_Write(&hi2c2, bmp_addr, 0xE0U, I2C_MEMADD_SIZE_8BIT, &rst, 1U, 100U);
    HAL_Delay(5U);

    uint8_t tp[24];
    if (HAL_I2C_Mem_Read(&hi2c2, bmp_addr, 0x88U, I2C_MEMADD_SIZE_8BIT, tp, 24U, 100U) != HAL_OK) return false;

    bmp_calib.dig_T1 = (uint16_t)((tp[1]  << 8) | tp[0]);
    bmp_calib.dig_T2 = (int16_t) ((tp[3]  << 8) | tp[2]);
    bmp_calib.dig_T3 = (int16_t) ((tp[5]  << 8) | tp[4]);
    bmp_calib.dig_P1 = (uint16_t)((tp[7]  << 8) | tp[6]);
    bmp_calib.dig_P2 = (int16_t) ((tp[9]  << 8) | tp[8]);
    bmp_calib.dig_P3 = (int16_t) ((tp[11] << 8) | tp[10]);
    bmp_calib.dig_P4 = (int16_t) ((tp[13] << 8) | tp[12]);
    bmp_calib.dig_P5 = (int16_t) ((tp[15] << 8) | tp[14]);
    bmp_calib.dig_P6 = (int16_t) ((tp[17] << 8) | tp[16]);
    bmp_calib.dig_P7 = (int16_t) ((tp[19] << 8) | tp[18]);
    bmp_calib.dig_P8 = (int16_t) ((tp[21] << 8) | tp[20]);
    bmp_calib.dig_P9 = (int16_t) ((tp[23] << 8) | tp[22]);

    uint8_t cfg = 0x00U;
    HAL_I2C_Mem_Write(&hi2c2, bmp_addr, 0xF5U, I2C_MEMADD_SIZE_8BIT, &cfg, 1U, 100U);
    return true;
}

static bool BMP280_ReadForced(float *temp_c, float *press_mmhg)
{
    uint8_t ctrl_meas = 0x25U; /* osrs_t = x1, osrs_p = x1, Forced Mode */
    if (HAL_I2C_Mem_Write(&hi2c2, bmp_addr, 0xF4U, I2C_MEMADD_SIZE_8BIT, &ctrl_meas, 1U, 100U) != HAL_OK) return false;

    uint32_t t0 = HAL_GetTick();
    uint8_t st = 0x08U;
    while (st & 0x08U) {
        if (HAL_I2C_Mem_Read(&hi2c2, bmp_addr, 0xF3U, I2C_MEMADD_SIZE_8BIT, &st, 1U, 100U) != HAL_OK) return false;
        if ((HAL_GetTick() - t0) > 50U) return false;
        HAL_Delay(1U);
    }

    uint8_t raw[6];
    if (HAL_I2C_Mem_Read(&hi2c2, bmp_addr, 0xF7U, I2C_MEMADD_SIZE_8BIT, raw, 6U, 100U) != HAL_OK) return false;

    int32_t adc_P = ((int32_t)raw[0] << 12) | ((int32_t)raw[1] << 4) | ((int32_t)raw[2] >> 4);
    int32_t adc_T = ((int32_t)raw[3] << 12) | ((int32_t)raw[4] << 4) | ((int32_t)raw[5] >> 4);

    int32_t v1 = ((((adc_T >> 3) - ((int32_t)bmp_calib.dig_T1 << 1))) * ((int32_t)bmp_calib.dig_T2)) >> 11;
    int32_t v2 = (((((adc_T >> 4) - ((int32_t)bmp_calib.dig_T1)) * ((adc_T >> 4) - ((int32_t)bmp_calib.dig_T1))) >> 12) *
                  ((int32_t)bmp_calib.dig_T3)) >> 14;
    bmp_t_fine = v1 + v2;
    *temp_c = (float)((bmp_t_fine * 5 + 128) >> 8) / 100.0f;

    int64_t p1 = ((int64_t)bmp_t_fine) - 128000;
    int64_t p2 = p1 * p1 * (int64_t)bmp_calib.dig_P6;
    p2 = p2 + ((p1 * (int64_t)bmp_calib.dig_P5) << 17);
    p2 = p2 + (((int64_t)bmp_calib.dig_P4) << 35);
    p1 = ((p1 * p1 * (int64_t)bmp_calib.dig_P3) >> 8) + ((p1 * (int64_t)bmp_calib.dig_P2) << 12);
    p1 = (((((int64_t)1) << 47) + p1)) * ((int64_t)bmp_calib.dig_P1) >> 33;
    if (p1 == 0) {
        *press_mmhg = 0.0f;
    } else {
        int64_t p = 1048576 - adc_P;
        p = (((p << 31) - p2) * 3125) / p1;
        p1 = (((int64_t)bmp_calib.dig_P9) * (p >> 13) * (p >> 13)) >> 25;
        p2 = (((int64_t)bmp_calib.dig_P8) * p) >> 19;
        p = ((p + p1 + p2) >> 8) + (((int64_t)bmp_calib.dig_P7) << 4);
        *press_mmhg = (((float)((uint32_t)p) / 256.0f) / 100.0f) * 0.750062f;
    }

    return true;
}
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
  MX_I2C1_Init();
  MX_I2C2_Init();
  /* USER CODE BEGIN 2 */
  bool oled_ok = OLED_Init();
  if (oled_ok) {
      OLED_DrawString(10U, 24U, "WEATHER STATION");
      OLED_DrawString(28U, 38U, "F401 READY!");
      OLED_Update();
      HAL_Delay(800U);
  }

  bool bmp_ok = BMP280_Init();
  /* USER CODE END 2 */

  /* Infinite loop */
  /* USER CODE BEGIN WHILE */
  while (1)
  {
      float temp_c = 0.0f, press_mmhg = 0.0f;
      bool bmp_read = bmp_ok && BMP280_ReadForced(&temp_c, &press_mmhg);

      char s_t[12], s_p[12];
      fmt_fixed1(s_t, sizeof(s_t), temp_c);
      fmt_fixed1(s_p, sizeof(s_p), press_mmhg);

      if (oled_ok) {
          char line[24];
          OLED_Clear();

          if (bmp_read) {
              snprintf(line, sizeof(line), "T: %s C", s_t);
              OLED_DrawString(0U, 4U, line);
              OLED_DrawString(0U, 22U, "BMP280");
              OLED_DrawHLine(0U, 36U, OLED_WIDTH);
              snprintf(line, sizeof(line), "P: %s MMHG", s_p);
              OLED_DrawString(0U, 44U, line);
          } else {
              OLED_DrawString(0U, 12U, "BMP280 ERROR!");
              snprintf(line, sizeof(line), "ID: 0X%02X", bmp_chip_id);
              OLED_DrawString(0U, 28U, line);
          }

          OLED_Update();
      }

      HAL_Delay(WEATHER_UPDATE_MS);
    /* USER CODE END WHILE */

      /* USER CODE BEGIN 3 */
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
  __HAL_PWR_VOLTAGESCALING_CONFIG(PWR_REGULATOR_VOLTAGE_SCALE2);

  /** Initializes the RCC Oscillators according to the specified parameters
  * in the RCC_OscInitTypeDef structure.
  */
  RCC_OscInitStruct.OscillatorType = RCC_OSCILLATORTYPE_HSE;
  RCC_OscInitStruct.HSEState = RCC_HSE_ON;
  RCC_OscInitStruct.PLL.PLLState = RCC_PLL_ON;
  RCC_OscInitStruct.PLL.PLLSource = RCC_PLLSOURCE_HSE;
  RCC_OscInitStruct.PLL.PLLM = 25;
  RCC_OscInitStruct.PLL.PLLN = 168;
  RCC_OscInitStruct.PLL.PLLP = RCC_PLLP_DIV2;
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
  * @brief I2C2 Initialization Function
  * @param None
  * @retval None
  */
static void MX_I2C2_Init(void)
{

  /* USER CODE BEGIN I2C2_Init 0 */

  /* USER CODE END I2C2_Init 0 */

  /* USER CODE BEGIN I2C2_Init 1 */

  /* USER CODE END I2C2_Init 1 */
  hi2c2.Instance = I2C2;
  hi2c2.Init.ClockSpeed = 100000;
  hi2c2.Init.DutyCycle = I2C_DUTYCYCLE_2;
  hi2c2.Init.OwnAddress1 = 0;
  hi2c2.Init.AddressingMode = I2C_ADDRESSINGMODE_7BIT;
  hi2c2.Init.DualAddressMode = I2C_DUALADDRESS_DISABLE;
  hi2c2.Init.OwnAddress2 = 0;
  hi2c2.Init.GeneralCallMode = I2C_GENERALCALL_DISABLE;
  hi2c2.Init.NoStretchMode = I2C_NOSTRETCH_DISABLE;
  if (HAL_I2C_Init(&hi2c2) != HAL_OK)
  {
    Error_Handler();
  }
  /* USER CODE BEGIN I2C2_Init 2 */

  /* USER CODE END I2C2_Init 2 */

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
  __HAL_RCC_GPIOB_CLK_ENABLE();
  __HAL_RCC_GPIOA_CLK_ENABLE();

  /*Configure GPIO pin Output Level */
  HAL_GPIO_WritePin(GPIOC, GPIO_PIN_13, GPIO_PIN_RESET);

  /*Configure GPIO pin : PC13 */
  GPIO_InitStruct.Pin = GPIO_PIN_13;
  GPIO_InitStruct.Mode = GPIO_MODE_OUTPUT_PP;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_LOW;
  HAL_GPIO_Init(GPIOC, &GPIO_InitStruct);

  /* USER CODE BEGIN MX_GPIO_Init_2 */

  /* USER CODE END MX_GPIO_Init_2 */
}

/* USER CODE BEGIN 4 */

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
