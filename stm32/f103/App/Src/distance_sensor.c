#include "distance_sensor.h"
#include <stdint.h>

typedef enum
{
    ECHO_IDLE = 0,  // 空闲，等下一次发 Trig
    ECHO_WAIT_RISE, // 已发 Trig，等 Echo 上升沿
    ECHO_WAIT_FALL, // 已捕获上升沿，等下降沿
    ECHO_DONE,      // 两个边沿都拿到了，等 poll 来算距离
} echo_state_t;

#define DISTANCE_PERIOD_MS 300U // 两次测量至少隔 60 ms
#define DISTANCE_TIMEOUT_MS 40U // 无回波时 Echo 约 38 ms 后拉低
#define DISTANCE_MIN_CM 2U
#define DISTANCE_MAX_CM 400U

static TIM_HandleTypeDef *tim = NULL;
static distance_status_t status = DISTANCE_NODATA;

static uint32_t last_trig_ms = 0;
static float distance_cm = 0.0f;

static volatile echo_state_t echo_state = ECHO_IDLE;
static volatile uint16_t t_start = 0; // 上升沿时刻
static volatile uint16_t pulse_us = 0; // 测得的高电平脉宽 (us)

static void send_trig(void)
{
    // 状态设置写在发脉冲之前，避免状态被覆盖。
    echo_state = ECHO_WAIT_RISE;
    // 发 Trig 脉冲，10 us 高电平,让模块发出超声波
    HAL_GPIO_WritePin(Trig_GPIO_Port, Trig_Pin, GPIO_PIN_SET);
    uint16_t start = (uint16_t)__HAL_TIM_GET_COUNTER(tim);
    while ((uint16_t)((uint16_t)__HAL_TIM_GET_COUNTER(tim) - start) < 10U)
    {
        // 等待 10 us
    }
    HAL_GPIO_WritePin(Trig_GPIO_Port, Trig_Pin, GPIO_PIN_RESET);
                             
}
void distance_init(TIM_HandleTypeDef *htim)
{
    // Initialization code for the distance sensor
    tim = htim;
    HAL_TIM_IC_Start_IT(tim, TIM_CHANNEL_4); // 启动输入捕获中断
}
void distance_poll(void)
{
    uint32_t now = HAL_GetTick();
    switch (echo_state)
    {
    case ECHO_DONE:
    {
        distance_cm = pulse_us * 0.0343f / 2.0f; // 声速约 343 m/s，除以 2 是往返
        if (distance_cm < DISTANCE_MIN_CM || distance_cm > DISTANCE_MAX_CM)
        {
            status = DISTANCE_OUT_OF_RANGE;
        }
        else
        {
            status = DISTANCE_OK;
        }
        echo_state = ECHO_IDLE;
        break;
    }

    case ECHO_WAIT_RISE:
    case ECHO_WAIT_FALL:
    {
        if (now - last_trig_ms > DISTANCE_TIMEOUT_MS)
        {
            // 超时后关闭中断，避免超时期间捕获到错误边沿进入中断
            __HAL_TIM_DISABLE_IT(tim, TIM_IT_CC4);
            __HAL_TIM_SET_CAPTUREPOLARITY(tim, TIM_CHANNEL_4, TIM_INPUTCHANNELPOLARITY_RISING); // 改回捕获上升沿
            // 清除捕获标志，避免下次中断立即触发
            __HAL_TIM_CLEAR_FLAG(tim, TIM_FLAG_CC4);
            status = DISTANCE_TIMEOUT;
            echo_state = ECHO_IDLE;
            // 重新启动中断
            __HAL_TIM_ENABLE_IT(tim, TIM_IT_CC4);
        }
        break;
    }
    case ECHO_IDLE:
    {
        if (now - last_trig_ms > DISTANCE_PERIOD_MS)
        {
            last_trig_ms = now;
            send_trig();
        }
        break;
    }
    
    default:
        break;
    }
}
void distance_on_capture(TIM_HandleTypeDef *htim)
{
    if (htim->Instance == TIM3 && htim->Channel == HAL_TIM_ACTIVE_CHANNEL_4)
    {
        if (echo_state == ECHO_WAIT_RISE)
        {
            t_start = HAL_TIM_ReadCapturedValue(htim, TIM_CHANNEL_4);
            __HAL_TIM_SET_CAPTUREPOLARITY(htim, TIM_CHANNEL_4, TIM_INPUTCHANNELPOLARITY_FALLING); // 改为捕获下降沿
            echo_state = ECHO_WAIT_FALL;
        }
        else if (echo_state == ECHO_WAIT_FALL)
        {
            uint16_t t_end = HAL_TIM_ReadCapturedValue(htim, TIM_CHANNEL_4);
            pulse_us = (uint16_t)(t_end - t_start);                                              // 计算脉宽，注意溢出问题
            __HAL_TIM_SET_CAPTUREPOLARITY(htim, TIM_CHANNEL_4, TIM_INPUTCHANNELPOLARITY_RISING); // 改回捕获上升沿
            echo_state = ECHO_DONE;
        }
    }
    else
    {
        return; // 不是 TIM3 的 CH4，忽略
    }
}
uint32_t distance_get_cm(void)
{
    return distance_cm; // 声速约 343 m/s，除以 2 是往返
}
distance_status_t distance_get_status(void)
{
    return status;
}