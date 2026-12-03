#pragma once

// 没接 UART 之前，用模拟数据驱动 5 台设备。每台设备按自己的频率发 dev/{id}/data。
// 波形覆盖前端所有状态分支（阈值、滞回、堵转、触摸），规则见 docs/plan-protocol-v1-mock.md 2.3。
// loop() 每圈调用一次，不阻塞。MQTT 未连接时什么也不做，不消耗序号。
void mock_update(void);
