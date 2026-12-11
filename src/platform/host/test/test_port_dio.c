/**
 * @file    test_port_dio.c
 * @brief   Host 用例：Dio 通道组按物理掩码读写、Port 刷新排除运行期改向脚
 *
 * @details @section PORTDIOTEST_WHY 为什么用假后端
 *          `Port.c` / `Dio.c` 是芯片无关的 MCAL 层，真正碰寄存器的是平台
 *          `PortAc_PinInit` / `DioAc_*`。本用例真编这两个模块，把平台访问层
 *          换成本文件内的内存模型（每个引脚记录 MUX/方向/电平），于是能判定
 *          "组读写取的是哪几位""刷新有没有碰运行期改过方向的脚"，而不需要
 *          厂商 SDK 或真实板卡。
 *
 *          第二轮的 SYS-01/SYS-02 都出在"语义"而不是"寄存器"：
 *          - Dio 通道组按 R25-11 ECUC_Dio_00150/00151：`mask` 是物理位，
 *            `offset` 是组最低位。旧实现"先右移再与掩码 / 掩码再左移"，
 *            mask=0x30、offset=4 的组读恒为 0、写不生效。
 *          - Port 刷新按 R25-11 SWS_Port_00061：必须排除运行期可变方向脚。
 *            旧实现对全部脚调用 `PortAc_PinInit`，把运行期切过的方向和输出值
 *            刷回配置值。
 *
 *          | 组 | 钉住什么 |
 *          |----|----------|
 *          | A | 组读：先与 mask 再右移（mask=0x30/offset=4 与 0x0C/offset=2），组外位不参与 |
 *          | B | 组写：只改组内通道，组外电平与组外并发更新保持 |
 *          | C | Dio 参数/DET：非法通道、端口、组、空指针 |
 *          | D | Port 刷新：只刷 MUX/方向，固定输出脚的运行期电平保持；方向按配置恢复 |
 *          | E | Port 刷新：运行期改向脚被排除，方向与输出值都保持；改向本身不写电平 |
 *          | F | Port 参数/DET：非法脚号、非法模式 |
 *
 *          @note Host 是单线程模型，本用例**不**证明并发安全。组写用例用
 *          一次性的写钩子模拟"组写期间别的上下文改了组外引脚"，钉的是实现
 *          不会用整端口读-改-写覆盖组外位，而不是真实中断交错。
 *
 *          @note fake 同时实现 `PortAc_PinInit`（MUX+方向+电平）和
 *          `PortAc_SetPinDirection`（MUX+方向、不写电平），后者用于验证
 *          "刷新方向不篡改运行期输出值"。
 *
 * @author  binbina
 * @version V1.0.0
 *
 * @par 修改记录
 * | 版本   | 日期       | 作者    | 变更说明 |
 * |--------|------------|---------|----------|
 * | V1.0.0 | 2026-12-11 | binbina | 首版：SYS-01/SYS-02 回归用例（fake PortAc/DioAc 后端，含方向专用刷新） |
 */

#include <stdio.h>
#include <string.h>

#include "Port.h"
#include "Port_Priv.h"
#include "Dio.h"
/* Port_Priv.h 与 Dio_Priv.h 各自定义 DET_THIS_MODULE_ID；本文件只借用它们
 * 的配置类型，不展开 DET_VALIDATE，先撤掉前一个定义避免宏重定义告警。 */
#undef DET_THIS_MODULE_ID
#include "Dio_Priv.h"
#include "Det.h"

/* ============================ [ 断言框架 ] ============================ */

static int s_pass;
static int s_fail;

static void CheckEq(const char *name, uint32_t expect, uint32_t actual)
{
	if (expect == actual)
	{
		s_pass++;
		(void)printf("  PASS  %s\n", name);
	}
	else
	{
		s_fail++;
		(void)printf("  FAIL  %s（expect=0x%08X actual=0x%08X）\n",
		             name, (unsigned)expect, (unsigned)actual);
	}
}

/* ============================ [ Det stub ] ============================ */

static int      s_detCount;
static uint16_t s_detModule;
static uint8_t  s_detApi;
static uint8_t  s_detError;

Std_ReturnType Det_ReportError(uint16_t ModuleId, uint8_t InstanceId, uint8_t ApiId,
                               uint8_t ErrorId)
{
	(void)InstanceId;
	s_detCount++;
	s_detModule = ModuleId;
	s_detApi = ApiId;
	s_detError = ErrorId;
	return E_OK;
}

