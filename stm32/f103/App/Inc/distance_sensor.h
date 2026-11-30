#ifndef DISTANCE_SENSOR_H
#define DISTANCE_SENSOR_H
#include <stdint.h>
#include "main.h"

typedef enum
{
  DISTANCE_OK = 0,
  DISTANCE_TIMEOUT,
  DISTANCE_OUT_OF_RANGE,
  DISTANCE_NODATA,
  DISTANCE_ERROR,
} distance_status_t;

void distance_init(TIM_HandleTypeDef *htim);
void distance_poll(void);
void distance_on_capture(TIM_HandleTypeDef *htim); // 在 HAL_TIM_IC_CaptureCallback 里调用

uint32_t distance_get_cm(void);
distance_status_t distance_get_status(void);

#endif
