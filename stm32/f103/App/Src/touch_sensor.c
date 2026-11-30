#include "touch_sensor.h"
#include "main.h"

/*
 * HW-494 (KY-036) 金属触摸模块：
 * 触摸时 DO 输出的是人体感应到的 50Hz 工频方波（周期约 20ms，下降沿附近有一串抖动），
 * 不是稳定的高电平。所以不能用"电平稳定 N ms 再读"的方式消抖，
 * 改为判断"最近一段时间内有没有边沿"。
 */
#define TOUCH_PRESS_EDGES 4  // 连续出现这么多个边沿才判定为按下（约 1~2 个周期，孤立尖峰只有 2 个边沿）
#define TOUCH_RELEASE_MS  80 // 超过这么久没有边沿才判定为松开（容忍连续漏掉约 3 个周期）

static volatile uint32_t last_edge_tick = 0;
static volatile uint8_t edge_count = 0;
static uint8_t touch_state = 0;
static uint8_t touch_event = 0;

// 在 EXTI 回调里调用（双边沿中断）
void touch_on_edge(void)
{
  last_edge_tick = HAL_GetTick();
  if (edge_count < 255)
    edge_count++;
}

void touch_poll(void)
{
  // 先读边沿时间再读当前时间，避免中间来中断导致 last > now、差值下溢
  uint32_t last = last_edge_tick;
  uint32_t quiet = HAL_GetTick() - last;
  // 电位器调到某些位置时 DO 可能持续为高，这种情况也算触摸
  uint8_t level = (HAL_GPIO_ReadPin(Touch_GPIO_Port, Touch_Pin) == GPIO_PIN_SET);

  if (quiet >= TOUCH_RELEASE_MS)
  {
    // 安静够久，清零计数，零散的干扰边沿不会慢慢累积成"按下"
    __disable_irq();
    edge_count = 0;
    __enable_irq();
  }

  if (!touch_state)
  {
    if (edge_count >= TOUCH_PRESS_EDGES || (level && quiet >= TOUCH_RELEASE_MS))
    {
      touch_state = 1;
      touch_event = 1;
    }
  }
  else
  {
    if (quiet >= TOUCH_RELEASE_MS && !level)
    {
      touch_state = 0;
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