/** @brief 断言"恰好上报了一次 DET"，并核对模块/API/错误码 */
static void CheckDet(const char *name, uint16_t module, uint8_t api, uint8_t error)
{
	if ((1 == s_detCount) && (s_detModule == module) && (s_detApi == api) &&
	    (s_detError == error))
	{
		s_pass++;
		(void)printf("  PASS  %s\n", name);
	}
	else
	{
		s_fail++;
		(void)printf("  FAIL  %s（count=%d module=%u api=0x%02X err=0x%02X）\n",
		             name, s_detCount, (unsigned)s_detModule,
		             (unsigned)s_detApi, (unsigned)s_detError);
	}
}

/* ============================ [ fake 后端：引脚内存模型 ] ============================ */

#define TST_PORTS   (1u)
#define TST_PINS    (8u)

/** @brief 一根引脚的假寄存器内容 */
typedef struct
{
	uint8_t mux;      /**< 最近写入的 MUX 值 */
	uint8_t dir;      /**< 方向：PORT_PIN_IN/OUT/UNUSED */
	uint8_t level;    /**< 电气电平 0/1 */
	uint8_t configured; /**< MUX 已配置（PinInit 或 SetPinDirection 写过） */
} TstPinStateType;

static TstPinStateType s_hw[TST_PORTS][TST_PINS];
static uint16_t        s_portAcCalls[TST_PINS];   /**< 每脚 PortAc_PinInit 次数 */
static uint16_t        s_portAcTotal;
static uint16_t        s_dirCalls[TST_PINS];      /**< 每脚 PortAc_SetPinDirection 次数 */
static uint16_t        s_dirTotal;
static uint16_t        s_dioWrites;               /**< DioAc_WriteChannel 次数 */
static void          (*s_writeHook)(uint8_t port, uint8_t pin);

/** @brief 清空假硬件与计数（每个用例开头调用，保证互不影响） */
static void Tst_Reset(void)
{
	(void)memset(s_hw, 0, sizeof(s_hw));
	(void)memset(s_portAcCalls, 0, sizeof(s_portAcCalls));
	(void)memset(s_dirCalls, 0, sizeof(s_dirCalls));
	s_portAcTotal = 0u;
	s_dirTotal = 0u;
	s_dioWrites = 0u;
	s_writeHook = NULL;
}

static uint8_t Tst_GetDir(uint8_t pin)
{
	return s_hw[0][pin].dir;
}

static uint8_t Tst_GetLevel(uint8_t pin)
{
	return s_hw[0][pin].level;
}

/* ============================ [ fake 平台访问层 ] ============================ */

/** @brief 平台侧的完整初始化：MUX → 方向 → 初始电平（与 CVM0146 语义一致） */
void PortAc_PinInit(Port_PinType pinId, const Port_PortPinConfigType *config)
{
	TstPinStateType *pin;

	if ((NULL == config) || (config->port >= (uint8_t)TST_PORTS) ||
	    (config->pin >= (uint8_t)TST_PINS))
	{
		return;
	}

	if (pinId < (Port_PinType)TST_PINS)
	{
		s_portAcCalls[pinId]++;
	}
	s_portAcTotal++;

	pin = &s_hw[config->port][config->pin];
	pin->configured = 1u;
	pin->mux = config->mode;
	if (PORT_PIN_UNUSED != config->pinDirection)
	{
		pin->dir = config->pinDirection;
		if (PORT_PIN_OUT == config->pinDirection)
		{
			pin->level = (uint8_t)config->pinLevel;
		}
	}
}

/** @brief 平台侧的方向专用刷新：MUX → 方向，不写输出电平（与 CVM0146 语义一致） */
void PortAc_SetPinDirection(Port_PinType pinId, const Port_PortPinConfigType *config)
{
	TstPinStateType *pin;

	if ((NULL == config) || (config->port >= (uint8_t)TST_PORTS) ||
	    (config->pin >= (uint8_t)TST_PINS))
	{
		return;
	}

	if (pinId < (Port_PinType)TST_PINS)
	{
		s_dirCalls[pinId]++;
	}
	s_dirTotal++;

	pin = &s_hw[config->port][config->pin];
	pin->configured = 1u;
	pin->mux = config->mode;
	if (PORT_PIN_UNUSED != config->pinDirection)
	{
		pin->dir = config->pinDirection;
		/* 方向专用接口刻意不写 pin->level：运行期输出值必须保持 */
	}
}

