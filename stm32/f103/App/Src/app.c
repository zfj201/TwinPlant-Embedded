#include "app.h"
#include <main.h>
#include "touch_sensor.h"
#include "water_sensor.h"

void app_init(void)
{
  // Initialization code for the application
}

void app_loop(void)
{
  touch_poll();
  if (touch_take_event())
  {
    if (touch_get_state())
    {
      HAL_GPIO_TogglePin(LED_GPIO_Port, LED_Pin); // 只在按下时翻转
    }
  }
}

void HAL_GPIO_EXTI_Callback(uint16_t GPIO_Pin)
{
  if (GPIO_Pin == Touch_Pin)
    touch_on_edge();
  // else if (GPIO_Pin == Echo_Pin) hcsr04_on_edge();
}