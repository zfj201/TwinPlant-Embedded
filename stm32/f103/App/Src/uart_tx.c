#include "uart_tx.h"
#include <stddef.h>

#if (UART_TX_SLOT_COUNT & (UART_TX_SLOT_COUNT - 1)) != 0
#error "UART_TX_SLOT_COUNT must be a power of 2"
#endif

typedef struct {
    uint8_t len;                    /* 本帧实际长度 */
    uint8_t buf[TP_UART_MAX_FRAME]; /* 按最长帧分配，DMA 直接从这里读 */
} tx_slot_t;

static UART_HandleTypeDef *uart = NULL;
static tx_slot_t slots[UART_TX_SLOT_COUNT];

/* head、tail 一直递增，取槽位时 % UART_TX_SLOT_COUNT，head - tail 就是排队的帧数。
 * 2 的幂保证 uint8_t 回绕后取模结果仍然连续。 */
static volatile uint8_t head = 0; /* 下一个空槽，只有主循环写 */
static volatile uint8_t tail = 0; /* 正在发送的槽，在临界区里改 */
static volatile uint8_t busy = 0; /* DMA 是否正在发送 */
static uint8_t seq = 0;           /* 只有主循环写 */
static uart_tx_stats_t stats;

/* 保存并恢复 PRIMASK，主循环和中断里都能用 */
static inline uint32_t enter_critical(void)
{
    uint32_t primask = __get_PRIMASK();
    __disable_irq();
    return primask;
}

static inline void exit_critical(uint32_t primask)
{
    __set_PRIMASK(primask);
}

/* DMA 空闲且有帧排队时，启动 tail 处的帧。调用方必须已经进入临界区。
 * 主循环和 TxCplt 中断都会走到这里，不加临界区可能把同一帧启动两次。
 * 临界区内含 HAL_UART_Transmit_DMA()，约几微秒，远小于超声波捕获要求的 117 us。 */
static void kick_locked(void)
{
    while (!busy && head != tail) {
        tx_slot_t *slot = &slots[tail % UART_TX_SLOT_COUNT];
        busy = 1;
        if (HAL_UART_Transmit_DMA(uart, slot->buf, slot->len) == HAL_OK) {
            return;
        }
        /* 启动失败就丢掉这一帧，否则队列会一直卡在这里 */
        busy = 0;
        tail++;
        stats.hal_err++;
    }
}

void uart_tx_init(UART_HandleTypeDef *huart)
{
    uint32_t primask = enter_critical();
    uart = huart;
    head = 0;
    tail = 0;
    busy = 0;
    seq = 0;
    stats = (uart_tx_stats_t){0};
    exit_critical(primask);
}

uint8_t uart_tx_send(tp_msg_type_t type, const uint8_t *payload, uint8_t len)
{
    if (uart == NULL) {
        stats.build_err++;
        return 0;
    }

    /* tail 只会在中断里变大，这里读到旧值只会让判断更保守 */
    if ((uint8_t)(head - tail) >= UART_TX_SLOT_COUNT) {
        stats.dropped++;
        seq++; /* 丢弃的帧也占用序号，F407 才能统计到丢帧 */
        return 0;
    }

    /* head 处的槽不在 [tail, head) 范围内，DMA 不会读它，可以在临界区外直接写 */
    tx_slot_t *slot = &slots[head % UART_TX_SLOT_COUNT];
    uint16_t frame_len = tp_uart_build_frame(slot->buf, sizeof(slot->buf), type, seq, payload, len);
    if (frame_len == 0) {
        stats.build_err++;
        return 0;
    }
    slot->len = (uint8_t)frame_len;
    seq++;

    /* __disable_irq() 带内存屏障，保证帧写完之后中断才看得到新的 head */
    uint32_t primask = enter_critical();
    head++;
    kick_locked();
    exit_critical(primask);
    return 1;
}

void uart_tx_on_tx_done(UART_HandleTypeDef *huart)
{
    if (huart != uart) {
        return;
    }
    uint32_t primask = enter_critical();
    if (busy) {
        busy = 0;
        tail++;
        stats.sent++;
    }
    kick_locked();
    exit_critical(primask);
}

void uart_tx_on_error(UART_HandleTypeDef *huart)
{
    if (huart != uart) {
        return;
    }
    uint32_t primask = enter_critical();
    /* 接收出错也会进这个回调，但不影响发送，此时 gState 仍是 BUSY_TX。
     * 只有发送被 HAL 中止（gState 回到 READY）时才丢掉当前帧、接着发下一帧。 */
    if (busy && huart->gState == HAL_UART_STATE_READY) {
        busy = 0;
        tail++;
        stats.hal_err++;
        kick_locked();
    }
    exit_critical(primask);
}

void uart_tx_get_stats(uart_tx_stats_t *out)
{
    /* 中断里也会改 stats，复制时关中断，保证几个字段是同一时刻的值 */
    uint32_t primask = enter_critical();
    *out = stats;
    exit_critical(primask);
}