void DioAc_WriteChannel(Dio_ChannelType ChannelId, const Dio_ChannelConfigType *config,
                        Dio_LevelType Level)
{
	(void)ChannelId;
	if ((NULL == config) || (config->port >= (uint8_t)TST_PORTS) ||
	    (config->pin >= (uint8_t)TST_PINS))
	{
		return;
	}

	s_hw[config->port][config->pin].level = (STD_HIGH == Level) ? 1u : 0u;
	s_dioWrites++;

	/* 一次性钩子：模拟别的上下文在两次单引脚写之间更新时间 */
	if (NULL != s_writeHook)
	{
		s_writeHook(config->port, config->pin);
	}
}

Dio_LevelType DioAc_ReadChannel(Dio_ChannelType ChannelId, const Dio_ChannelConfigType *config)
{
	(void)ChannelId;
	if ((NULL == config) || (config->port >= (uint8_t)TST_PORTS) ||
	    (config->pin >= (uint8_t)TST_PINS))
	{
		return STD_LOW;
	}

	return (0u != s_hw[config->port][config->pin].level) ? STD_HIGH : STD_LOW;
}

/* ============================ [ 测试配置表 ] ============================ */

/*
 * 引脚 0/2 固定输出，1/3 固定输入，4 配置为输出（用例里改成输入），
 * 5 只配 MUX（UNUSED）。下标即 Port 脚号，映射到 fake 的 port0 pin0..5。
 */
static const Port_PortPinConfigType s_portPins[] = {
	PORT_PIN_DEF(DIO, OUT, LOW, 0u, 0u, 1u),
	PORT_PIN_DEF(DIO, IN, LOW, 0u, 1u, 1u),
	PORT_PIN_DEF(DIO, OUT, HIGH, 0u, 2u, 1u),
	PORT_PIN_DEF(DIO, IN, LOW, 0u, 3u, 1u),
	PORT_PIN_DEF(DIO, OUT, HIGH, 0u, 4u, 1u),
	PORT_PIN_DEF(CAN, UNUSED, LOW, 0u, 5u, 5u),
};

const Port_ConfigType Port_Config = {
	s_portPins,
	(uint16_t)ARRAY_SIZE(s_portPins),
};

/* Dio 通道号 0..7 依次映射 port0 pin0..7（组用例取 pin4/5） */
static const Dio_ChannelConfigType s_dioChannels[] = {
	{ 0u, 0u }, { 0u, 1u }, { 0u, 2u }, { 0u, 3u },
	{ 0u, 4u }, { 0u, 5u }, { 0u, 6u }, { 0u, 7u },
};

const Dio_ConfigType Dio_Config = {
	s_dioChannels,
	(uint16_t)ARRAY_SIZE(s_dioChannels),
};

/* ============================ [ 组读 ] ============================ */

static void Test_GroupRead(void)
{
	Dio_ChannelGroupType group;

	/* A：mask=0x30/offset=4，组内 pin4=1、pin5=0；组外 pin0/6/7 置高 */
	Tst_Reset();
	s_hw[0][0].level = 1u;
	s_hw[0][4].level = 1u;
	s_hw[0][5].level = 0u;
	s_hw[0][6].level = 1u;
	s_hw[0][7].level = 1u;

	group.port = 0u;
	group.mask = 0x30u;
	group.offset = 4u;

	CheckEq("组读 mask=0x30 offset=4 读出 0x01（组外位不参与）", 0x01u,
	        (uint32_t)Dio_ReadChannelGroup(&group));

	s_hw[0][5].level = 1u;
	CheckEq("组读 pin4/pin5 均高 → 0x03", 0x03u,
	        (uint32_t)Dio_ReadChannelGroup(&group));

	s_hw[0][4].level = 0u;
	s_hw[0][5].level = 0u;
	CheckEq("组读组内均低 → 0x00", 0x00u,
	        (uint32_t)Dio_ReadChannelGroup(&group));

	/* 另一种非零 offset 的组：mask=0x0C/offset=2 */
	group.mask = 0x0Cu;
	group.offset = 2u;
	s_hw[0][2].level = 1u;
	s_hw[0][3].level = 0u;
	CheckEq("组读 mask=0x0C offset=2 读出 0x01", 0x01u,
	        (uint32_t)Dio_ReadChannelGroup(&group));

	CheckEq("组读不产生任何写操作", 0u, (uint32_t)s_dioWrites);
}

