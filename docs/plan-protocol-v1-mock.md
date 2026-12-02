# 下一阶段规划：协议 V1 + Mock 数据驱动 3D 场景

状态：草案，待确认。确认后第 2 节整理成正式的 `docs/protocol-v1.md`，并同步到 `shared/tp_model.h`、ESP32 的 `config/mqtt_schema.h` 和前端 `src/services/mqtt/type.ts`。

### 定义放在哪里

协议分三层，各自的定义放在各自的位置：

| 内容 | 位置 | 使用者 |
|---|---|---|
| 应用层数据模型：错误码、`quality` 枚举、控制项取值范围、设备数字编号 | `shared/tp_model.h` | F103、F407、ESP32 共用；前端在 `type.ts` 手写同一份 |
| MQTT 专属：topic 格式串、`type` 字符串、JSON 字段名、设备字符串 ID、协议版本 `ver` | ESP32 的 `config/mqtt_config.h` 和 `config/mqtt_schema.h`；前端的 `services/mqtt/config.ts` 和 `type.ts` | 只有 ESP32 的 MQTT 层和前端。规范以 `docs/protocol-v1.md` 为准 |
| UART 帧：帧头、长度、CRC、帧类型、独立的帧版本号 | `shared/tp_uart.h`，设计 UART 时再写 | 三块板共用，本阶段不做 |

`shared/tp_model.h` 只放跨层都要用的东西。设备字符串 ID 只出现在 topic 和 JSON 里，所以不放进去。设备数字编号放在 `tp_model.h`，如果设计 UART 时觉得更适合 `tp_uart.h`，到时再挪。

## 0. 现状与目标

已完成：

- ESP32：Wi-Fi 状态机、MQTT 连接与退避重连、遗嘱（`gw/{gwId}/status`）、每 2 s 发布 `gw/{gwId}/data`（uptime、free_heap）、订阅 `dev/+/ctrl/req`（只打印）。
- 前端：MQTT 连接与重连、连接状态 store、`sendControl()`（QoS 0、不排队）、GLB 加载显示。`handler.ts` 只解析不分发；`three/devices/*`、`DeviceRegistry`、`LampController` 是空文件；调试页表格有列没数据。

本阶段目标：在不接 STM32 的情况下，由 ESP32 发 mock 数据，跑通“上报 → 前端状态 → 3D 动效 / 调试表”和“控制请求 → 应答 → 反馈”两条链路。之后接 UART 时只替换数据来源，协议、前端都不改。

范围内设备：`tank-01`、`fan-01`、`hv-01`、`incubator-01`、`tilt-01`。`agv-01` 完全由前端驱动，不走 MQTT。

## 1. 先拍板的几件事（括号内是默认方案）

| # | 问题 | 默认方案 | 理由 |
|---|---|---|---|
| D1 | `gw/{gwId}/data` 是否改名 | 改成 `gw/{gwId}/heartbeat`，`type: "heartbeat"` | 它实际承担心跳，名字和类型对齐后前端按 topic 分发更清楚。两端各改一行 |
| D2 | 报警状态（灯色、动效）谁来判 | 一期前端按 `scene-contract.json` 的 `stateRules` 判，设备只报原始值 | 阈值和滞回已经写在契约里；F407 的本地规则（蜂鸣器、继电器）以后另做，两边阈值共用同一份数字 |
| D3 | 培养舱“触摸”来源 | 设备上报 `touched`（mock 随机触发），前端点击只选中设备、打开详情 | 状态只有一个来源。以后换成 TTP223 时前端不改 |
| D4 | 高压笼 `distance` 来源 | 本阶段由 mock 上报 | AGV 距离判定是纯前端逻辑，可以晚点加，作为第二个数据源 |
| D5 | 设备时间戳 | ESP32 用 SNTP 对时，`timestamp` 为 Unix 毫秒；未对时前填 0 | 调试表要算“延迟”。现在用的 `millis()` 无法和浏览器时间比较 |
| D6 | `sequence` 计数范围 | 按 deviceId 各自计数，重启归零 | 前端按设备检测丢包；序号变小即判定为设备重启 |

## 2. 协议 V1 草案

### 2.1 Topic 总表

前缀 `twin-plant-zfj`，下表省略前缀。

