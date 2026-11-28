#ifndef TOUCH_SENSOR_H
#define TOUCH_SENSOR_H
#include <stdint.h>

void touch_on_edge(void);       // 在 EXTI 回调里调用
void touch_poll(void);          // 在主循环里调用
uint8_t touch_get_state(void);  // 1=触摸中，0=未触摸
uint8_t touch_take_event(void); // 有新事件返回 1，并清除标志

#endif