/* ============================ [ 组写 ] ============================ */

/** @brief 组内两位的当前电平（pin4 是组 bit0，pin5 是组 bit1） */
static uint32_t Tst_GroupLevel(void)
{
	return (uint32_t)(((uint32_t)s_hw[0][5].level << 1) | s_hw[0][4].level);
}

/** @brief 一次性写钩子：第一次组内写之后，模拟别的上下文更新组外引脚 */
static boolean s_hookArmed;

static void Tst_InjectOutOfGroupUpdate(uint8_t port, uint8_t pin)
{
	(void)port;
	(void)pin;
	if (TRUE == s_hookArmed)
	{
		s_hookArmed = FALSE;
		/* 整端口读-改-写的实现会把这笔组外更新再写回旧值 */
		s_hw[0][0].level = 1u;
		s_hw[0][6].level = 1u;
	}
}

static void Test_GroupWrite(void)
{
	Dio_ChannelGroupType group;

	/* B1：只改组内两位，组外电平保持 */
	Tst_Reset();
	s_hw[0][0].level = 1u;
	s_hw[0][1].level = 0u;
	s_hw[0][2].level = 1u;
	s_hw[0][6].level = 1u;
	s_hw[0][7].level = 1u;

	group.port = 0u;
	group.mask = 0x30u;
	group.offset = 4u;

	Dio_WriteChannelGroup(&group, 0x03u);
	CheckEq("组写 0x03 → pin4/pin5 均高", 0x03u, Tst_GroupLevel());
	CheckEq("组写只写组内 2 个通道", 2u, (uint32_t)s_dioWrites);
	CheckEq("组写后组外 pin0 保持高", 1u, Tst_GetLevel(0u));
	CheckEq("组写后组外 pin1 保持低", 0u, Tst_GetLevel(1u));
	CheckEq("组写后组外 pin2 保持高", 1u, Tst_GetLevel(2u));
	CheckEq("组写后组外 pin6 保持高", 1u, Tst_GetLevel(6u));
	CheckEq("组写后组外 pin7 保持高", 1u, Tst_GetLevel(7u));

	Dio_WriteChannelGroup(&group, 0x01u);
	CheckEq("组写 0x01 → pin4 高 pin5 低", 0x01u, Tst_GroupLevel());
	Dio_WriteChannelGroup(&group, 0x02u);
	CheckEq("组写 0x02 → pin4 低 pin5 高", 0x02u, Tst_GroupLevel());
	Dio_WriteChannelGroup(&group, 0xFFu);
	CheckEq("组写 0xFF 只保留组内两位 → 0x03", 0x03u, Tst_GroupLevel());

	/* B2：组写期间组外并发更新不得被覆盖 */
	Tst_Reset();
	s_hookArmed = TRUE;
	s_writeHook = Tst_InjectOutOfGroupUpdate;
	Dio_WriteChannelGroup(&group, 0x01u);
	s_writeHook = NULL;
	CheckEq("组写只写组内 2 个通道（不碰组外）", 2u, (uint32_t)s_dioWrites);
	CheckEq("组写期间组外 pin0 并发更新保持", 1u, Tst_GetLevel(0u));
	CheckEq("组写期间组外 pin6 并发更新保持", 1u, Tst_GetLevel(6u));
	CheckEq("组内结果不受影响", 0x01u, Tst_GroupLevel());
}

/* ============================ [ Dio 参数/DET ] ============================ */

