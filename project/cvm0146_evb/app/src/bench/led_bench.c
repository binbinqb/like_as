/**
 * @file led_bench.c
 * @brief Apply bench CAN commands to the discrete LEDs and report readback.
 */
#include "led_bench.h"

#include <stddef.h>

#include "CanIf.h"
#include "CanIf_Cfg.h"
#include "IoHwAb_Cfg.h"
#include "Std_Critical.h"
#include "iohwab.h"

#define LED_BENCH_DLC 8u

#define LED_BENCH_COUNT 3u

static const IoHwAb_DoutId s_leds[LED_BENCH_COUNT] = {
	IOHWAB_DOUT_LED_R, IOHWAB_DOUT_LED_G, IOHWAB_DOUT_LED_B,
};

static volatile uint8 s_command;
static volatile boolean s_commandPending;
static boolean s_statusPending;

void LedBench_RxIndication(PduIdType rxPduId, const PduInfoType *pdu)
{
	(void)rxPduId;
	if ((pdu == NULL) || (pdu->SduDataPtr == NULL) ||
	    (pdu->SduLength != LED_BENCH_DLC)) {
		return;
	}

	s_command = pdu->SduDataPtr[0];
	s_commandPending = TRUE;
}

void LedBench_MainFunction(void)
{
	uint8 command;
	boolean apply;
	uint8 data[LED_BENCH_DLC] = { 0u };
	PduInfoType status = { .SduDataPtr = data, .SduLength = sizeof(data) };
	imask_t mask = Std_EnterCritical();

	apply = s_commandPending;
	command = s_command;
	s_commandPending = FALSE;
	Std_ExitCritical(mask);

	if (!apply && !s_statusPending) {
		return;
	}

	s_statusPending = TRUE;
	if (apply) {
		/* IoHwAb 记录写入故障。三路均尝试写入，再独立回读。 */
		for (uint8 bit = 0u; bit < LED_BENCH_COUNT; bit++) {
			(void)IoHwAb_DoutWrite(s_leds[bit], (command & (1u << bit)) != 0u);
		}
	}
	for (uint8 bit = 0u; bit < LED_BENCH_COUNT; bit++) {
		boolean on;
		if (IoHwAb_DoutReadBack(s_leds[bit], &on) != E_OK) {
			s_statusPending = FALSE;
			return;
		}
		if (on) {
			data[0] |= (uint8)(1u << bit);
		}
	}
	s_statusPending = CanIf_Transmit(CANIF_TX_LED_STATUS, &status) != E_OK;
}
