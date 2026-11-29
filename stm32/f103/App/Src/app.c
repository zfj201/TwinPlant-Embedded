#include "app.h"
#include <main.h>
#include "touch_sensor.h"
#include "water_sensor.h"
#include "oled.h"

void app_init(void)
{
  OLED_Init();
  water_init();
  // Initialization code for the application
  OLED_ShowString(1, 1, "touch");
}

void app_loop(void)
{
  OLED_ShowNum(1, 6, touch_get_state(), 1);
  OLED_ShowNum(2, 1, water_get_adc(), 4);
  OLED_ShowNum(2, 6, water_get_level(), 3);
  touch_poll();
  water_poll();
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
  {
    
    touch_on_edge();
  }
  // else if (GPIO_Pin == Echo_Pin) hcsr04_on_edge();
}