static void Test_DioParamChecks(void)
{
	Dio_ChannelGroupType group;

	Tst_Reset();
	group.port = 0u;
	group.mask = 0x30u;
	group.offset = 4u;

	s_detCount = 0;
	(void)Dio_ReadChannelGroup(&group);
	CheckEq("合法组读不上报 DET", 0u, (uint32_t)s_detCount);

	s_detCount = 0;
	CheckEq("读非法通道返回 STD_LOW", (uint32_t)STD_LOW,
	        (uint32_t)Dio_ReadChannel((Dio_ChannelType)TST_PINS));
	CheckDet("读非法通道上报 DIO_E_PARAM_INVALID_CHANNEL_ID", MODULE_ID_DIO, 0x00u,
	         DIO_E_PARAM_INVALID_CHANNEL_ID);

	s_detCount = 0;
	s_dioWrites = 0u;
	Dio_WriteChannel((Dio_ChannelType)TST_PINS, STD_HIGH);
	CheckDet("写非法通道上报 DIO_E_PARAM_INVALID_CHANNEL_ID", MODULE_ID_DIO, 0x01u,
	         DIO_E_PARAM_INVALID_CHANNEL_ID);
	CheckEq("写非法通道不触碰硬件", 0u, (uint32_t)s_dioWrites);

	s_detCount = 0;
	Dio_WriteChannel((Dio_ChannelType)0u, (Dio_LevelType)2u);
	CheckDet("非法电平上报 DIO_E_PARAM_POINTER（模块沿用该错误码）", MODULE_ID_DIO, 0x01u,
	         DIO_E_PARAM_POINTER);

	s_detCount = 0;
	CheckEq("读非法端口返回 0", 0u, (uint32_t)Dio_ReadPort(0x100u));
	CheckDet("读非法端口上报 DIO_E_PARAM_INVALID_PORT_ID", MODULE_ID_DIO, 0x02u,
	         DIO_E_PARAM_INVALID_PORT_ID);

	s_detCount = 0;
	s_dioWrites = 0u;
	Dio_WritePort(0x100u, 0x01u);
	CheckDet("写非法端口上报 DIO_E_PARAM_INVALID_PORT_ID", MODULE_ID_DIO, 0x03u,
	         DIO_E_PARAM_INVALID_PORT_ID);
	CheckEq("写非法端口不触碰硬件", 0u, (uint32_t)s_dioWrites);

	s_detCount = 0;
	CheckEq("组读空指针返回 0", 0u, (uint32_t)Dio_ReadChannelGroup(NULL));
	CheckDet("组读空指针上报 DIO_E_PARAM_POINTER", MODULE_ID_DIO, 0x04u,
	         DIO_E_PARAM_POINTER);

	s_detCount = 0;
	Dio_WriteChannelGroup(NULL, 0x01u);
	CheckDet("组写空指针上报 DIO_E_PARAM_POINTER", MODULE_ID_DIO, 0x05u,
	         DIO_E_PARAM_POINTER);

	group.mask = 0u;
	group.offset = 0u;
	s_detCount = 0;
	CheckEq("掩码为 0 的组读返回 0", 0u, (uint32_t)Dio_ReadChannelGroup(&group));
	CheckDet("掩码为 0 上报 DIO_E_PARAM_INVALID_GROUP", MODULE_ID_DIO, 0x04u,
	         DIO_E_PARAM_INVALID_GROUP);

	group.mask = 0x30u;
	group.offset = 32u;
	s_detCount = 0;
	s_dioWrites = 0u;
	Dio_WriteChannelGroup(&group, 0x01u);
	CheckDet("offset 越界上报 DIO_E_PARAM_INVALID_GROUP", MODULE_ID_DIO, 0x05u,
	         DIO_E_PARAM_INVALID_GROUP);
	CheckEq("非法组写不触碰硬件", 0u, (uint32_t)s_dioWrites);

	group.mask = 0x0Fu;   /* 掩码位低于 offset：右移后无法表示 */
	group.offset = 4u;
	s_detCount = 0;
	Dio_WriteChannelGroup(&group, 0x01u);
	CheckDet("掩码位低于 offset 上报 DIO_E_PARAM_INVALID_GROUP", MODULE_ID_DIO, 0x05u,
	         DIO_E_PARAM_INVALID_GROUP);

	group.mask = 0x30u;
	group.port = 0x100u;   /* 端口号超出通道表可表示的 0..255 */
	s_detCount = 0;
	CheckEq("组端口越界的组读返回 0", 0u, (uint32_t)Dio_ReadChannelGroup(&group));
	CheckDet("组端口越界上报 DIO_E_PARAM_INVALID_GROUP", MODULE_ID_DIO, 0x04u,
	         DIO_E_PARAM_INVALID_GROUP);
}

/* ============================ [ Port 刷新 ] ============================ */

