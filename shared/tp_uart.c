#include "tp_uart.h"
#include <stddef.h>
#include <string.h>

/* ---------- 小端写入 ----------
 * 逐字节写，不 memcpy 结构体：结构体的对齐和填充由编译器决定，三块板不保证一致。
 * 返回写完之后的位置，方便连续写。 */
// 无符号16位小端写入，返回下一个空位置，方便接着写
static uint8_t *put_u16(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)(v & 0xFFu);
    p[1] = (uint8_t)(v >> 8);
    return p + 2;
}
// 有符号16位小端写入，按补码原样发，接收方再转回 int16_t
static uint8_t *put_i16(uint8_t *p, int16_t v)
{
    /* 有符号数按补码原样发，接收方再转回 int16_t */
    return put_u16(p, (uint16_t)v);
}
// 无符号32位小端写入
static uint8_t *put_u32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v & 0xFFu);
    p[1] = (uint8_t)((v >> 8) & 0xFFu);
    p[2] = (uint8_t)((v >> 16) & 0xFFu);
    p[3] = (uint8_t)(v >> 24);
    return p + 4;
}

/* DATA payload 的公共头：DEV + QUALITY */
static uint8_t *put_data_hdr(uint8_t *p, tp_dev_t dev, tp_quality_t q)
{
    p[0] = dev;
    p[1] = q;
    return p + TP_DATA_HDR_LEN;
}

/* ---------- CRC ---------- */
uint16_t tp_crc16(const uint8_t *data, uint16_t len)
{
    /* 逐位计算，不用 512 B 的查表：每秒约 100 B 的流量，速度够用，省 Flash */
    uint16_t crc = 0xFFFFu;
    for (uint16_t i = 0; i < len; i++) {
        crc ^= (uint16_t)data[i] << 8;
        for (uint8_t bit = 0; bit < 8; bit++) {
            crc = (crc & 0x8000u) ? (uint16_t)((crc << 1) ^ 0x1021u) : (uint16_t)(crc << 1);
        }
    }
    return crc;
}

/* ---------- 组帧 ---------- */
/*
buf: 准备好的空数组
cap: buf 的容量
type: 消息类型
seq: 序号，0~255，接收方按 SEQ 推算丢帧数
payload: 数据区，长度 len
返回值：实际写入的帧长度，0 表示参数错误
*/
uint16_t tp_uart_build_frame(uint8_t *buf, uint16_t cap, tp_msg_type_t type, uint8_t seq,
                             const uint8_t *payload, uint8_t len)
{
    const uint16_t frame_len = (uint16_t)(TP_UART_HDR_LEN + len + TP_UART_CRC_LEN);

    if (buf == NULL || len > TP_UART_MAX_PAYLOAD || cap < frame_len ||
        (len > 0 && payload == NULL) ||
        type < TP_MSG_HEARTBEAT || type > TP_MSG_ERROR) {
        return 0;
    }

    buf[0] = TP_UART_SOF0;
    buf[1] = TP_UART_SOF1;
    buf[2] = TP_UART_VER;
    buf[3] = type;
    buf[4] = seq;
    buf[5] = len;
    if (len > 0) {
        // 把 payload 里的 len 个字节，原封不动复制粘贴到 buf 数组第 6 格往后的位置。
        memcpy(&buf[TP_UART_HDR_LEN], payload, len);
    }

    /* 校验范围 VER..PAYLOAD，不含 SOF：SOF 是固定值，算进去不会多发现错误 */
    const uint16_t crc = tp_crc16(&buf[2], (uint16_t)(TP_UART_HDR_LEN - 2 + len));
    put_u16(&buf[TP_UART_HDR_LEN + len], crc);

    return frame_len;
}

/* ---------- payload 打包 ---------- */
uint8_t tp_pack_heartbeat(uint8_t *out, const tp_heartbeat_t *hb)
{
    uint8_t *p = out;
    p = put_u32(p, hb->uptime_s);
    p = put_u16(p, hb->crc_err);
    p = put_u16(p, hb->len_err);
    p = put_u16(p, hb->seq_lost);
    p = put_u16(p, hb->uart_err);
    *p++ = hb->flags;
    return (uint8_t)(p - out); /* TP_HEARTBEAT_LEN */
}

uint8_t tp_pack_tank(uint8_t *out, tp_quality_t q, uint16_t level_x10)
{
    const uint8_t bad = (q == TP_QUALITY_BAD);
    uint8_t *p = put_data_hdr(out, TP_DEV_TANK, q);
    p = put_u16(p, bad ? 0u : level_x10);
    return (uint8_t)(p - out); /* TP_DATA_HDR_LEN + TP_VAL_LEN_TANK */
}

uint8_t tp_pack_hv(uint8_t *out, tp_quality_t q, uint16_t distance_mm)
{
    const uint8_t bad = (q == TP_QUALITY_BAD);
    uint8_t *p = put_data_hdr(out, TP_DEV_HV, q);
    p = put_u16(p, bad ? 0u : distance_mm);
    return (uint8_t)(p - out);
}

uint8_t tp_pack_incubator(uint8_t *out, tp_quality_t q, uint8_t touched)
{
    const uint8_t bad = (q == TP_QUALITY_BAD);
    uint8_t *p = put_data_hdr(out, TP_DEV_INCUBATOR, q);
    *p++ = (!bad && touched) ? 1u : 0u; /* 非 0 一律写 1，接收方只认 0/1 */
    return (uint8_t)(p - out);
}

uint8_t tp_pack_climate(uint8_t *out, tp_quality_t q, int16_t temp_x10, uint16_t humi_x10)
{
    const uint8_t bad = (q == TP_QUALITY_BAD);
    uint8_t *p = put_data_hdr(out, TP_DEV_CLIMATE, q);
    p = put_i16(p, bad ? 0 : temp_x10);
    p = put_u16(p, bad ? 0u : humi_x10);
    return (uint8_t)(p - out);
}
