#include "can_drv.h"

#include <string.h>

#include "board.h"

static CAN_HandleTypeDef hcan1;
static QueueHandle_t irq_rx_queue;
static TaskHandle_t irq_tx_task;
static volatile uint32_t rx_dropped;
static volatile uint32_t bus_off_irqs;

void HAL_CAN_MspInit(CAN_HandleTypeDef *h)
{
    if (h->Instance != CAN1) {
        return;
    }
    __HAL_RCC_CAN1_CLK_ENABLE();
    __HAL_RCC_GPIOD_CLK_ENABLE();

    GPIO_InitTypeDef g = {0};
    g.Pin = CAN_RX_PIN | CAN_TX_PIN;
    g.Mode = GPIO_MODE_AF_PP;
    /* Pull-up keeps RX recessive if no transceiver is fitted, so the
     * controller can still leave init mode (it waits for 11 recessive bits). */
    g.Pull = GPIO_PULLUP;
    g.Speed = GPIO_SPEED_FREQ_VERY_HIGH;
    g.Alternate = CAN_GPIO_AF;
    HAL_GPIO_Init(CAN_GPIO_PORT, &g);
}

bool can_drv_open(const canp_bit_timing_t *bt, bool silent_loopback)
{
    if (hcan1.State == HAL_CAN_STATE_LISTENING) {
        (void)HAL_CAN_Stop(&hcan1);
    }

    hcan1.Instance = CAN1;
    hcan1.Init.Prescaler = bt->prescaler;
    hcan1.Init.Mode = silent_loopback ? CAN_MODE_SILENT_LOOPBACK : CAN_MODE_NORMAL;
    /* HAL encodes n tq as (n - 1) << field position, same as CAN_BS1_xTQ etc. */
    hcan1.Init.SyncJumpWidth = (uint32_t)(bt->sjw - 1u) << CAN_BTR_SJW_Pos;
    hcan1.Init.TimeSeg1 = (uint32_t)(bt->bs1 - 1u) << CAN_BTR_TS1_Pos;
    hcan1.Init.TimeSeg2 = (uint32_t)(bt->bs2 - 1u) << CAN_BTR_TS2_Pos;
    hcan1.Init.TimeTriggeredMode = DISABLE;
    hcan1.Init.AutoBusOff = ENABLE;
    hcan1.Init.AutoWakeUp = DISABLE;
    hcan1.Init.AutoRetransmission = ENABLE;
    hcan1.Init.ReceiveFifoLocked = DISABLE;
    hcan1.Init.TransmitFifoPriority = ENABLE; /* send in request order */

    if (HAL_CAN_Init(&hcan1) != HAL_OK) {
        return false;
    }

    /* Accept every standard and extended frame into FIFO0; canproto filters. */
    CAN_FilterTypeDef f = {0};
    f.FilterBank = 0;
    f.FilterMode = CAN_FILTERMODE_IDMASK;
    f.FilterScale = CAN_FILTERSCALE_32BIT;
    f.FilterFIFOAssignment = CAN_RX_FIFO0;
    f.FilterActivation = ENABLE;
    f.SlaveStartFilterBank = 14;
    if (HAL_CAN_ConfigFilter(&hcan1, &f) != HAL_OK) {
        return false;
    }

    return HAL_CAN_Start(&hcan1) == HAL_OK;
}

bool can_drv_send(const canp_frame_t *f)
{
    if (HAL_CAN_GetTxMailboxesFreeLevel(&hcan1) == 0u) {
        return false;
    }
    CAN_TxHeaderTypeDef h = {0};
    if (f->ext) {
        h.ExtId = f->id;
        h.IDE = CAN_ID_EXT;
    } else {
        h.StdId = f->id;
        h.IDE = CAN_ID_STD;
    }
    h.RTR = f->rtr ? CAN_RTR_REMOTE : CAN_RTR_DATA;
    h.DLC = f->dlc;
    h.TransmitGlobalTime = DISABLE;

    uint32_t mailbox;
    return HAL_CAN_AddTxMessage(&hcan1, &h, (uint8_t *)f->data, &mailbox) == HAL_OK;
}

bool can_drv_recv(canp_frame_t *f)
{
    if (HAL_CAN_GetRxFifoFillLevel(&hcan1, CAN_RX_FIFO0) == 0u) {
        return false;
    }
    CAN_RxHeaderTypeDef h;
    memset(f, 0, sizeof(*f));
    if (HAL_CAN_GetRxMessage(&hcan1, CAN_RX_FIFO0, &h, f->data) != HAL_OK) {
        return false;
    }
    f->ext = (h.IDE == CAN_ID_EXT);
    f->id = f->ext ? h.ExtId : h.StdId;
    f->rtr = (h.RTR == CAN_RTR_REMOTE);
    f->dlc = (uint8_t)(h.DLC > 8u ? 8u : h.DLC);
    return true;
}

bool can_drv_tx_free(void)
{
    return HAL_CAN_GetTxMailboxesFreeLevel(&hcan1) > 0u;
}

