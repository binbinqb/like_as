#include "CanIf.h"
#include "CanIf_Cfg.h"
#include "CanIf_Priv.h"
#include "Can_HwCfg.h"

void Minimal_CanRx(PduIdType id, const PduInfoType *pdu);
void Minimal_CanTxDone(PduIdType id, Std_ReturnType result);

static const CanIf_RxPduType rxPdus[] = {
    { .rxInd = Minimal_CanRx, .rxPduId = MINIMAL_CAN_RX_ACK, .canid = 0x701u,
      .mask = 0x1FFFFFFFu, .hoh = 16u },
    { .rxInd = Minimal_CanRx, .rxPduId = MINIMAL_CAN_RX_REQ, .canid = 0x770u,
      .mask = 0x1FFFFFFFu, .hoh = 15u },
};

static const CanIf_TxPduType txPdus[] = {
    { .txConfirm = Minimal_CanTxDone, .txPduId = MINIMAL_CAN_TX_EVB,
      .canid = 0x700u, .hoh = CAN_HW_HTH_MINIMAL_TEST,
      .ControllerId = MINIMAL_CAN_CHANNEL },
    { .txConfirm = Minimal_CanTxDone, .txPduId = MINIMAL_CAN_TX_ACK,
      .canid = 0x771u, .hoh = CAN_HW_HTH_MINIMAL_ACK,
      .ControllerId = MINIMAL_CAN_CHANNEL },
};

static CanIf_CtrlContextType canContext[1];
static const CanIf_CtrlConfigType canControllers[] = {
    { .rxPdus = rxPdus, .numOfRxPdus = ARRAY_SIZE(rxPdus) },
};

const CanIf_ConfigType CanIf_Config = {
    .txPdus = txPdus,
    .CtrlContexts = canContext,
    .CtrlConfigs = canControllers,
    .numOfTxPdus = ARRAY_SIZE(txPdus),
    .numOfCtrls = ARRAY_SIZE(canControllers),
};
