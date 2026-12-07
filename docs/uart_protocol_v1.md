# UART 协议 V1

状态：草案，待评审。评审通过后再写 `shared/tp_uart.h` 和各端代码。

本文只定义两段 UART 链路的帧格式和消息内容：

- 链路 A：F103 → F407（一期只有单向上报）
- 链路 B：F407 ⇄ ESP32-S3（双向）

MQTT 的 topic 和 JSON 字段不在本文范围内，以 `esp32s3/src/mqtt/` 的实现为准。设备编号、错误码、数据质量的数值定义在 `shared/tp_model.h`，本文引用它们，不重复定义。

## 1. 物理层

| 参数 | 取值 |
|---|---|
| 波特率 | 115200 |
| 数据格式 | 8N1，无流控 |
| 电平 | 3.3V TTL，三块板可直连 |
| 接线 | TX↔RX 交叉，必须共地 |
| 引脚 | 见接线文档（待写） |

按 F103 每 2 秒发 4 帧数据（约 49 字节）、每 500 ms 发 1 帧心跳（21 字节）估算，链路 A 每秒约 70 字节，占用率不到 1%。

## 2. 帧格式

```
+------+------+-----+------+-----+-----+-----------+-------+
| SOF0 | SOF1 | VER | TYPE | SEQ | LEN | PAYLOAD   | CRC16 |
| 0xA5 | 0x5A |  1  |  1   |  1  |  1  | LEN 字节  |   2   |
+------+------+-----+------+-----+-----+-----------+-------+
```

| 字段 | 长度 | 说明 |
|---|---|---|
| SOF | 2 | 固定 `0xA5 0x5A`。接收端失步后靠它重新找到帧边界 |
| VER | 1 | 协议版本，本文为 `0x01` |
| TYPE | 1 | 消息类型，见第 3 节 |
| SEQ | 1 | 发送序号，见第 4 节 |
| LEN | 1 | PAYLOAD 的字节数，范围 0～`TP_UART_MAX_PAYLOAD`（64） |
| PAYLOAD | LEN | 内容由 TYPE 决定，见第 5 节 |
| CRC16 | 2 | 校验范围是 VER 到 PAYLOAD 末尾，不含 SOF |

帧开销 8 字节，最长帧 72 字节。

### 2.1 字节序与数值

- 所有多字节字段都是**小端**，包括 CRC16。
- 发送端逐字节序列化，不允许把结构体直接 `memcpy` 到发送缓冲区。结构体的对齐和填充由编译器决定，F103、F407、ESP32 不保证一致。
- 不传 float。小数一律换成定点整数，缩放系数在第 6 节逐项写明。

### 2.2 CRC

算法为 CRC-16/CCITT-FALSE：

| 参数 | 值 |
|---|---|
| 多项式 | 0x1021 |
| 初值 | 0xFFFF |
| 输入/输出反转 | 否 |
| 结果异或 | 0x0000 |
| 校验值（ASCII `123456789`） | 0x29B1 |

SOF 不参与校验。SOF 是固定值，算进去不会多发现错误。

## 3. 消息类型（TYPE）

| 值 | 名称 | 链路 A 方向 | 链路 B 方向 | 是否需要应答 |
|---|---|---|---|---|
| 0x01 | HEARTBEAT | F103 → F407 | 双向 | 否 |
| 0x02 | DATA | F103 → F407 | F407 → ESP32 | 否 |
| 0x03 | CTRL_REQ | 不使用 | ESP32 → F407 | 是，回 CTRL_ACK |
| 0x04 | CTRL_ACK | 不使用 | F407 → ESP32 | 否 |
| 0x05 | ERROR | F103 → F407 | 双向 | 否 |

DATA 不需要应答。每 2 秒就有新数据，丢一帧的影响很小，加上应答和重传反而会让链路逻辑复杂很多。控制指令丢了用户会看到"没反应"，所以 CTRL_REQ 必须应答。

## 4. 序号（SEQ）

- 每个发送端在每条链路上维护一个 `uint8_t` 计数器，每发一帧加 1（所有 TYPE 共用），255 之后回到 0。上电初值为 0。
- 接收端记下上一帧的 SEQ。新帧的 `(SEQ - last - 1) mod 256` 就是中间丢掉的帧数，累加到 `seq_lost` 计数。
- 重传的 CTRL_REQ 也使用新的 SEQ。判断是否重复执行靠 `requestId`（见 5.3），不靠 SEQ。
- SEQ 不用来判断对端是否重启。2 秒一帧时 SEQ 约 8 分钟回绕一次，回绕和重启无法区分。重启由心跳里的 `uptime_s` 变小来判断。
- UART 上的 SEQ 只用于这一段链路。MQTT 消息里的 `sequence` 由 ESP32 自己生成，两者没有对应关系。F407 转发 F103 的数据时也使用自己的 SEQ。

