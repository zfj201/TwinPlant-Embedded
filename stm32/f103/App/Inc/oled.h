#ifndef OLED_H
#define OLED_H

#include <stdint.h>

/* 0.96" SSD1306 OLED，软件模拟 I2C（HAL 版）
 * 接线：SCL -> PB6，SDA -> PB7，模块自带上拉电阻，VCC 接 3.3V
 * 需要字库文件 App/Inc/oled_font.h，里面定义：
 *   const uint8_t OLED_F8x16[][16]   // 从空格 ' ' 开始的 ASCII 8x16 字模
 */

void OLED_Init(void);
void OLED_Clear(void);
void OLED_ShowChar(uint8_t Line, uint8_t Column, char Char);
void OLED_ShowString(uint8_t Line, uint8_t Column, const char *String);
void OLED_ShowNum(uint8_t Line, uint8_t Column, uint32_t Number, uint8_t Length);
void OLED_ShowSignedNum(uint8_t Line, uint8_t Column, int32_t Number, uint8_t Length);
void OLED_ShowHexNum(uint8_t Line, uint8_t Column, uint32_t Number, uint8_t Length);
void OLED_ShowBinNum(uint8_t Line, uint8_t Column, uint32_t Number, uint8_t Length);

#endif
