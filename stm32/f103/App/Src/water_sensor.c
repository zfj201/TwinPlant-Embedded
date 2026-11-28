#include "water_sensor.h"
#include <stdint.h>
#include "adc.h"

static uint16_t adc_value;
static uint8_t level;
static uint32_t last_tick;

typedef struct
{
  uint16_t adc;
  uint8_t percent;
} water_point_t;
static const water_point_t water_table[] = {
    {500, 0},
    {1000, 25},
    {1200, 50},
    {1350, 75},
    {1500, 100},
};

#define WATER_TABLE_N (sizeof(water_table) / sizeof(water_table[0]))

#define WATER_SAMPLE_PERIOD_MS 300

/* 分段线性插值：adc 值 -> 0~100% */
static uint8_t water_convert(uint16_t adc)
{
  if (adc <= water_table[0].adc)
    return water_table[0].percent;

  for (uint8_t i = 1; i < WATER_TABLE_N; i++)
  {
    if (adc <= water_table[i].adc)
    {
      uint16_t x0 = water_table[i - 1].adc;
      uint16_t x1 = water_table[i].adc;
      uint8_t y0 = water_table[i - 1].percent;
      uint8_t y1 = water_table[i].percent;
      return y0 + (uint32_t)(adc - x0) * (y1 - y0) / (x1 - x0);
    }
  }
  return water_table[WATER_TABLE_N - 1].percent;
}

void water_init(void)
{
  // Initialization code for the water sensor
  HAL_ADCEx_Calibration_Start(&hadc1);
}

void water_poll(void)
{
  if (HAL_GetTick() - last_tick < WATER_SAMPLE_PERIOD_MS)
    return;
  last_tick = HAL_GetTick();
  adc_value = water_get_adc();
  level = water_convert(adc_value); // 查表函数
}

// 八次采样平均，减少噪声
uint16_t water_get_adc(void)
{
  uint32_t sum = 0;
  for (uint8_t i = 0; i < 8; i++)
  {
    HAL_ADC_Start(&hadc1);
    if (HAL_ADC_PollForConversion(&hadc1, 10) != HAL_OK)
    {
      HAL_ADC_Stop(&hadc1);
      return 0;
    }
    sum += HAL_ADC_GetValue(&hadc1);
  }
  HAL_ADC_Stop(&hadc1);
  adc_value = sum / 8;
  return adc_value;
}

uint8_t water_get_level(void) { return level; }