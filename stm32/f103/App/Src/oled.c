#include "oled.h"
#include "main.h"
#include "oled_font.h"

/* ---------- 引脚：改这里即可换引脚 ---------- */
#define OLED_SCL_PORT GPIOB
#define OLED_SCL_PIN  GPIO_PIN_6
#define OLED_SDA_PORT GPIOB
#define OLED_SDA_PIN  GPIO_PIN_7

#define OLED_W_SCL(x) HAL_GPIO_WritePin(OLED_SCL_PORT, OLED_SCL_PIN, (x) ? GPIO_PIN_SET : GPIO_PIN_RESET)
#define OLED_W_SDA(x) HAL_GPIO_WritePin(OLED_SDA_PORT, OLED_SDA_PIN, (x) ? GPIO_PIN_SET : GPIO_PIN_RESET)

/* 每个电平之间的空循环次数，用来把时钟压到 400 kHz 以下。
 * 显示花屏或不亮时可以调大，想刷新更快可以调小。 */
#define OLED_I2C_DELAY_LOOPS 8

#define OLED_ADDR 0x78 /* 7 位地址 0x3C 左移一位 */

static void i2c_delay(void)
{
  for (volatile uint8_t i = 0; i < OLED_I2C_DELAY_LOOPS; i++)
  {
  }
}

/* ---------- 软件 I2C ---------- */
static void OLED_I2C_Init(void)
{
  GPIO_InitTypeDef GPIO_InitStruct = {0};

  __HAL_RCC_GPIOB_CLK_ENABLE();

  /* 先把输出锁存器置高，再配成开漏，避免初始化瞬间拉低总线 */
  OLED_W_SCL(1);
  OLED_W_SDA(1);

  GPIO_InitStruct.Mode = GPIO_MODE_OUTPUT_OD;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_HIGH;

  GPIO_InitStruct.Pin = OLED_SCL_PIN;
  HAL_GPIO_Init(OLED_SCL_PORT, &GPIO_InitStruct);
  GPIO_InitStruct.Pin = OLED_SDA_PIN;
  HAL_GPIO_Init(OLED_SDA_PORT, &GPIO_InitStruct);

  OLED_W_SCL(1);
  OLED_W_SDA(1);
}

static void OLED_I2C_Start(void)
{
  OLED_W_SDA(1);
  OLED_W_SCL(1);
  i2c_delay();
  OLED_W_SDA(0);
  i2c_delay();
  OLED_W_SCL(0);
}

static void OLED_I2C_Stop(void)
{
  OLED_W_SDA(0);
  OLED_W_SCL(1);
  i2c_delay();
  OLED_W_SDA(1);
  i2c_delay();
}

static void OLED_I2C_SendByte(uint8_t Byte)
{
  for (uint8_t i = 0; i < 8; i++)
  {
    OLED_W_SDA(Byte & (0x80 >> i));
    i2c_delay();
    OLED_W_SCL(1);
    i2c_delay();
    OLED_W_SCL(0);
  }
  /* 第 9 个时钟：应答位，这里不检测 */
  OLED_W_SDA(1);
  i2c_delay();
  OLED_W_SCL(1);
  i2c_delay();
  OLED_W_SCL(0);
}

/* ---------- OLED 基本操作 ---------- */
static void OLED_WriteCommand(uint8_t Command)
{
  OLED_I2C_Start();
  OLED_I2C_SendByte(OLED_ADDR);
  OLED_I2C_SendByte(0x00); /* 控制字节：后面是命令 */
  OLED_I2C_SendByte(Command);
  OLED_I2C_Stop();
}

static void OLED_WriteData(uint8_t Data)
{
  OLED_I2C_Start();
  OLED_I2C_SendByte(OLED_ADDR);
  OLED_I2C_SendByte(0x40); /* 控制字节：后面是显示数据 */
  OLED_I2C_SendByte(Data);
  OLED_I2C_Stop();
}

/* Y：页，0~7；X：列，0~127 */
static void OLED_SetCursor(uint8_t Y, uint8_t X)
{
  OLED_WriteCommand(0xB0 | Y);
  OLED_WriteCommand(0x10 | ((X & 0xF0) >> 4));
  OLED_WriteCommand(0x00 | (X & 0x0F));
}

void OLED_Clear(void)
{
  for (uint8_t j = 0; j < 8; j++)
  {
    OLED_SetCursor(j, 0);
    for (uint8_t i = 0; i < 128; i++)
    {
      OLED_WriteData(0x00);
    }
  }
}

