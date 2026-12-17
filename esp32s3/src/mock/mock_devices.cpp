#include <Arduino.h>
#include <math.h>
#include "mock_devices.h"
#include "../mqtt/message_fmt.h"
#include "../mqtt/mqtt_manager.h"
#include "../util/log.h"

static const char* TAG = "mock";

// ==================== 发送间隔 ====================
// 全开约 36 条/秒。公共 broker 限流时先降 tilt 和 hv。
static constexpr uint32_t TANK_INTERVAL_MS      = 2000;  // 0.5 Hz
static constexpr uint32_t FAN_INTERVAL_MS       = 200;   // 5 Hz
static constexpr uint32_t HV_INTERVAL_MS        = 100;   // 10 Hz
static constexpr uint32_t INCUBATOR_INTERVAL_MS = 2000;  // 状态变化时另外立即发一条
static constexpr uint32_t TILT_INTERVAL_MS      = 50;    // 20 Hz
static constexpr uint32_t CLIMATE_INTERVAL_MS   = 2000;  // 和 F103 上报周期一致

static constexpr float TWO_PI_F   = 2.0f * (float)M_PI;
static constexpr float DEG_TO_RAD_F = (float)M_PI / 180.0f;

// ==================== 内部函数 ====================
// 到点返回 true 并重新计时
static bool due(uint32_t now, uint32_t* last, uint32_t interval)
{
    if (now - *last < interval)
    {
        return false;
    }
    *last = now;
    return true;
}

// now 在一个周期里的位置，0..1。先取模再转 float，长时间运行也不丢精度
static float phase(uint32_t now, uint32_t period_ms)
{
    return (float)(now % period_ms) / (float)period_ms;
}

static float sine(uint32_t now, uint32_t period_ms)
{
    return sinf(TWO_PI_F * phase(now, period_ms));
}

// 0 → 1 → 0 的三角波
static float triangle(uint32_t now, uint32_t period_ms)
{
    const float p = phase(now, period_ms);
    return p < 0.5f ? p * 2.0f : (1.0f - p) * 2.0f;
}

static void publish(bool built, const MqttMsg& m)
{
    if (!built)
    {
        return;   // 原因 message_fmt 已经打印
    }
    const mqtt_result_t r = mqtt_publish(m.topic, m.payload);
    if (r != MQTT_RESULT_OK)
    {
        LOG_W(TAG, "publish %s failed, result=%d", m.topic, (int)r);
    }
}

// ==================== 各设备 ====================
// 水位：60 s 周期正弦，35 ↔ 90 %，依次穿过 70 / 80 / 75 三个阈值
static void tank_update(uint32_t now)
{
    static uint32_t last = 0;
    if (!due(now, &last, TANK_INTERVAL_MS))
    {
        return;
    }
    const TankValue v{62.5f + 27.5f * sine(now, 60000)};
    MqttMsg m;
    publish(msg_tank_data(&m, v, TP_QUALITY_GOOD, MsgSrc::MOCK), m);
}

// 风扇：目标转速每 15 s 换一档，实际转速按一阶惯性追目标（时间常数约 1.5 s）。
// 每 2 分钟的最后 5 s 模拟堵转：转速迅速掉到 0，stalled = true。
static void fan_update(uint32_t now)
{
    static constexpr int32_t TARGETS[] = {0, 600, 1200, 1800, 900};
    static constexpr size_t TARGET_COUNT = sizeof(TARGETS) / sizeof(TARGETS[0]);
    static constexpr float ALPHA_RUN   = 0.125f;  // 1 - e^(-0.2/1.5)
    static constexpr float ALPHA_STALL = 0.5f;    // 堵转时转速很快掉下来

    static uint32_t last = 0;
    static float rpm = 0.0f;
    if (!due(now, &last, FAN_INTERVAL_MS))
    {
        return;
    }

    const int32_t target = TARGETS[(now / 15000) % TARGET_COUNT];
    const bool stalled = now % 120000 >= 115000 && target > 0;
    if (stalled)
    {
        rpm += (0.0f - rpm) * ALPHA_STALL;
    }
    else
    {
        rpm += ((float)target - rpm) * ALPHA_RUN;
    }

    const FanValue v{(int32_t)lroundf(rpm), target, stalled};
    MqttMsg m;
    publish(msg_fan_data(&m, v, TP_QUALITY_GOOD, MsgSrc::MOCK), m);
}