static void Test_PortInitAndRefresh(void)
{
	uint16_t initBefore;
	uint16_t dirBefore;

	Tst_Reset();
	Port_Init(NULL);

	CheckEq("Port_Init 初始化配置表内 6 个引脚", 6u, (uint32_t)s_portAcTotal);
	CheckEq("pin0 固定输出", (uint32_t)PORT_PIN_OUT, Tst_GetDir(0u));
	CheckEq("pin0 初始电平 LOW", 0u, Tst_GetLevel(0u));
	CheckEq("pin1 固定输入", (uint32_t)PORT_PIN_IN, Tst_GetDir(1u));
	CheckEq("pin2 固定输出、初始高", (uint32_t)PORT_PIN_OUT, Tst_GetDir(2u));
	CheckEq("pin2 初始电平 HIGH", 1u, Tst_GetLevel(2u));
	CheckEq("pin5 的 MUX 已配置", 1u, (uint32_t)s_hw[0][5].configured);
	CheckEq("pin5 MUX 值为 5", 5u, (uint32_t)s_hw[0][5].mux);

	/* 评审验收的第一步：运行期改掉两个固定输出的电平，方向寄存器再被别处改坏 */
	Dio_WriteChannel((Dio_ChannelType)0u, STD_HIGH);
	Dio_WriteChannel((Dio_ChannelType)2u, STD_LOW);
	s_hw[0][0].dir = PORT_PIN_IN;
	s_hw[0][1].dir = PORT_PIN_OUT;
	s_hw[0][2].dir = PORT_PIN_IN;
	s_hw[0][5].dir = PORT_PIN_OUT;

	initBefore = s_portAcTotal;
	dirBefore = s_dirTotal;
	Port_RefreshPortDirection();

	CheckEq("刷新不再整脚初始化（不写初始电平）", (uint32_t)initBefore, (uint32_t)s_portAcTotal);
	CheckEq("刷新对 6 个固定脚各刷一次方向", (uint32_t)(dirBefore + 6u), (uint32_t)s_dirTotal);
	CheckEq("刷新恢复 pin0 为输出", (uint32_t)PORT_PIN_OUT, Tst_GetDir(0u));
	CheckEq("刷新保持 pin0 运行期输出高（不写初始电平）", 1u, Tst_GetLevel(0u));
	CheckEq("刷新恢复 pin1 为输入", (uint32_t)PORT_PIN_IN, Tst_GetDir(1u));
	CheckEq("刷新恢复 pin2 为输出", (uint32_t)PORT_PIN_OUT, Tst_GetDir(2u));
	CheckEq("刷新保持 pin2 运行期输出低（不写初始电平）", 0u, Tst_GetLevel(2u));
	CheckEq("UNUSED 脚刷新不写方向", (uint32_t)PORT_PIN_OUT, Tst_GetDir(5u));
}

static void Test_PortRuntimeDirectionSkip(void)
{
	uint16_t initBefore;
	uint16_t dirBefore;
	uint16_t dirPin0;
	uint16_t dirPin3;
	uint16_t dirPin4;

	Tst_Reset();
	Port_Init(NULL);

	/* pin3 配置为输入，运行期改成输出：方向专用接口不写电平 */
	Port_SetPinDirection((Port_PinType)3u, PORT_PIN_OUT);
	CheckEq("运行期把 pin3 改成输出", (uint32_t)PORT_PIN_OUT, Tst_GetDir(3u));
	CheckEq("改向走方向专用接口", 1u, (uint32_t)s_dirCalls[3]);
	CheckEq("改向不再重复整脚初始化", 1u, (uint32_t)s_portAcCalls[3]);
	CheckEq("改向不写输出电平（保持复位低）", 0u, Tst_GetLevel(3u));
	Dio_WriteChannel((Dio_ChannelType)3u, STD_HIGH);
	CheckEq("运行期输出值写高", 1u, Tst_GetLevel(3u));

	/* pin4 配置为输出、初始高，运行期改成输入：改向不该把电平重写成初始值 */
	Port_SetPinDirection((Port_PinType)4u, PORT_PIN_IN);
	CheckEq("运行期把 pin4 改成输入", (uint32_t)PORT_PIN_IN, Tst_GetDir(4u));
	CheckEq("改向保持 pin4 原电平高", 1u, Tst_GetLevel(4u));
	Dio_WriteChannel((Dio_ChannelType)4u, STD_LOW);
	CheckEq("运行期输出值写低", 0u, Tst_GetLevel(4u));

	initBefore = s_portAcTotal;
	dirBefore = s_dirTotal;
	dirPin3 = s_dirCalls[3];
	dirPin4 = s_dirCalls[4];

	Port_RefreshPortDirection();

	CheckEq("刷新不刷运行期改向的 pin3", (uint32_t)dirPin3, (uint32_t)s_dirCalls[3]);
	CheckEq("刷新不刷运行期改向的 pin4", (uint32_t)dirPin4, (uint32_t)s_dirCalls[4]);
	CheckEq("刷新只刷 4 个非运行期改向脚的方向", (uint32_t)(dirBefore + 4u),
	        (uint32_t)s_dirTotal);
	CheckEq("刷新不做整脚初始化", (uint32_t)initBefore, (uint32_t)s_portAcTotal);
	CheckEq("pin3 方向保持运行期 OUT", (uint32_t)PORT_PIN_OUT, Tst_GetDir(3u));
	CheckEq("pin3 输出值保持运行期 HIGH", 1u, Tst_GetLevel(3u));
	CheckEq("pin4 方向保持运行期 IN", (uint32_t)PORT_PIN_IN, Tst_GetDir(4u));
	CheckEq("pin4 电平保持运行期 LOW", 0u, Tst_GetLevel(4u));

	/* 与配置同向的调用不算运行期改向：该脚仍参与刷新 */
	dirPin0 = s_dirCalls[0];
	Port_SetPinDirection((Port_PinType)0u, PORT_PIN_OUT);
	CheckEq("同向 SetPinDirection 也走方向专用接口", (uint32_t)(dirPin0 + 1u),
	        (uint32_t)s_dirCalls[0]);
	dirPin0 = s_dirCalls[0];
	Port_RefreshPortDirection();
	CheckEq("同向 SetPinDirection 的脚仍参与刷新", (uint32_t)(dirPin0 + 1u),
	        (uint32_t)s_dirCalls[0]);
	CheckEq("刷新后仍不做整脚初始化", (uint32_t)initBefore, (uint32_t)s_portAcTotal);
}

