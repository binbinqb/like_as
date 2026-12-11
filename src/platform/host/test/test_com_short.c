/**
 * @file    test_com_short.c
 * @brief   Com 短帧拒收（DET 关闭配置）Host 用例
 *
 * @details 目标镜像默认关闭 USE_DET，`DET_VALIDATE` 为空。若长度检查只写在
 *          DET_VALIDATE 里，短帧会绕过检查：有效载荷之外的旧字节进入信号缓冲、
 *          并刷新接收超时（Codex 评审 F-02）。本用例**不定义 USE_DET**，编同一份
 *          `Com.c` + 合成配置，断言短帧被无条件拒绝。
 *
 * @author  binbina
 * @version V1.0.0
 */

#include <stdio.h>
#include <string.h>

#include "Com.h"
#include "Com_Priv.h"
#include "PduR_Com.h"

/* ============================ [ 合成配置 ] ============================ */

#define TST_RX_PDU       ((PduIdType)0u)
#define TST_TIMEOUT      ((uint16_t)100u)
#define TST_FILL         (0x5Au)

static uint8_t s_rxBuffer[8];
static Com_IPduRxContextType s_rxContext;
static const Com_IPduRxConfigType s_rxConfig = {
	&s_rxContext,
	TST_TIMEOUT,   /* FirstTimeout */
	TST_TIMEOUT,   /* Timeout */
};

static const Com_IPduConfigType s_ipdus[] = {
	{
		(void *)s_rxBuffer,
		NULL,
		NULL,          /* signals：本用例只验证长度门控 */
		&s_rxConfig,
		NULL,
		(Com_GroupMaskType)1u,
		(Com_DataLengthType)sizeof(s_rxBuffer),
		0u
	},
};

static Com_GlobalContextType s_context;

const Com_ConfigType Com_Config = {
	s_ipdus,
	NULL,
	&s_context,
	(uint16_t)1u,
	(uint16_t)0u,
	(uint8_t)1u
};

/* ============================ [ PduR stub ] ============================ */

Std_ReturnType PduR_ComTransmit(PduIdType txPduId, const PduInfoType *pduInfoPtr)
{
	(void)txPduId;
	(void)pduInfoPtr;
	return E_OK;
}

/* ============================ [ 用例 ] ============================ */

static int s_failures;

static void check(int ok, const char *what)
{
	(void)printf("  [%s] %s\n", ok ? "PASS" : "FAIL", what);
	if (!ok)
	{
		s_failures++;
	}
}

static void fill_buffer(uint8_t value)
{
	(void)memset(s_rxBuffer, value, sizeof(s_rxBuffer));
}

static int buffer_is(uint8_t value)
{
	uint8_t i;

	for (i = 0u; i < (uint8_t)sizeof(s_rxBuffer); i++)
	{
		if (s_rxBuffer[i] != value)
		{
			return 0;
		}
	}
	return 1;
}

int main(void)
{
	uint8_t shortData[4] = { 0x11u, 0x22u, 0x33u, 0x44u };
	uint8_t fullData[8] = { 1u, 2u, 3u, 4u, 5u, 6u, 7u, 8u };
	PduInfoType pduInfo;

	(void)printf("-- Com 短帧拒收（DET 关闭）--\n");

	Com_Init(&Com_Config);
	Com_IpduGroupStart(0u, TRUE);

	/* 1) 短帧：缓冲与超时都不应变化 */
	fill_buffer(TST_FILL);
	s_rxContext.timer = (uint16_t)7u;
	pduInfo.SduDataPtr = shortData;
	pduInfo.SduLength = 4u;
	pduInfo.MetaDataPtr = NULL;
	Com_RxIndication(TST_RX_PDU, &pduInfo);
	check(buffer_is(TST_FILL), "短帧不修改接收缓冲");
	check(7u == s_rxContext.timer, "短帧不刷新接收超时");

	/* 2) 零长度：同样拒绝 */
	fill_buffer(TST_FILL);
	s_rxContext.timer = (uint16_t)9u;
	pduInfo.SduLength = 0u;
	Com_RxIndication(TST_RX_PDU, &pduInfo);
	check(buffer_is(TST_FILL), "零长度帧不修改缓冲");
	check(9u == s_rxContext.timer, "零长度帧不刷新超时");

	/* 3) 正好帧长：接受并刷新超时 */
	fill_buffer(TST_FILL);
	s_rxContext.timer = (uint16_t)3u;
	pduInfo.SduDataPtr = fullData;
	pduInfo.SduLength = (PduLengthType)sizeof(fullData);
	Com_RxIndication(TST_RX_PDU, &pduInfo);
	check(0 == memcmp(s_rxBuffer, fullData, sizeof(fullData)), "整帧写入接收缓冲");
	check(TST_TIMEOUT == s_rxContext.timer, "整帧刷新接收超时为 Timeout");

	/* 4) 组停止：整帧也不接受（门控在长度检查之后、拷贝之前） */
	fill_buffer(TST_FILL);
	Com_IpduGroupStop(0u);
	s_rxContext.timer = (uint16_t)5u;
	Com_RxIndication(TST_RX_PDU, &pduInfo);
	check(buffer_is(TST_FILL), "组停止时不修改缓冲");
	check(5u == s_rxContext.timer, "组停止时不刷新超时");

	(void)printf("-- Com 短帧（DET 关闭）：%d 项断言，%d 失败\n", 8, s_failures);
	return (0 == s_failures) ? 0 : 1;
}