// 高压笼：20 s 周期三角波，4.0 ↔ 0.8 m，穿过 2.5（预警）和 1.2（危险）
static void hv_update(uint32_t now)
{
    static uint32_t last = 0;
    if (!due(now, &last, HV_INTERVAL_MS))
    {
        return;
    }
    const HvValue v{4.0f - 3.2f * triangle(now, 20000)};
    MqttMsg m;
    publish(msg_hv_data(&m, v, TP_QUALITY_GOOD, MsgSrc::MOCK), m);
}

// 培养舱：每 30~60 s 随机被触摸一次，10 s 后自动复位。
// 状态变化时立即发，平时每 2 s 发一次。
static void incubator_update(uint32_t now)
{
    static uint32_t last = 0;
    static bool touched = false;
    static bool started = false;
    static uint32_t next_change = 0;   // 下一次触摸或复位的时刻

    if (!started)
    {
        started = true;
        next_change = now + random(30000, 60001);
    }

    // 用有符号差值比较，millis() 回绕时也正确
    const bool changed = (int32_t)(now - next_change) >= 0;
    if (changed)
    {
        touched = !touched;
        next_change = now + (touched ? 10000 : random(30000, 60001));
        last = now;
    }
    else if (!due(now, &last, INCUBATOR_INTERVAL_MS))
    {
        return;
    }

    const IncubatorValue v{touched};
    MqttMsg m;
    publish(msg_incubator_data(&m, v, TP_QUALITY_GOOD, MsgSrc::MOCK), m);
}

// roll 绕芯片 X 轴，pitch 绕芯片 Y 轴，yaw 取 0。输出 [w, x, y, z]
static void euler_to_quat(float roll_deg, float pitch_deg, float q[4])
{
    const float cr = cosf(roll_deg * DEG_TO_RAD_F / 2.0f);
    const float sr = sinf(roll_deg * DEG_TO_RAD_F / 2.0f);
    const float cp = cosf(pitch_deg * DEG_TO_RAD_F / 2.0f);
    const float sp = sinf(pitch_deg * DEG_TO_RAD_F / 2.0f);
    q[0] = cr * cp;
    q[1] = sr * cp;
    q[2] = cr * sp;
    q[3] = -sr * sp;
}

// 倾斜平台：roll 振幅 18°、周期 12 s，pitch 振幅 12°、周期 21 s。
// 两个周期不成整数比，合成倾角时大时小，会穿过 10° 和 15°。
static void tilt_update(uint32_t now)
{
    static uint32_t last = 0;
    if (!due(now, &last, TILT_INTERVAL_MS))
    {
        return;
    }
    TiltValue v{};
    v.roll  = 18.0f * sine(now, 12000);
    v.pitch = 12.0f * sine(now, 21000);
    euler_to_quat(v.roll, v.pitch, v.q);
    MqttMsg m;
    publish(msg_tilt_data(&m, v, TP_QUALITY_GOOD, MsgSrc::MOCK), m);
}

// 温湿度：温度 90 s 周期正弦 18 ↔ 32 ℃，湿度 70 s 周期正弦 40 ↔ 80 %RH
static void climate_update(uint32_t now)
{
    static uint32_t last = 0;
    if (!due(now, &last, CLIMATE_INTERVAL_MS))
    {
        return;
    }
    const ClimateValue v{25.0f + 7.0f * sine(now, 90000), 60.0f + 20.0f * sine(now, 70000)};
    MqttMsg m;
    publish(msg_climate_data(&m, v, TP_QUALITY_GOOD, MsgSrc::MOCK), m);
}

// ==================== 对外函数 ====================
void mock_update(void)
{
    // 没连上就不生成消息：生成时会占用序号，发不出去的话前端会看到跳号
    if (!mqtt_manager_is_connected())
    {
        return;
    }
    const uint32_t now = millis();
    tank_update(now);
    fan_update(now);
    hv_update(now);
    incubator_update(now);
    tilt_update(now);
    climate_update(now);
}
