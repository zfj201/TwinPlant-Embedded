/*
 * TwinPlant UART 帧编解码（F103 / F407 / ESP32-S3 共用），协议见 docs/uart_protocol_v1.md。
 * 只负责"数据 <-> 字节"，不依赖 HAL；SEQ 计数、发送队列、DMA 在各固件的链路层里。
 *
 * 帧格式（多字节字段均为小端）：
 *   +------+------+-----+------+-----+-----+-----------+-------+
 *   | SOF0 | SOF1 | VER | TYPE | SEQ | LEN | PAYLOAD   | CRC16 |
 *   | 0xA5 | 0x5A |  1  |  1   |  1  |  1  | LEN 字节  |   2   |
 *   +------+------+-----+------+-----+-----+-----------+-------+
 *   CRC 校验范围：VER 到 PAYLOAD 末尾，不含 SOF。
 *
 * DATA 的 PAYLOAD：DEV(1) QUALITY(1) VALUE(n)，n 由设备决定，见 TP_VAL_LEN_*。
 */
#ifndef TP_UART_H
#define TP_UART_H

#include <stdint.h>
#include "tp_model.h" /* tp_dev_t、tp_quality_t */

#ifdef __cplusplus
extern "C" {
#endif

/* ---------- 帧格式 ---------- */
#define TP_UART_SOF0        0xA5 /* 帧头 1 */
#define TP_UART_SOF1        0x5A /* 帧头 2 */
#define TP_UART_VER         1    /* 协议版本号，当前为 1 */
#define TP_UART_HDR_LEN     6    /* 帧头长度：SOF(2) VER TYPE SEQ LEN */
#define TP_UART_CRC_LEN     2    /* CRC 长度 */
#define TP_UART_MAX_PAYLOAD 64   /* payload 最大长度，超过视为坏帧 */
#define TP_UART_MAX_FRAME   (TP_UART_HDR_LEN + TP_UART_MAX_PAYLOAD + TP_UART_CRC_LEN) /* 最长帧 72，帧槽按它分配 */

/* ---------- 消息类型 TYPE ---------- */
typedef uint8_t tp_msg_type_t;
enum {
    TP_MSG_HEARTBEAT = 1, /* 心跳，周期发送，不应答 */
    TP_MSG_DATA,          /* 传感器数据，不应答 */
    TP_MSG_CTRL_REQ,      /* 控制请求 ESP32 → F407，需回 CTRL_ACK */
    TP_MSG_CTRL_ACK,      /* 控制应答 F407 → ESP32 */
    TP_MSG_ERROR          /* 节点异常事件 */
};

/* ---------- payload 长度 ---------- */
#define TP_HEARTBEAT_LEN     13 /* 心跳 payload 长度 */
#define TP_DATA_HDR_LEN      2  /* DATA 公共头：DEV + QUALITY */
#define TP_VAL_LEN_TANK      2  /* 水位 uint16，0.1 % */
#define TP_VAL_LEN_HV        2  /* 距离 uint16，mm */
#define TP_VAL_LEN_INCUBATOR 1  /* 触摸 uint8，0/1 */
#define TP_VAL_LEN_CLIMATE   4  /* 温度 int16 0.1 ℃ + 湿度 uint16 0.1 %RH */

/* ---------- 心跳 ---------- */
#define TP_HB_FLAG_PEER_ONLINE 0x01 /* flags bit0：F407 发表示 F103 在线，ESP32 发表示 MQTT 已连接 */

/* 只用于传参，发送时由 tp_pack_heartbeat() 逐字段写出，不能直接 memcpy */
typedef struct {
    uint32_t uptime_s; /* 上电秒数，变小说明对方重启 */
    uint16_t crc_err;  /* 收到的 CRC 错误帧数 */
    uint16_t len_err;  /* 收到的长度、版本、类型错误帧数 */
    uint16_t seq_lost; /* 按 SEQ 推算的丢帧数 */
    uint16_t uart_err; /* 硬件错误次数（ORE/NE/FE） */
    uint8_t  flags;    /* TP_HB_FLAG_* */
} tp_heartbeat_t;

/* ---------- CRC ---------- */
/* CRC-16/CCITT-FALSE，"123456789" 的结果是 0x29B1 */
uint16_t tp_crc16(const uint8_t *data, uint16_t len);

/* ---------- 组帧 ---------- */
/* 把 payload 组成整帧写进 buf，返回帧长（len + 8）；参数不合法返回 0，buf 不写入 */
uint16_t tp_uart_build_frame(uint8_t *buf,            /* 输出缓冲，通常直接传帧槽 */
                             uint16_t cap,            /* buf 大小 */
                             tp_msg_type_t type,      /* TP_MSG_* */
                             uint8_t seq,             /* 序号，由链路层维护 */
                             const uint8_t *payload,  /* tp_pack_*() 的输出，len 为 0 时可为 NULL */
                             uint8_t len);            /* payload 长度，0～64 */

/* ---------- payload 打包 ---------- */
/* 返回写入字节数，作为 tp_uart_build_frame() 的 len。q 为 BAD 时数值一律写 0 */
uint8_t tp_pack_heartbeat(uint8_t *out, const tp_heartbeat_t *hb);              /* 返回 13 */
uint8_t tp_pack_tank(uint8_t *out, tp_quality_t q, uint16_t level_x10);         /* 水位，0.1 %，返回 4 */
uint8_t tp_pack_hv(uint8_t *out, tp_quality_t q, uint16_t distance_mm);         /* 距离，mm，返回 4 */
uint8_t tp_pack_incubator(uint8_t *out, tp_quality_t q, uint8_t touched);       /* 触摸，非 0 写 1，返回 3 */
uint8_t tp_pack_climate(uint8_t *out, tp_quality_t q,
                        int16_t temp_x10, uint16_t humi_x10);                   /* 温湿度，0.1 ℃ / 0.1 %RH，返回 6 */

#ifdef __cplusplus
}
#endif

#endif /* TP_UART_H */