bool can_drv_start_irq(QueueHandle_t rx_queue, TaskHandle_t tx_task)
{
    irq_rx_queue = rx_queue;
    irq_tx_task = tx_task;
    HAL_NVIC_SetPriority(CAN1_RX0_IRQn, CAN_IRQ_PRIORITY, 0u);
    HAL_NVIC_SetPriority(CAN1_TX_IRQn, CAN_IRQ_PRIORITY, 0u);
    HAL_NVIC_SetPriority(CAN1_SCE_IRQn, CAN_IRQ_PRIORITY, 0u);
    HAL_NVIC_EnableIRQ(CAN1_RX0_IRQn);
    HAL_NVIC_EnableIRQ(CAN1_TX_IRQn);
    HAL_NVIC_EnableIRQ(CAN1_SCE_IRQn);
    /* bus-off is counted in the status-change interrupt: entries can be only
     * ~3.6 ms apart, too fast for a 10 ms polling task to see each one */
    return HAL_CAN_ActivateNotification(&hcan1, CAN_IT_RX_FIFO0_MSG_PENDING |
                                                    CAN_IT_TX_MAILBOX_EMPTY | CAN_IT_BUSOFF |
                                                    CAN_IT_ERROR) == HAL_OK;
}

uint32_t can_drv_rx_dropped(void)
{
    return rx_dropped;
}

uint32_t can_drv_bus_off_count(void)
{
    return bus_off_irqs;
}

/* ---- interrupt side ----------------------------------------------------- */
void CAN1_RX0_IRQHandler(void) { HAL_CAN_IRQHandler(&hcan1); }
void CAN1_TX_IRQHandler(void) { HAL_CAN_IRQHandler(&hcan1); }
void CAN1_SCE_IRQHandler(void) { HAL_CAN_IRQHandler(&hcan1); }

void HAL_CAN_ErrorCallback(CAN_HandleTypeDef *h)
{
    if (h->ErrorCode & HAL_CAN_ERROR_BOF) {
        bus_off_irqs++;
    }
    (void)HAL_CAN_ResetError(h);
}

void HAL_CAN_RxFifo0MsgPendingCallback(CAN_HandleTypeDef *h)
{
    BaseType_t woken = pdFALSE;
    canp_frame_t f;
    while (HAL_CAN_GetRxFifoFillLevel(h, CAN_RX_FIFO0) > 0u) {
        if (!can_drv_recv(&f)) {
            break;
        }
        if (xQueueSendFromISR(irq_rx_queue, &f, &woken) != pdTRUE) {
            rx_dropped++;
        }
    }
    portYIELD_FROM_ISR(woken);
}

static void tx_done(void)
{
    BaseType_t woken = pdFALSE;
    vTaskNotifyGiveFromISR(irq_tx_task, &woken);
    portYIELD_FROM_ISR(woken);
}

void HAL_CAN_TxMailbox0CompleteCallback(CAN_HandleTypeDef *h) { (void)h; tx_done(); }
void HAL_CAN_TxMailbox1CompleteCallback(CAN_HandleTypeDef *h) { (void)h; tx_done(); }
void HAL_CAN_TxMailbox2CompleteCallback(CAN_HandleTypeDef *h) { (void)h; tx_done(); }
void HAL_CAN_TxMailbox0AbortCallback(CAN_HandleTypeDef *h) { (void)h; tx_done(); }
void HAL_CAN_TxMailbox1AbortCallback(CAN_HandleTypeDef *h) { (void)h; tx_done(); }
void HAL_CAN_TxMailbox2AbortCallback(CAN_HandleTypeDef *h) { (void)h; tx_done(); }

bool can_drv_selftest(uint32_t timeout_ms)
{
    canp_frame_t rx;
    while (can_drv_recv(&rx)) {
        /* drain */
    }

    canp_frame_t tx = {
        .id = 0x7F0u, .ext = false, .rtr = false, .dlc = 8,
        .data = {0x55, 0xAA, 0x00, 0xFF, 0x12, 0x34, 0x56, 0x78},
    };
    if (!can_drv_send(&tx)) {
        return false;
    }

    const uint32_t t0 = HAL_GetTick();
    while ((HAL_GetTick() - t0) < timeout_ms) {
        if (can_drv_recv(&rx)) {
            return rx.id == tx.id && !rx.ext && rx.dlc == tx.dlc &&
                   memcmp(rx.data, tx.data, sizeof(tx.data)) == 0;
        }
    }
    return false;
}

void can_drv_status(can_drv_status_t *st)
{
    const uint32_t esr = CAN1->ESR;
    st->tec = (uint8_t)((esr & CAN_ESR_TEC) >> CAN_ESR_TEC_Pos);
    st->rec = (uint8_t)((esr & CAN_ESR_REC) >> CAN_ESR_REC_Pos);
    st->warning = (esr & CAN_ESR_EWGF) != 0u;
    st->passive = (esr & CAN_ESR_EPVF) != 0u;
    st->bus_off = (esr & CAN_ESR_BOFF) != 0u;
    st->lec = (uint8_t)((esr & CAN_ESR_LEC) >> CAN_ESR_LEC_Pos);
}