| Topic | 方向 | 发布者 | QoS | retain | 频率 | 用途 |
|---|---|---|---|---|---|---|
| `gw/{gwId}/status` | 上行 | ESP32 / broker 遗嘱 | 1 | 是 | 上线、掉线各一次 | 网关在线/离线（已有） |
| `gw/{gwId}/heartbeat` | 上行 | ESP32 | 0 | 否 | 2 s | 网关心跳 + 下游节点状态（由 `gw/data` 改名） |
| `gw/{gwId}/error` | 上行 | ESP32 | 0 | 否 | 出错时 | 不属于某次控制的错误（JSON 解析失败、UART CRC 错误计数等） |
| `dev/{deviceId}/data` | 上行 | ESP32（mock，以后是 F407 转发） | 0 | 否 | 按设备，见 2.3 | 设备数据 |
| `dev/{deviceId}/ctrl/req` | 下行 | 前端 | 0 | 否 | 按需 | 控制请求（已有） |
| `dev/{deviceId}/ctrl/ack` | 上行 | ESP32（mock，以后是 F407） | 0 | 否 | 每个请求一条 | 控制应答，带回 `requestId` |

前端订阅：`gw/+/status`、`gw/+/heartbeat`、`gw/+/error`、`dev/+/data`、`dev/+/ctrl/ack`。
ESP32 订阅：`dev/+/ctrl/req`（已有）。

控制请求保持 QoS 0：断线期间的指令不补发，避免重连后执行过期操作。

### 2.2 消息信封

所有消息都是 JSON，公共字段：

| 字段 | 类型 | 说明 |
|---|---|---|
| `ver` | number | 协议版本，当前 1。版本不符直接丢弃并计数 |
| `type` | string | `status` / `heartbeat` / `data` / `ctrl_req` / `ctrl_ack` / `error` |
| `deviceId` | string | 设备 ID；网关自己的消息填 gatewayId |
| `gatewayId` | string | 经由哪个网关。前端用它把设备挂到网关下，网关离线时其下设备一起离线 |
| `timestamp` | number | Unix 毫秒。设备未对时填 0，前端延迟列显示“—” |
| `sequence` | number | 按 deviceId 计数的序号 |
| `quality` | string | `good` / `uncertain` / `bad`，上行数据必填 |
| `src` | string | `mock` / `sensor`。mock 阶段固定 `mock`，方便调试表区分，接真实数据后不用删 |
| `value` | any | 业务数据，结构按 type 和设备定义 |

AGENTS.md §6 要求“每条消息都包含 quality”。控制请求、状态消息带 quality 没有意义，建议改成“上行数据消息必须包含 quality”，确认后同步修改那一句。

`status` 的遗嘱 payload 是连接时固定下来的，不带 `timestamp`、`sequence`（现有实现已经这样做）。

### 2.3 各设备 `data.value`

| deviceId | value 结构 | 频率 | mock 规律（覆盖所有状态分支） |
|---|---|---|---|
| `tank-01` | `{ "level": 62.5 }`，% 0–100 | 0.5 Hz | 60 s 周期正弦，35 ↔ 90，依次穿过 70 / 80 / 75 |
| `fan-01` | `{ "rpm": 1180, "targetRpm": 1200, "stalled": false }` | 5 Hz | rpm 一阶惯性追 targetRpm（时间常数约 1.5 s）；每约 2 分钟模拟一次堵转 5 s |
| `hv-01` | `{ "distance": 2.1 }`，m | 10 Hz | 20 s 周期三角波，4.0 ↔ 0.8，穿过 2.5 / 1.2 |
| `incubator-01` | `{ "touched": false }` | 状态变化时立即发 + 每 2 s 一次 | 每 30–60 s 随机触摸一次；10 s 后或收到 `reset` 复位 |
| `tilt-01` | `{ "q": [w, x, y, z], "roll": 3.2, "pitch": -1.5 }`，角度为度 | 25 Hz（mock 可先 20 Hz） | roll = 18·sin(0.5t)，pitch = 12·sin(0.3t)，合成倾角会穿过 10 / 15 |

`tilt-01` 的 `q` 用芯片坐标系原样上报，坐标映射和零位校准在前端做（见 `scene-contract.json` 的 `imuToScene`），这样换安装方向不用改固件。

### 2.4 网关心跳 `heartbeat.value`

```json
{ "uptimeS": 1234, "freeHeap": 182340, "rssi": -58, "nodes": { "f407": "mock", "f103": "mock" } }
```

`nodes` 用于验收标准 4（任一节点断开，一个心跳周期内显示离线）。接入 UART 后取值 `online` / `offline`，由 ESP32 根据 F407 的 UART 心跳判断。

### 2.5 控制请求与应答

请求（前端 → `dev/fan-01/ctrl/req`）：

