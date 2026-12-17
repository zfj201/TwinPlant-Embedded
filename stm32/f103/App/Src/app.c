#include "app.h"
#include <main.h>
#include "touch_sensor.h"
#include "water_sensor.h"
#include "oled.h"
#include "distance_sensor.h"
#include <tim.h>
#include "DHT11.h"
#include <usart.h>
#include "uart_tx.h"

void app_init(void)
{
  OLED_Init();
  water_init();
  distance_init(&htim3);
  // DHT11 初始化需要写在distance_init之后，以来distance_init开启的 TIM3 的计数器来计微秒
  humiture_init(&htim3);
  uart_tx_init(&huart1);
  // Initialization code for the application
  OLED_ShowString(1, 1, "touch");
}

void app_loop(void)
{
  OLED_ShowNum(1, 6, touch_get_state(), 1);
  OLED_ShowNum(2, 1, water_get_adc(), 4);
  OLED_ShowNum(2, 6, water_get_level(), 3);
  OLED_ShowNum(3, 1, distance_get_cm(), 4);
  touch_poll();
  water_poll();
  distance_poll();
  humiture_poll();
  OLED_ShowNum(4, 1, humiture_get_temp(), 3);
  OLED_ShowNum(4, 5, humiture_get_humi(), 3);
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
}
void HAL_TIM_IC_CaptureCallback(TIM_HandleTypeDef *htim)
{
                                
    distance_on_capture(htim);

}

void HAL_UART_TxCpltCallback(UART_HandleTypeDef *huart)
{
  if (huart->Instance == USART1)
  {
    uart_tx_on_tx_done(huart);
  }
}

void HAL_UART_ErrorCallback(UART_HandleTypeDef *huart)
{
  if (huart->Instance == USART1)
  {
    uart_tx_on_error(huart);
  }
}