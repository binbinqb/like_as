#include "Can.h"
#include "Can_Cfg.h"
#include "Can_HwCfg.h"
#include "CanIf.h"
#include "CanIf_Cfg.h"
#include "Dio.h"
#include "Dio_Cfg.h"
#include "Port.h"

#include "Std_Critical.h"
#include "perf_mon.h"
#include "platform_cvm0146.h"
#include "sh_app.h"
#include "sh.h"

#include <string.h>

typedef struct {
    uint32_t count;
    uint16_t canId;
    uint8_t length;
    uint8_t data[8];
} Minimal_RxFrame;

static Minimal_RxFrame lastRx;
static uint32_t txCount;
static bool canReady;
static volatile bool ackPending;

void Minimal_CanRx(PduIdType id, const PduInfoType *pdu)
{
    if (pdu->SduLength <= sizeof(lastRx.data)) {
        lastRx.canId = (id == MINIMAL_CAN_RX_ACK) ? 0x701u : 0x770u;
        memcpy(lastRx.data, pdu->SduDataPtr, pdu->SduLength);
        lastRx.length = (uint8_t)pdu->SduLength;
        lastRx.count++;
    }
    if (id == MINIMAL_CAN_RX_REQ) {
        ackPending = true;
    }
}

void Minimal_CanTxDone(PduIdType id, Std_ReturnType result)
{
    (void)id;
    if (result == E_OK) {
        txCount++;
    }
}

static int CmdCan(int argc, char *argv[])
{
    if (argc == 1) {
        imask_t key = Std_EnterCritical();
        Minimal_RxFrame rx = lastRx;
        uint32_t confirmed = txCount;
        Std_ExitCritical(key);

        sh_print("CAN0 ready=%u busoff=%u tx=%u rx=%u\r\n",
                 (unsigned)canReady,
                 (unsigned)(canReady && CanAc_IsBusOff(MINIMAL_CAN_CHANNEL)),
                 (unsigned)confirmed, (unsigned)rx.count);
        if (rx.count != 0u) {
            sh_print("RX 0x%03X [%u]", (unsigned)rx.canId, (unsigned)rx.length);
            for (uint8_t i = 0u; i < rx.length; i++) {
                sh_print(" %02X", (unsigned)rx.data[i]);
            }
            sh_puts("\r\n");
        }
        return SH_OK;
    }

    uint32_t value;
    if (argc != 3 || strcmp(argv[1], "tx") != 0 ||
        !sh_parse_u32(argv[2], &value) || value > 255u) {
        sh_puts(SH_RET_PARA);
        return SH_ERR_PARAM;
    }

    uint8_t payload[8];
    memset(payload, (uint8_t)value, sizeof(payload));
    PduInfoType pdu = { .SduDataPtr = payload, .SduLength = sizeof(payload) };
    if (!canReady || CanIf_Transmit(MINIMAL_CAN_TX_EVB, &pdu) != E_OK) {
        sh_puts(SH_RET_EXEC);
        return SH_ERR;
    }
    sh_print("queued CAN0 0x700 %02X x8\r\n", (unsigned)value);
    return SH_OK;
}
SH_EXPORT_CMD(can, CmdCan, "can [tx <byte>] -- CAN0 status or single frame");

static int CmdGpio(int argc, char *argv[])
{
    if (argc > 2) {
        sh_puts(SH_RET_PARA);
        return SH_ERR_PARAM;
    }
    if (argc == 2) {
        if (strcmp(argv[1], "on") == 0) {
            Dio_WriteChannel(DIO_CHANNEL_LED_RED, STD_LOW);
        } else if (strcmp(argv[1], "off") == 0) {
            Dio_WriteChannel(DIO_CHANNEL_LED_RED, STD_HIGH);
        } else {
            sh_puts(SH_RET_PARA);
            return SH_ERR_PARAM;
        }
    }
    sh_print("red LED %s\r\n", Dio_ReadChannel(DIO_CHANNEL_LED_RED) == STD_LOW
             ? "on" : "off");
    return SH_OK;
}
SH_EXPORT_CMD(gpio, CmdGpio, "gpio [on|off] -- red LED");

int main(void)
{
    Platform_Init();
    PerfMon_Init();
    Platform_InitTick();
    Port_Init(NULL);
    Dio_WriteChannel(DIO_CHANNEL_LED_RED, STD_HIGH);
    Can_Init(NULL);
    CanIf_Init(&CanIf_Config);
    canReady = CanIf_SetTrcvMode(MINIMAL_CAN_CHANNEL, CANTRCV_TRCVMODE_NORMAL) == E_OK &&
               CanIf_SetControllerMode(MINIMAL_CAN_CHANNEL, CAN_CS_STARTED) == E_OK &&
               CanIf_SetPduMode(MINIMAL_CAN_CHANNEL, CANIF_ONLINE) == E_OK;

    if (canReady) {
        uint8_t payload[8];
        memset(payload, 0x55, sizeof(payload));
        PduInfoType pdu = { .SduDataPtr = payload, .SduLength = sizeof(payload) };
        (void)CanIf_Transmit(MINIMAL_CAN_TX_EVB, &pdu);
    }

    ShApp_Init();
    Platform_Puts("like_as Minimal | UART2 | CAN0 | GPIO\r\n");

    for (;;) {
        if (ackPending) {
            uint8_t payload[8];
            imask_t key = Std_EnterCritical();
            ackPending = false;
            Std_ExitCritical(key);
            memset(payload, 0xAA, sizeof(payload));
            PduInfoType pdu = { .SduDataPtr = payload, .SduLength = sizeof(payload) };
            (void)CanIf_Transmit(MINIMAL_CAN_TX_ACK, &pdu);
        }
        ShApp_Task();
    }
}