```json
{ "ver": 1, "type": "ctrl_req", "deviceId": "fan-01", "requestId": "lx2k9f-3a1b2c",
  "timestamp": 1718000000000, "sequence": 17, "key": "setRpm", "value": 1200 }
```

现有 `command.ts` 只需把 `type: "ctrl"` 改成 `ctrl_req`，再补 `sequence`。

应答（ESP32 → `dev/fan-01/ctrl/ack`）：

```json
{ "ver": 1, "type": "ctrl_ack", "deviceId": "fan-01", "gatewayId": "esp32-...",
  "requestId": "lx2k9f-3a1b2c", "timestamp": 1718000000120, "sequence": 88,
  "key": "setRpm", "value": 1200, "code": 0, "msg": "ok" }
```

`code` 为 0 表示设备已接受并开始执行，执行效果看后续 `data`（例如 rpm 爬升到 1200）。

一期控制项：

| deviceId | key | value | 校验 |
|---|---|---|---|
| `fan-01` | `setRpm` | 0–1800，步长 100 | 越界或不在步长上返回 1005 |
| `incubator-01` | `reset` | 无（填 `null`） | 未触摸时也返回 0 |

mock 构建额外支持调试指令（只在 `TP_MOCK` 下编译）：`mock.silence`，value 为秒数，让该设备停发数据 N 秒，用来测离线判定，不用拔网线。

### 2.6 错误码（三套固件 + 前端共用）

| code | 名称 | 场景 |
|---|---|---|
| 0 | OK | |
| 1001 | BAD_JSON | 控制请求 JSON 解析失败（此时拿不到 requestId，走 `gw/{gwId}/error`） |
| 1002 | BAD_VERSION | `ver` 不支持 |
| 1003 | UNKNOWN_DEVICE | deviceId 不存在 |
| 1004 | UNKNOWN_KEY | 该设备不支持这个 key |
| 1005 | OUT_OF_RANGE | 数值越界 |
| 1006 | INVALID_STATE | 当前状态不允许执行（例如设备故障中） |
| 1007 | DEVICE_OFFLINE | 下游节点离线（接 UART 后才会出现） |
| 2xxx | 预留 | UART 链路（CRC、超时） |

错误码同时用于 UART 层和 MQTT 层：F407 校验失败时返回它，ESP32 原样放进 `ctrl/ack.code`，不做映射。C 端定义放 `shared/tp_model.h`，前端在 `type.ts` 维护同一张表，改动时两处一起改。

## 3. ESP32 侧任务

1. **协议常量**：
   - 新建 `shared/tp_model.h`，放错误码、`quality` 枚举、设备数字编号、控制项取值范围（如风扇 rpm 0–1800、步长 100）。esp32s3 在 `platformio.ini` 里用 `-I../shared` 引用它，不要用相对路径 `#include "../../shared/..."`（仓库路径含空格）。
   - `config/mqtt_config.h` 增加 heartbeat、error、ctrl/ack 三个 topic 格式串。
   - 新建 `config/mqtt_schema.h`，放 `type` 字符串、JSON 字段名、协议版本 `ver` 和设备字符串 ID（`tank-01` 等）。
   - 改动 `shared/` 后三个工程都要编译（AGENTS 第 1 节）。
2. **SNTP**：Wi-Fi 连上后 `configTime()`，提供 `device_now_ms()`，未对时返回 0。时间戳是 `uint64_t`，格式化用 `%llu`。
3. **按设备的序号**：`device_next_sequence(device_index)`，替换现在的全局计数。
4. **mock 模块** `src/mock/mock_devices.{h,cpp}`：每个设备一个状态结构和独立的发送定时器，`mock_update(now)` 在 `loop()` 里调用，不阻塞。用 `-DTP_MOCK=1` 开关。它产出的数据结构与以后 UART 桥接产出的一致，切换时只换来源。
5. **发布**：每个设备一个编码函数，统一由 `publish_envelope()` 拼公共字段。tilt 的 payload 约 200 字节，在 512 字节缓冲内。
6. **控制处理**：
   - PubSubClient 的回调拿到的 payload 指向它内部的缓冲区，在回调里 publish 会覆盖这块内存。所以回调里只把 topic 中的 deviceId 和 payload 复制进一个小队列，由 `loop()` 取出处理并发应答。
   - 解析 JSON 建议引入 ArduinoJson 7（理由：控制请求要可靠解析，手写解析容易出错；服务于验收标准 3）。发布仍可用 snprintf。
   - 按 2.5 的表校验，合法的作用到 mock 状态（fan 的 targetRpm、incubator 复位），然后发 `ctrl/ack`。