/* Line：1~4，Column：1~16 */
void OLED_ShowChar(uint8_t Line, uint8_t Column, char Char)
{
  if (Line < 1 || Line > 4 || Column < 1 || Column > 16)
  {
    return;
  }
  if (Char < ' ' || Char > '~')
  {
    Char = '?';
  }

  OLED_SetCursor((Line - 1) * 2, (Column - 1) * 8);
  for (uint8_t i = 0; i < 8; i++)
  {
    OLED_WriteData(OLED_F8x16[Char - ' '][i]);
  }
  OLED_SetCursor((Line - 1) * 2 + 1, (Column - 1) * 8);
  for (uint8_t i = 0; i < 8; i++)
  {
    OLED_WriteData(OLED_F8x16[Char - ' '][i + 8]);
  }
}

void OLED_ShowString(uint8_t Line, uint8_t Column, const char *String)
{
  for (uint8_t i = 0; String[i] != '\0'; i++)
  {
    OLED_ShowChar(Line, Column + i, String[i]);
  }
}

static uint32_t OLED_Pow(uint32_t X, uint32_t Y)
{
  uint32_t Result = 1;
  while (Y--)
  {
    Result *= X;
  }
  return Result;
}

void OLED_ShowNum(uint8_t Line, uint8_t Column, uint32_t Number, uint8_t Length)
{
  for (uint8_t i = 0; i < Length; i++)
  {
    OLED_ShowChar(Line, Column + i, Number / OLED_Pow(10, Length - i - 1) % 10 + '0');
  }
}

void OLED_ShowSignedNum(uint8_t Line, uint8_t Column, int32_t Number, uint8_t Length)
{
  uint32_t Number1;
  if (Number >= 0)
  {
    OLED_ShowChar(Line, Column, '+');
    Number1 = Number;
  }
  else
  {
    OLED_ShowChar(Line, Column, '-');
    Number1 = -(uint32_t)Number;
  }
  for (uint8_t i = 0; i < Length; i++)
  {
    OLED_ShowChar(Line, Column + i + 1, Number1 / OLED_Pow(10, Length - i - 1) % 10 + '0');
  }
}

void OLED_ShowHexNum(uint8_t Line, uint8_t Column, uint32_t Number, uint8_t Length)
{
  for (uint8_t i = 0; i < Length; i++)
  {
    uint8_t SingleNumber = Number / OLED_Pow(16, Length - i - 1) % 16;
    OLED_ShowChar(Line, Column + i, SingleNumber < 10 ? SingleNumber + '0' : SingleNumber - 10 + 'A');
  }
}

void OLED_ShowBinNum(uint8_t Line, uint8_t Column, uint32_t Number, uint8_t Length)
{
  for (uint8_t i = 0; i < Length; i++)
  {
    OLED_ShowChar(Line, Column + i, Number / OLED_Pow(2, Length - i - 1) % 2 + '0');
  }
}

void OLED_Init(void)
{
  HAL_Delay(100); /* 等 OLED 上电稳定 */

  OLED_I2C_Init();

  OLED_WriteCommand(0xAE); /* 关闭显示 */

  OLED_WriteCommand(0xD5); /* 显示时钟分频比/振荡器频率 */
  OLED_WriteCommand(0x80);

  OLED_WriteCommand(0xA8); /* 多路复用率 */
  OLED_WriteCommand(0x3F);

  OLED_WriteCommand(0xD3); /* 显示偏移 */
  OLED_WriteCommand(0x00);

  OLED_WriteCommand(0x40); /* 显示开始行 */

  OLED_WriteCommand(0xA1); /* 左右方向：0xA1 正常，0xA0 左右反置 */
  OLED_WriteCommand(0xC8); /* 上下方向：0xC8 正常，0xC0 上下反置 */

  OLED_WriteCommand(0xDA); /* COM 引脚硬件配置 */
  OLED_WriteCommand(0x12);

  OLED_WriteCommand(0x81); /* 对比度 */
  OLED_WriteCommand(0xCF);

  OLED_WriteCommand(0xD9); /* 预充电周期 */
  OLED_WriteCommand(0xF1);

  OLED_WriteCommand(0xDB); /* VCOMH 取消选择级别 */
  OLED_WriteCommand(0x30);

  OLED_WriteCommand(0xA4); /* 整个显示打开/关闭 */
  OLED_WriteCommand(0xA6); /* 正常/倒转显示 */

  OLED_WriteCommand(0x8D); /* 充电泵 */
  OLED_WriteCommand(0x14);

  OLED_WriteCommand(0xAF); /* 开启显示 */

  OLED_Clear();
}
