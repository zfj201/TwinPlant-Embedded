#include <stdint.h>
#include "DHT11.h"

typedef enum
{
  IDLE = 0,
  START_LOW,
} dht11_state_t;

#define DHT11_PERIOD_MS 2000U // 手册要求两次读取至少隔 1 s
#define DHT11_START_MS 20U    // 起始信号至少 18 ms
#define DHT11_TIMEOUT_US 100U // 每段电平最长约 80 us，留余量
#define DHT11_BIT1_US 40U     // 高电平 0 约 27 us，1 约 70 us

static TIM_HandleTypeDef *htim = NULL;

static humiture_status_t status = HUMITURE_NODATA;
static dht11_state_t dht11_state = IDLE;

static uint8_t temperature = 0;
static uint8_t humidity = 0;

static uint32_t last_signal_ms = 0;

static uint16_t now_us(void)
{
  return (uint16_t)__HAL_TIM_GET_COUNTER(htim);
}

/*
 * 等数据线变成 level，最多等 timeout_us。
 * 返回实际等了多少 us；超时返回 UINT16_MAX，调用方据此判 NO_RESPONSE。
 */
static uint16_t wait_level(GPIO_PinState level, uint16_t timeout_us)
{
  uint16_t start = now_us();
  while (HAL_GPIO_ReadPin(DHT11_GPIO_Port, DHT11_Pin) != level)
  {
    if ((uint16_t)(now_us() - start) >= timeout_us)
      return UINT16_MAX;
  }
  return (uint16_t)(now_us() - start);
}

// 超时或校验失败返回 -1，成功返回读到的字节
static int16_t read_byte(void)
{
  int16_t byte = 0;
  for (uint8_t i = 0; i < 8; i++)
  {
    // 每位开头约 50 us 低电平，等它结束
    if (wait_level(GPIO_PIN_SET, DHT11_TIMEOUT_US) == UINT16_MAX)
      return -1;
    // 量高电平
    uint16_t high_us = wait_level(GPIO_PIN_RESET, DHT11_TIMEOUT_US);
    if (high_us == UINT16_MAX)
      return -1;
    // 高电平时间 > 40 us 判定为 1，否则为 0
    if (high_us > DHT11_BIT1_US)
      byte |= (1 << (7 - i));
  }
  return byte;
}

static humiture_status_t read_frame(void)
{
  uint8_t data[5] = {0};
  /*
  松开总线后，先等上拉把总线拉高，避免把 MCU 自己的低电平当成应答。
  等总线变低：DHT11 开始应答。
  等总线变高：应答的 80 μs 低电平结束。
  等总线变低：应答的 80 μs 高电平结束，接下来就是第 1 位。
  */
  if (wait_level(GPIO_PIN_SET, DHT11_TIMEOUT_US) == UINT16_MAX ||
      wait_level(GPIO_PIN_RESET, DHT11_TIMEOUT_US) == UINT16_MAX ||
      wait_level(GPIO_PIN_SET, DHT11_TIMEOUT_US) == UINT16_MAX ||
      wait_level(GPIO_PIN_RESET, DHT11_TIMEOUT_US) == UINT16_MAX)
  {
    return HUMITURE_NO_RESPONSE;
  }
  for (uint8_t i = 0; i < 5; i++)
  {
    int16_t byte = read_byte();
    if (byte < 0)
      return HUMITURE_NO_RESPONSE;
    data[i] = (uint8_t)byte;
  }
  // 前 4 个字节相加后取低 8 位
  if (data[4] != (uint8_t)(data[0] + data[1] + data[2] + data[3]))
    return HUMITURE_CHECKSUM_ERROR;
  humidity = data[0];
  temperature = data[2];
  return HUMITURE_OK;
}

static void send_start_signal(void)
{
  // 拉低总线至少 18 ms
  HAL_GPIO_WritePin(DHT11_GPIO_Port, DHT11_Pin, GPIO_PIN_RESET);
}

void humiture_init(TIM_HandleTypeDef *htim_instance){
  htim = htim_instance;
  // Initialization code for the DHT11 sensor
}

void humiture_poll(void){
  if (htim == NULL)
    return;
  uint32_t now = HAL_GetTick();
  switch (dht11_state)
  {
    case IDLE:
      if (now - last_signal_ms >= DHT11_PERIOD_MS)
      {
        send_start_signal();
        dht11_state = START_LOW;
        last_signal_ms = now;
      }
      break;
    case START_LOW:
    {
      // 等待至少 18 ms 后拉高总线
      if (now - last_signal_ms >= DHT11_START_MS)
      {
        HAL_GPIO_WritePin(DHT11_GPIO_Port, DHT11_Pin, GPIO_PIN_SET);
        // 等待 DHT11 响应信号
        status = read_frame();
        dht11_state = IDLE;
      }
      break;
    }
    default:
      break;
  }
}
uint8_t humiture_get_temp(void){
  return temperature;
}
uint8_t humiture_get_humi(void){
  return humidity;
}
humiture_status_t humiture_get_status(void){
  return status;
}