7. **速率**：mock 全开约 40 条/秒。先在公共 broker 上观察是否被限流，不行就把 tilt 降到 10 Hz、hv 降到 5 Hz。
8. **安全**：公共 broker 无鉴权，任何人都能往 `ctrl/req` 发消息。mock 阶段可以接受；接真实继电器前必须换成自建 EMQX，并配账号和 ACL（这一点 `mqtt_config.h` 里已有注释）。

## 4. 前端侧任务

### 4.1 消息管线

```
MQTT message
  → handler.ts：保留现有做法，用 payload 里的 id 拼出期望 topic 再和实际 topic 比对
  → 都匹配不上（id 不一致、缺字段、未知 topic）或校验 ver / type 失败：不进入状态，只记一条 invalid 报文
  → packets store（调试表）
  → devices store / gateways store（状态）
  → pending 控制表（按 requestId 匹配 ctrl_ack）
```

现有 `switch` 需要补一个 `default` 分支，把不匹配的消息交给 packets store 记为 invalid。否则这类消息会被静默丢掉，调试时看不到。

### 4.2 Store

- **`stores/devices.ts`**：每个设备 `{ value, lastSeen, online, gatewayId, lastSeq, lostCount, quality }`。
  - 1 s 定时检查：`now - lastSeen > 6 s`（契约 `offline.heartbeatTimeoutSec`）判离线。
  - 网关 `status=offline` 或心跳超时时，它下面的设备立即判离线。
  - 离线保留 `value`，只改 `online`。
- **`stores/gateways.ts`**：gatewayId → status、最近心跳、nodes。Header 里的 EMQX 状态和延迟从 `connection` store 取，替换现在写死的值。
- **`stores/packets.ts`**：调试报文环形缓冲，上限 2000 条。tilt 每秒 25 条，所以：
  - 行对象 `Object.freeze`，数组用 `shallowRef`，避免深层响应式；
  - 收到消息只往缓冲里写，表格按 4 Hz 刷新；
  - 暂停时继续计数但不入表；导出为 JSON 文件。
  这些是验收标准 1（24 小时内存不明显增长）的前提。

### 4.3 状态规则（纯函数，3D 和侧边栏共用）

`three/devices/rules.ts` 输入当前 value、上一次状态、在线标志，输出视觉状态 `{ lamp, fx: {...} }`。滞回要用到上一次状态，所以不能只看当前值。

| 设备 | 规则（来自契约） | 动效 |
|---|---|---|
| tank-01 | ≥80 RED，≤75 才恢复；≥70 AMBER；否则 GREEN | 水柱 scaleY、水面/浮球/游标 translateY 跟随 level；RED 时灯塔旋转、水色变暖 |
| fan-01 | stalled → RED；否则 GREEN | 叶片角速度 ∝ rpm；rpm>900 显示模糊盘；飘带、风向袋形态键 = rpm/1800；气流 UV 滚动 |
| hv-01 | ≤1.2 RED_BLINK；≤2.5 AMBER；否则 GREEN | AMBER：警戒环呼吸、栅条自下而上点亮；RED：护盾 scale 0→1、电弧显示 |
| incubator-01 | touched → RED；否则 GREEN | 手印浮现后 3 s 淡出；陀螺减速到 0，复位后恢复 20 / -12 rpm |
| tilt-01 | 倾角 ≥15 RED_BLINK（≤13 恢复，300 ms 去抖）；≥10 AMBER（≤8 恢复） | q 映射到 three 坐标、乘 q0⁻¹，分解为外环 rotation.x、内环 rotation.z；角度弧、角柱灯带变色；钢球、气泡由前端计算 |
| 任意设备离线 | OFFLINE（灰灯） | 运动部件减速停下，数值保留，标签显示“离线 · 最后更新 hh:mm:ss” |

### 4.4 3D 驱动层

- **`DeviceRegistry`**：加载完成后按 `DEV_*` 节点的 `userData.deviceId` 找到设备根节点，为每个设备创建 driver。
- **driver 接口**：`setTarget(value, visual)` 在收到数据时调用，只记录目标值；`update(dt)` 在每帧调用，做插值（level、rpm、distance 用指数平滑，四元数用 slerp）。这样 0.5 Hz 的水位和 25 Hz 的倾角画面都是连续的。
- **`LampController`**：统一处理 6 种灯态，RED_BLINK 按 2 Hz 闪烁，材质用 `MAT_Lamp_<id>`。
- **Vue → three 的桥**：`ThreeStage.vue` 用 `watch` 监听 devices store，调用 `engine.applyDeviceState(id, value, visual)`。渲染循环里不读响应式对象。

