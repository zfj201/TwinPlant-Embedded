#ifndef DHT11_H
#define DHT11_H
#include <stdint.h>
#include "main.h"

typedef enum
{
  HUMITURE_OK = 0,
  HUMITURE_NODATA,
  HUMITURE_NO_RESPONSE,
  HUMITURE_CHECKSUM_ERROR,
} humiture_status_t;

void humiture_init(TIM_HandleTypeDef *htim); // 借用一个 1 MHz 定时器的计数器来计微秒
void humiture_poll(void);
uint8_t humiture_get_temp(void);             // ℃
uint8_t humiture_get_humi(void);             // %RH
humiture_status_t humiture_get_status(void); // OK / NODATA / NO_RESPONSE / CHECKSUM_ERROR

#endif