## 5. PAYLOAD

### 5.1 HEARTBEAT（0x01）

所有发送端使用同一布局，固定 13 字节：

| 偏移 | 字段 | 类型 | 说明 |
|---|---|---|---|
| 0 | uptime_s | uint32 | 发送端上电后的秒数 |
| 4 | crc_err | uint16 | 本端在这条链路上收到的 CRC 错误帧数 |
| 6 | len_err | uint16 | LEN 超限、或 LEN 与布局不符的帧数 |
| 8 | seq_lost | uint16 | 按 SEQ 推算出的丢帧数 |
| 10 | uart_err | uint16 | 溢出（ORE）、噪声、帧错误等硬件错误次数 |
| 12 | flags | uint8 | 见下表 |

计数器都统计"本端从这条链路收到的数据"，到 0xFFFF 后停住，不回绕。F103 在一期不接收数据，这四个计数固定为 0。

flags 各位的含义：

| 位 | F103 发送时 | F407 发送时 | ESP32 发送时 |
|---|---|---|---|
| bit0 | 保留，填 0 | F103 在线 | MQTT 已连接 |
| bit1～7 | 保留，填 0 | 保留，填 0 | 保留，填 0 |

ESP32 把 F407 心跳里的 bit0 填到 MQTT 心跳的 `nodes.f103`，把 F407 自身是否在线填到 `nodes.f407`。

### 5.2 DATA（0x02）

```
| DEV (1) | QUALITY (1) | VALUE (n) |
```

- DEV 是 `tp_dev_t`，QUALITY 是 `tp_quality_t`。
- 一帧只放一个设备。这样和 ESP32 现有的 `msg_tank_data()`、`msg_hv_data()` 等按设备划分的函数一一对应。
- VALUE 的长度 n 由 DEV 决定（见第 6 节）。接收端必须检查 `LEN == 2 + n`，不相等就丢弃并累加 `len_err`。
- QUALITY 为 BAD 时 VALUE 各字段填 0，接收端不得使用这些值。不使用 -9999 之类的特殊值。

F407 转发 F103 的 DATA 时，PAYLOAD 原样转发，不修改 QUALITY，只重新组帧（使用自己的 SEQ、重新计算 CRC）。

### 5.3 CTRL_REQ（0x03）

| 偏移 | 字段 | 类型 | 说明 |
|---|---|---|---|
| 0 | dev | uint8 | `tp_dev_t` |
| 1 | key | uint8 | 控制项，见下表 |
| 2 | value | int32 | 目标值；不需要值的控制项填 0 |
| 6 | rid_len | uint8 | requestId 字节数，1～31 |
| 7 | request_id | rid_len 字节 | ASCII，不含结尾 `\0` |

总长 `7 + rid_len`，最长 38 字节。

| key | 名称 | MQTT key | 适用设备 | value |
|---|---|---|---|---|
| 0x01 | SET_RPM | `setRpm` | FAN | 目标转速，按 `tp_fan_rpm_check()` 校验 |
| 0x02 | RESET | `reset` | 待定 | 填 0 |

requestId 完整传给 F407，因为 AGENTS.md 要求 F407 的控制日志带 requestId。字符串会占 30 字节左右，但控制请求的频率很低，这点开销可以接受。

### 5.4 CTRL_ACK（0x04）

| 偏移 | 字段 | 类型 | 说明 |
|---|---|---|---|
| 0 | dev | uint8 | 原样带回 |
| 1 | key | uint8 | 原样带回 |
| 2 | code | uint16 | `tp_err_t`，0 表示执行成功 |
| 4 | value | int32 | 成功时为实际执行的值，失败时填 0 |
| 8 | rid_len | uint8 | 原样带回 |
| 9 | request_id | rid_len 字节 | 原样带回 |

### 5.5 ERROR（0x05）

| 偏移 | 字段 | 类型 | 说明 |
|---|---|---|---|
| 0 | code | uint16 | `tp_err_t` |
| 2 | dev | uint8 | 相关设备；与具体设备无关时填 0 |

用于上报节点自身的异常事件，例如传感器故障、规则触发进入故障状态。约束：

