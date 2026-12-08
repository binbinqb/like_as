/**
 * @file    canif_stub.c
 * @brief   Temporary CanIf callbacks for the CMake toolchain validation slice.
 *
 * @details The platform CAN adapter calls into CanIf from its ISR path.
 *          The full CanIf stack pulls in the PduR configuration chain, which
 *          is deliberately out of scope for this vertical slice. These stubs
 *          satisfy the link so the toolchain can be validated independently.
 *          Replace this file with the real CanIf target once the slice grows
 *          to include the communication stack.
 *
 * @author  binbina
 * @version V1.0.0
 */

#include "CanIf_Can.h"

void CanIf_RxIndication(const Can_HwType *Mailbox, const PduInfoType *PduInfoPtr)
{
	(void)Mailbox;
	(void)PduInfoPtr;
}

void CanIf_TxConfirmation(PduIdType CanTxPduId)
{
	(void)CanTxPduId;
}

void CanIf_ControllerBusOff(uint8_t ControllerId)
{
	(void)ControllerId;
}
