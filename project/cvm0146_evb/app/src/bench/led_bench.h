/**
 * @file led_bench.h
 * @brief Discrete LED control and feedback for the dual-CAN bench.
 */
#ifndef LED_BENCH_H
#define LED_BENCH_H

#include "ComStack_Types.h"

/** @brief Capture an eight-byte control frame from the CAN0 receive ISR. */
void LedBench_RxIndication(PduIdType rxPduId, const PduInfoType *pdu);

/** @brief Apply the latest command and report GPIO readback on CAN1. */
void LedBench_MainFunction(void);

#endif
