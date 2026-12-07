#ifndef MINIMAL_CANIF_CFG_H
#define MINIMAL_CANIF_CFG_H

#include "CanIf.h"

#define MINIMAL_CAN_CHANNEL 0u
#define MINIMAL_CAN_TX_EVB  0u
#define MINIMAL_CAN_TX_ACK  1u
#define MINIMAL_CAN_RX_ACK  0u
#define MINIMAL_CAN_RX_REQ  1u

#define CANIF_RX_PACKET_POOL_SIZE 0u
#define CANIF_TX_PACKET_POOL_SIZE 0u
#define CANIF_RX_PACKET_DATA_SIZE 8u
#define CANIF_TX_PACKET_DATA_SIZE 8u

extern const CanIf_ConfigType CanIf_Config;

#endif