### 4.5 调试表字段

在现有列的基础上补齐取值规则，并加一列“错误码”：

| 列 | 取值 |
|---|---|
| 时间 | 前端收到（或发出）的本地时间，`HH:mm:ss.SSS` |
| 方向 | 上行 = 设备 → Web；下行 = Web → 设备 |
| 链路段 | 由 topic 和 `src` 推出：mock 阶段 `ESP32(mock) → Web`；网关消息 `ESP32 → Web`；控制请求 `Web → ESP32`；接 UART 后 `F407 → ESP32 → Web` |
| 设备 | `deviceId` |
| 类型 | `type`；解析或校验失败显示 `invalid` |
| seq | `sequence`；与上一条相比有跳号时标红，并在详情里显示丢了几条 |
| 延迟 | 上行数据：收到时间 − `timestamp`（依赖 SNTP，两端时钟有偏差，只作参考）；ctrl_ack：与对应请求的往返时间（只用浏览器时钟，可信）；未对时显示“—” |
| 质量 | `quality` + `src`，例如 `good · mock` |
| 错误码 | `code`（ctrl_ack、error 才有），非 0 标红 |
| payload | `value` 的紧凑 JSON |

右侧详情：完整 topic、QoS、retain 标志、字节数、格式化的原始 JSON、`requestId`，点击可跳到配对的请求或应答。

“仅错误”筛选：`type` 为 `error` 或 `invalid`，或 `code` 非 0，或 seq 跳号，或控制超时。

### 4.6 控制闭环

- `sendControl()` 发出后在 pending 表里登记 `requestId → { sentAt, deviceId, key }`，返回的 Promise 在收到应答时 resolve，3 s 超时 reject。
- 设备详情面板：风扇转速滑块（0–1800，步长 100）、培养舱“复位”按钮；按钮显示 发送中 → 已执行 / 被拒绝（错误码）/ 超时。
- 调试表里请求和应答各占一行，用 `requestId` 关联。

## 5. 里程碑与顺序

调试表排在最前面：后面每一步都靠它来看数据对不对。

| # | 内容 | 完成标志 |
|---|---|---|
| M0 | 协议 V1 定稿：`docs/protocol-v1.md`、`shared/tp_model.h`、ESP32 `config/mqtt_schema.h`、前端 `type.ts` | 错误码、设备编号在 `tp_model.h` 和 `type.ts` 一致；topic 和字段名在 `mqtt_config.h` / `mqtt_schema.h` 和前端 `config.ts` / `type.ts` 一致；D1–D6 已确认 |
| M1 | ESP32 mock 发布 5 台设备 + 心跳；前端 handler 路由 + packets store + 调试表 | 调试表能看到全部 topic，seq 连续，延迟有值；用 MQTTX 旁路订阅核对 payload |
| M2 | devices / gateways store、离线判定，左侧设备列表、右侧设备详情显示实时值 | 用 `mock.silence` 停发一台设备，6 s 内显示离线并保留数值；断开 ESP32 电源，遗嘱触发后整组离线 |
| M3a | LampController + tank + fan 驱动 | 水位穿越 70/80/75 时灯色正确，滞回正确；风扇转速平滑变化 |
| M3b | hv + incubator 驱动 | 两级预警动效正确；触摸后手印、陀螺停转，10 s 后恢复 |
| M3c | tilt 驱动（坐标映射、零位、万向节分解） | 画面无抖动；倾角报警的去抖和滞回正确 |
| M4 | 控制闭环：setRpm、reset，pending 表、超时、错误码 | 越界值返回 1005 并在界面提示；往返时间 < 1 s |
| M5 | 稳定性：mock 连续跑 24 h；Wi-Fi 断开恢复；页面内存 | 堆内存曲线平稳；30 s 内恢复上报；结果写入 `docs/` 测试记录 |

M3a 到 M3c 互相独立，可以并行，也可以调换顺序。M4 只依赖 M2。

## 6. 风险

- **公共 broker**：可能限流，topic 可能被其他人订阅或发布。mock 阶段可以接受，接继电器前必须换自建 EMQX。
- **25 Hz 倾角数据**：同时压在调试表和 Vue 响应式上。4.2 的环形缓冲和节流刷新必须一开始就做，后补要返工。
- **时钟偏差**：上行延迟依赖两端都对过时，只能当参考值；验收标准 3 用控制往返时间衡量。
- **构建环境**：`esp32s3/platformio.ini` 当前启用的是 `esp32c3` 环境，S3 环境被注释掉了。上 S3 板前记得切回来。