- 同一个 code 每秒最多发一次，避免故障时刷屏占满链路。
- 收到坏帧（CRC、长度错误）**不**回 ERROR 帧，只计数，由心跳带上去。坏帧的 SEQ 和 TYPE 都不可信，回错误也无法指明是哪一帧。
- 控制请求校验失败用 CTRL_ACK 返回错误码，不用 ERROR。

## 6. 设备数据布局（DATA 的 VALUE）

| DEV | 设备 | VALUE 布局 | n | 缩放 | ESP32 填入 |
|---|---|---|---|---|---|
| 1 TANK | 水位 | `level: uint16` | 2 | 0.1 %，范围 0～1000 | `TankValue.level = level / 10.0f` |
| 2 FAN | 风扇 | `rpm: uint16, target_rpm: uint16, stalled: uint8` | 5 | 1 rpm；stalled 为 0/1 | `FanValue` 对应字段 |
| 3 HV | 高压区距离 | `distance: uint16` | 2 | 1 mm，范围 20～4000 | `HvValue.distance = distance / 1000.0f`（m） |
| 4 INCUBATOR | 触摸 | `touched: uint8` | 1 | 0/1 | `IncubatorValue.touched` |
| 5 TILT | 倾斜 IMU | `q: int16×4, roll: int16, pitch: int16` | 12 | q 为 0.0001，角度为 0.1° | `TiltValue` 对应字段 |
| 6 CLIMATE（待新增） | 温湿度 | `temp: int16, humi: uint16` | 4 | 0.1 ℃，0.1 %RH | 待新增 `ClimateValue` |

说明：

- 缩放系数按 ESP32 发 JSON 时保留的小数位来定（`round1`、`round4`），UART 上不丢精度。
- DHT11 只能给出整数，但温湿度仍按 0.1 存，以后换 DHT22 或 SHT30 时布局不用改。
- 温度用有符号数，因为温室舱外可能低于 0 ℃。
- TILT 的 IMU 目前接在 ESP32 上（`esp32s3/src/sensors/imu.cpp`），一期不经过 UART。这里先定布局，以后如果 IMU 改接到 F407 就直接用。
- FAN 的数据由 F407 产生，只出现在链路 B。

### 6.1 数据质量的判定规则

采集端按下面的规则设置 QUALITY，三个节点和前端看到的是同一套含义：

| 情况 | QUALITY | VALUE |
|---|---|---|
| 本周期测量成功 | GOOD | 本次测量值 |
| 本周期测量失败，但连续失败不到 3 次 | UNCERTAIN | 沿用上一次的有效值 |
| 连续失败 3 次及以上，或上电后从未成功过 | BAD | 填 0 |

F103 各传感器状态对应的"失败"：

| 传感器 | 算作失败的状态 |
|---|---|
| DHT11 | `HUMITURE_NO_RESPONSE`、`HUMITURE_CHECKSUM_ERROR`、`HUMITURE_NODATA` |
| 超声波 | `DISTANCE_TIMEOUT`、`DISTANCE_OUT_OF_RANGE`、`DISTANCE_ERROR`、`DISTANCE_NODATA` |
| 水位 | ADC 读取失败 |
| 触摸 | 无失败状态，固定为 GOOD |

## 7. 时序

| 项目 | 取值 | 依据 |
|---|---|---|
| DATA 发送周期 | 2 s，每个设备一帧 | 验收标准 1 |
| HEARTBEAT 发送周期 | 500 ms | 见下 |
| 判定对端离线 | 连续 1.5 s 没有收到任何合法帧 | 3 个心跳周期，容忍偶发丢帧 |
| 控制应答超时 | 300 ms | 见下 |
| 控制请求重试 | 最多 2 次，总共 3 次 | 3 × 300 ms < 1 s，满足验收标准 3 |
| 字节间超时 | 10 ms | 72 字节的最长帧在 115200 下约 6.3 ms |

离线判定要满足验收标准 4：节点断开后，一个 MQTT 心跳周期（当前 `PUBLISH_INTERVAL_MS` 为 2 s）内前端显示离线。只靠周期发送赶不上，所以增加一条规则：**节点在线状态变化时，F407 立即发一帧 HEARTBEAT，ESP32 立即发一条 MQTT 心跳**，不等下一个周期。这样 F103 断开后，最晚约 1.5 s 加上传输时间前端就能看到离线。

任何合法帧（不只是心跳）都会刷新对端的在线时间。

## 8. 接收端规则

接收端用状态机逐字节解析：

```
找 SOF0 → 找 SOF1 → 读 VER..LEN → 读 PAYLOAD → 读 CRC → 校验
```