/* ============================ [ Port 参数/DET ] ============================ */

static void Test_PortParamChecks(void)
{
	Tst_Reset();
	Port_Init(NULL);

	s_detCount = 0;
	s_portAcTotal = 0u;
	s_dirTotal = 0u;
	Port_SetPinDirection((Port_PinType)99u, PORT_PIN_OUT);
	CheckDet("SetPinDirection 非法脚号上报 PORT_E_PARAM_PIN", MODULE_ID_PORT, 0x00u,
	         PORT_E_PARAM_PIN);
	CheckEq("非法脚号不初始化任何引脚", 0u, (uint32_t)s_portAcTotal);
	CheckEq("非法脚号不写方向", 0u, (uint32_t)s_dirTotal);

	s_detCount = 0;
	Port_SetPinMode((Port_PinType)0u, PORT_PIN_MODE_CAN);
	CheckDet("SetPinMode 非法模式上报 PORT_E_PARAM_INVALID_MODE", MODULE_ID_PORT, 0x03u,
	         PORT_E_PARAM_INVALID_MODE);
	CheckEq("非法模式不重新初始化", 0u, (uint32_t)s_portAcTotal);

	s_detCount = 0;
	Port_SetPinMode((Port_PinType)0u, PORT_PIN_MODE_DIO);
	CheckEq("合法 SetPinMode 重新初始化该脚", 1u, (uint32_t)s_portAcTotal);
	CheckEq("合法 SetPinMode 不上报 DET", 0u, (uint32_t)s_detCount);
	CheckEq("SetPinMode 不走方向专用接口", 0u, (uint32_t)s_dirTotal);

	s_detCount = 0;
	Port_SetPinDirection((Port_PinType)0u, (Port_PinDirectionType)0x07u);
	CheckEq("非法方向值被忽略且不上报 DET（无对应错误码）", 0u, (uint32_t)s_detCount);
	CheckEq("非法方向值不初始化", 1u, (uint32_t)s_portAcTotal);
	CheckEq("非法方向值不写方向", 0u, (uint32_t)s_dirTotal);
}

int main(void)
{
	(void)printf("== Port/Dio host check (group mask/offset + refresh skip) ==\n");

	Test_GroupRead();
	Test_GroupWrite();
	Test_DioParamChecks();
	Test_PortInitAndRefresh();
	Test_PortRuntimeDirectionSkip();
	Test_PortParamChecks();

	(void)printf("-- port_dio: %d passed, %d failed\n", s_pass, s_fail);
	return (0 == s_fail) ? 0 : 1;
}
