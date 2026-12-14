/*
 * F103 → F407 串口发送链路层。
 * 独占 huart 的发送：组帧、SEQ、8 个帧槽排队、DMA 逐帧发出。不关心 payload 内容。
 *
 *   uart_tx_send() ─▶ slots[head] ──▶ DMA 发 slots[tail] ──▶ TxCplt 中断 ──▶ 发下一帧
 *   （主循环调用）                                          （uart_tx_on_tx_done）
 */
#ifndef UART_TX_H
#define UART_TX_H

#include <stdint.h>
#include "main.h"
#include "tp_uart.h"

#define UART_TX_SLOT_COUNT 8 /* 帧槽数，必须是 2 的幂；最坏突发 6 帧 */

typedef struct {
    uint32_t sent;      /* 发送完成的帧数 */
    uint32_t dropped;   /* 队列满丢弃的帧数（仍占用 SEQ，F407 能看到跳号） */
    uint32_t build_err; /* 组帧失败次数，说明调用参数写错了 */
    uint32_t hal_err;   /* HAL 启动 DMA 失败或发送被中止的次数 */
} uart_tx_stats_t;

void    uart_tx_init(UART_HandleTypeDef *huart);                                 /* app_init() 里调用一次 */
uint8_t uart_tx_send(tp_msg_type_t type, const uint8_t *payload, uint8_t len);  /* 只在主循环调用；1 = 已入队，0 = 丢弃 */
void    uart_tx_on_tx_done(UART_HandleTypeDef *huart);                           /* HAL_UART_TxCpltCallback 里调用 */
void    uart_tx_on_error(UART_HandleTypeDef *huart);                             /* HAL_UART_ErrorCallback 里调用 */
void    uart_tx_get_stats(uart_tx_stats_t *out);                                 /* 读取统计，调试用 */

#endif /* UART_TX_H */
