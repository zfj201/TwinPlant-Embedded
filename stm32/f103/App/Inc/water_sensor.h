#ifndef WATER_SENSOR_H
#define WATER_SENSOR_H
#include <stdint.h>

void water_init(void); 
void water_poll(void);
uint16_t water_get_adc(void);
uint8_t water_get_level(void);

#endif