#include "touch_sensor.h"
#include "main.h"

#define TOUCH_DEBOUNCE_MS 20

static volatile uint8_t edge_pending = 0;
static volatile uint32_t edge_tick = 0;
static uint8_t touch_state = 0;
static uint8_t touch_event = 0;

void touch_on_edge(void)
{
  edge_tick = HAL_GetTick(); // 抖动期间每来一个沿都把时间往后推
  edge_pending = 1;
}

void touch_poll(void)
{
  // 20ms防抖
  if (edge_pending && (HAL_GetTick() - edge_tick) >= TOUCH_DEBOUNCE_MS)
  {
    edge_pending = 0;
    uint8_t now = (HAL_GPIO_ReadPin(Touch_GPIO_Port, Touch_Pin) == GPIO_PIN_SET);
    if (now != touch_state)
    {
      touch_state = now;
      touch_event = 1;
    }
  }
}

uint8_t touch_get_state(void) { return touch_state; }

// 返回并清空事件位
uint8_t touch_take_event(void)
{
  uint8_t e = touch_event;
  touch_event = 0;
  return e;
}