| 情况 | 处理 | 计数 |
|---|---|---|
| LEN > 64 | 丢弃，回到"找 SOF0" | len_err |
| CRC 不符 | 只丢掉当前 SOF0 这一个字节，从下一个字节重新找 SOF | crc_err |
| VER 不是 1 | 丢弃 | len_err |
| TYPE 未定义 | 丢弃 | len_err |
| LEN 与 TYPE/DEV 的布局不符 | 丢弃 | len_err |
| 一帧收到一半，超过 10 ms 没有新字节 | 复位状态机 | 不计 |
| 硬件错误（ORE、NE、FE） | 清标志，重新启动 DMA 接收 | uart_err |

CRC 失败时只丢一个字节，是因为当时认作帧头的 `A5 5A` 可能是上一帧数据里碰巧出现的字节，真正的帧头可能就在后面。

校验失败的帧一律不执行，也不转发。

### 8.1 控制请求去重

F407 保存最近 4 个已执行请求的 requestId 和执行结果。收到 requestId 重复的 CTRL_REQ 时，直接重发之前的 CTRL_ACK，不再执行一次。这样 ESP32 因为应答丢失而重试时，继电器或风扇不会被执行两次。

### 8.2 ESP32 侧的超时处理

3 次都没有收到 CTRL_ACK 时，ESP32 向 MQTT 发 `ctrl/ack`，`code` 填 `TP_ERR_UART_TIMEOUT`。

## 9. 发送端规则

- 每个 UART 只由一个所有者发送：F103 是主循环，F407 是每条链路各一个通信任务。其他任务把消息放进队列交给它。多个任务直接调用 `HAL_UART_Transmit` 会让两帧的字节交错在一起。
- 使用 DMA 发送。发送完成回调之前不得修改发送缓冲区。
- 中断里不发送。

## 10. 缓冲区

| 位置 | 方式 | 大小 | 依据 |
|---|---|---|---|
| F407 收链路 A | DMA 循环 + 空闲中断 | 256 B | 115200 下约 11.5 B/ms，能容忍解析任务约 20 ms 不处理 |
| F407 收链路 B | DMA 循环 + 空闲中断 | 512 B | 二期断线补传时流量会增大 |
| ESP32 收链路 B | Arduino `Serial` 的 RX 缓冲 | 1024 B | 调用 `setRxBufferSize()` 设置 |
| 发送端 | 一个静态帧缓冲 | 72 B | 最长帧 |

## 11. 新增错误码

`shared/tp_model.h` 已经把 2xxx 预留给 UART 链路，本文使用：

| 值 | 名称 | 用途 |
|---|---|---|
| 2001 | TP_ERR_UART_TIMEOUT | 控制请求 3 次都没有收到应答 |
| 2002 | TP_ERR_UART_CRC | 预留：一段时间内 CRC 错误率超过阈值时上报 |
| 2003 | TP_ERR_UART_LINK_DOWN | 预留：链路判定离线时写日志用 |

## 12. 示例

水位 65.0 %，质量 GOOD，SEQ 为 7：

```
A5 5A  01  02  07  04  01  00  8A 02  EC F5
SOF    VER TYPE SEQ LEN DEV QUA level  CRC16
```

- level = 650 = 0x028A，小端为 `8A 02`。
- CRC 计算范围是 `01 02 07 04 01 00 8A 02`，结果为 0xF5EC，小端为 `EC F5`。

## 13. 版本规则

- 增加、删除字段或修改布局、缩放系数时，VER 加 1。
- 只在保留位或保留的 TYPE、DEV、key 编号上新增定义时，VER 不变。
- 三块板子必须烧录同一 VER 的固件。版本不一致时帧会被丢弃，并在 F407 日志中记录。

## 14. 待确认

1. **温湿度没有设备编号**。需要在 `tp_model.h` 中新增 `TP_DEV_CLIMATE = 6`，同时修改 ESP32 的 `DEV_NAMES`、`device_data.h` 和前端 `type.ts`。设备字符串 ID 也要定（例如 `climate-01`）。
2. **RESET 控制项**：`CtrlReq` 的注释里提到了 `reset`，但 `key_allowed()` 目前只允许 `setRpm`。需要确定 reset 作用于哪个设备、做什么。
3. **光照和土壤湿度**：README 一期列了这两项，目前没有驱动。如果一期要做，需要分配设备编号并在第 6 节补上布局。
4. **继电器和 RGB LED** 的控制项还没定义，等 F407 执行器方案确定后补到 5.3 的 key 表。
5. **TILT 的数据来源**：IMU 一期是否一直留在 ESP32 上。
