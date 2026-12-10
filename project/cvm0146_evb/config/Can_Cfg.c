/**
 * @file    Can_Cfg.c
 * @brief   CAN 通道与邮箱配置表（由 tools/new_config_tool 从 can.yaml 生成）
 *
 * @generated
 *
 * @details 生成规则：
 *          - 通道表用指定初始化，字段与名字绑定；
 *          - 波特率引用 `BOARD_CANx_BITRATE`（唯一来源是 board.yaml）；
 *          - 邮箱掩码在生成时转成硬件布局：标准帧 `(mask & 0x7FF) << 18`，
 *            扩展帧原样（FlexCAN 把 11 位 ID 存到 ID 字 bit28..18，SDK 只移 ID）；
 *          - TX 邮箱必须开中断：发送完成中断是 CAN_BUSY 的唯一释放点。
 *
 * @warning 本文件是生成物，不要手改；改项目 `config/can.yaml`
 *          后执行 `python tools/new_config_tool/tool.py generate --out config/Can_Cfg.c`。
 *
 * @author  binbina
 * @version V2.0.0
 */

#include "Can.h"
#include "Can_Cfg.h"
#include "Can_Priv.h"
#include "Can_HwCfg.h"
#include "Board_Cfg.h"   /* BOARD_CANx_BITRATE：波特率唯一来源是 board.yaml */

/* ============================ [ 数据 ] ============================ */

/** @brief 每通道运行上下文（控制器状态），驱动运行期改写 */
static Can_ChannelContextType Can_ChannelContexts[CAN_CFG_NUM_CHANNELS];

/** @brief 通道配置表（字段名与 Can_Priv.h 结构体一致） */
static const Can_ChannelConfigType Can_ChannelConfigs[CAN_CFG_NUM_CHANNELS] = {
	{
		.context      = &Can_ChannelContexts[0],
		.baudrate     = BOARD_CAN0_BITRATE,
		.samplePoint  = (uint8_t)CAN_CFG_SAMPLE_POINT,
		.hwInstanceId = 0u,
	},
	{
		.context      = &Can_ChannelContexts[1],
		.baudrate     = BOARD_CAN1_BITRATE,
		.samplePoint  = (uint8_t)CAN_CFG_SAMPLE_POINT,
		.hwInstanceId = 1u,
	},
};

/** @brief 硬件实例 → 通道号映射（两路一一对应） */
static const uint8_t Can_HwIns2ChlMap[2] = { 0u, 1u };

const Can_ConfigType Can_Config = {
	.channelConfigs     = Can_ChannelConfigs,
	.hwIns2ChlMap       = Can_HwIns2ChlMap,
	.numOfChannels      = (uint8_t)CAN_CFG_NUM_CHANNELS,
	.sizeOfhwIns2ChlMap = (uint8_t)ARRAY_SIZE(Can_HwIns2ChlMap),
};

/** @brief CAN0 邮箱表 */
static const CanHw_MsgCfgType CanHw_MsgCfgs0[] = {
	{  0u, 1u,      0x123u, false, CAN_HW_MB_TX, 8u, true ,        0x0u },   /**< mb0  HEARTBEAT    TX 0x123 */
	{  1u, 1u,      0x321u, false, CAN_HW_MB_RX, 8u, true , 0x1FFC0000u },   /**< mb1  TESTRX       RX 0x321 */
	{  2u, 1u, 0x18FF0000u, true , CAN_HW_MB_RX, 8u, true , 0x1FFF0000u },   /**< mb2  J1939_SEG_FF RX 0x18FF0000 */
	{  3u, 1u, 0x18FF0002u, true , CAN_HW_MB_TX, 8u, true ,        0x0u },   /**< mb3  EXT_TX       TX 0x18FF0002 */
	{  4u, 1u,      0x7E8u, false, CAN_HW_MB_TX, 8u, true ,        0x0u },   /**< mb4  DIAG_RESP    TX 0x7E8 */
	{  5u, 1u,      0x7E0u, false, CAN_HW_MB_RX, 8u, true , 0x1FFC0000u },   /**< mb5  DIAG_REQ     RX 0x7E0 */
	{  6u, 1u, 0x18FE0000u, true , CAN_HW_MB_RX, 8u, true , 0x1FFF0000u },   /**< mb6  J1939_SEG_FE RX 0x18FE0000 */
	{  7u, 1u,       0xA0u, false, CAN_HW_MB_RX, 8u, true , 0x1FE00000u },   /**< mb7  STD_FAST     RX 0xA0 */
	{  8u, 1u,      0x100u, false, CAN_HW_MB_RX, 8u, true , 0x1FE00000u },   /**< mb8  STD_LIGHT    RX 0x100 */
	{  9u, 1u,      0x110u, false, CAN_HW_MB_RX, 8u, true , 0x1FFC0000u },   /**< mb9  STD_BODY     RX 0x110 */
	{ 10u, 1u,      0x771u, false, CAN_HW_MB_RX, 8u, true , 0x1FFC0000u },   /**< mb10 LED_CONTROL  RX 0x771 */
	/* NM 发送：与 mb12 同一 ID，方向不同（FlexCAN 邮箱方向配置期定死）。int 必须为 true：发送完成中断是 s_txPending 的唯一释放点，关掉会让首帧之后永久 CAN_BUSY。 */
	{ 11u, 1u,      0x500u, false, CAN_HW_MB_TX, 8u, true ,        0x0u },   /**< mb11 NM_TX        TX 0x500 */
	{ 12u, 1u,      0x500u, false, CAN_HW_MB_RX, 8u, true , 0x1FFC0000u },   /**< mb12 NM_RX        RX 0x500 */
	/* Com 测试报文：与 mb14 配对，避免注入测试与自发报文撞车。int 必须为 true（同 NM_TX）：否则 0x200 只出首帧，Com 的 bTxRetry 永远为 1。 */
	{ 13u, 1u,      0x200u, false, CAN_HW_MB_TX, 8u, true ,        0x0u },   /**< mb13 COM_TX       TX 0x200 */
	{ 14u, 1u,      0x201u, false, CAN_HW_MB_RX, 8u, true , 0x1FFC0000u },   /**< mb14 COM_RX       RX 0x201 */
};

/** @brief CAN1 邮箱表 */
static const CanHw_MsgCfgType CanHw_MsgCfgs1[] = {
	{  0u, 1u,      0x124u, false, CAN_HW_MB_TX, 8u, true ,        0x0u },   /**< mb0  TEST_TX      TX 0x124 */
	{  1u, 1u,      0x322u, false, CAN_HW_MB_RX, 8u, true , 0x1FFC0000u },   /**< mb1  TEST_RX      RX 0x322 */
	{  2u, 1u, 0x18FE4021u, true , CAN_HW_MB_TX, 8u, true ,        0x0u },   /**< mb2  TX_LCSF      TX 0x18FE4021 */
	{  3u, 1u, 0x18FF0C21u, true , CAN_HW_MB_TX, 8u, true ,        0x0u },   /**< mb3  TX_CTRL      TX 0x18FF0C21 */
	{  4u, 1u,  0xCFDCC21u, true , CAN_HW_MB_TX, 8u, true ,        0x0u },   /**< mb4  TX_OEL       TX 0xCFDCC21 */
	{  5u, 1u, 0x18FDCD21u, true , CAN_HW_MB_TX, 8u, true ,        0x0u },   /**< mb5  TX_OWW       TX 0x18FDCD21 */
	{  6u, 1u, 0x18FE4E21u, true , CAN_HW_MB_TX, 8u, true ,        0x0u },   /**< mb6  TX_DOOR      TX 0x18FE4E21 */
	{  7u, 1u, 0x18FECA21u, true , CAN_HW_MB_TX, 8u, true ,        0x0u },   /**< mb7  TX_DM1       TX 0x18FECA21 */
	{  8u, 1u, 0x18EB0000u, true , CAN_HW_MB_RX, 8u, true ,   0xFF0000u },   /**< mb8  RX_PF_EB     RX 0x18EB0000 */
	{  9u, 1u, 0x18EC0000u, true , CAN_HW_MB_RX, 8u, true ,   0xFF0000u },   /**< mb9  RX_PF_EC     RX 0x18EC0000 */
	{ 10u, 1u, 0x18EE0000u, true , CAN_HW_MB_RX, 8u, true ,   0xFF0000u },   /**< mb10 RX_PF_EE     RX 0x18EE0000 */
	{ 11u, 1u, 0x18F00000u, true , CAN_HW_MB_RX, 8u, true ,   0xFF0000u },   /**< mb11 RX_PF_F0     RX 0x18F00000 */
	{ 12u, 1u, 0x18FD0000u, true , CAN_HW_MB_RX, 8u, true ,   0xFF0000u },   /**< mb12 RX_PF_FD     RX 0x18FD0000 */
	{ 13u, 1u, 0x18FE0000u, true , CAN_HW_MB_RX, 8u, true ,   0xFF0000u },   /**< mb13 RX_PF_FE     RX 0x18FE0000 */
	{ 14u, 1u, 0x18FF0000u, true , CAN_HW_MB_RX, 8u, true ,   0xFF0000u },   /**< mb14 RX_PF_FF     RX 0x18FF0000 */
	{ 15u, 1u,      0x772u, false, CAN_HW_MB_TX, 8u, true ,        0x0u },   /**< mb15 LED_STATUS   TX 0x772 */
};


/** @brief 每个通道一张邮箱表，下标 = 通道号 */
const CanHw_MsgTableType CanHw_MsgTables[CAN_CFG_NUM_CHANNELS] = {
	{ CanHw_MsgCfgs0, (uint8_t)ARRAY_SIZE(CanHw_MsgCfgs0) },   /* 0 = CAN0 */
	{ CanHw_MsgCfgs1, (uint8_t)ARRAY_SIZE(CanHw_MsgCfgs1) },   /* 1 = CAN1 */
};

/**
 * @brief 硬件发送对象表：下标即 `Can_Write()` 的 `Hth`
 * @note  `CanIf_Cfg.c` 的 `hoh` 字段引用本表下标，不能重排。
 */
const CanHw_HohType CanHw_Hohs[CAN_HW_HOH_NUM] = {
	{ 0u,  0u,      0x123u, 8u },   /**< HTH0  CAN0 mb0  HEARTBEAT    0x123 */
	{ 0u,  3u, 0x18FF0002u, 8u },   /**< HTH1  CAN0 mb3  EXT_TX       0x18FF0002 */
	{ 1u,  0u,      0x124u, 8u },   /**< HTH2  CAN1 mb0  TEST_TX      0x124 */
	{ 0u,  4u,      0x7E8u, 8u },   /**< HTH3  CAN0 mb4  DIAG_RESP    0x7E8 */
	{ 0u, 11u,      0x500u, 8u },   /**< HTH4  CAN0 mb11 NM_TX        0x500 */
	{ 0u, 13u,      0x200u, 8u },   /**< HTH5  CAN0 mb13 COM_TX       0x200 */
	{ 1u,  2u, 0x18FE4021u, 8u },   /**< HTH6  CAN1 mb2  TX_LCSF      0x18FE4021 */
	{ 1u,  3u, 0x18FF0C21u, 8u },   /**< HTH7  CAN1 mb3  TX_CTRL      0x18FF0C21 */
	{ 1u,  4u,  0xCFDCC21u, 8u },   /**< HTH8  CAN1 mb4  TX_OEL       0xCFDCC21 */
	{ 1u,  5u, 0x18FDCD21u, 8u },   /**< HTH9  CAN1 mb5  TX_OWW       0x18FDCD21 */
	{ 1u,  6u, 0x18FE4E21u, 8u },   /**< HTH10 CAN1 mb6  TX_DOOR      0x18FE4E21 */
	{ 1u,  7u, 0x18FECA21u, 8u },   /**< HTH11 CAN1 mb7  TX_DM1       0x18FECA21 */
	{ 1u, 15u,      0x772u, 8u },   /**< HTH12 CAN1 mb15 LED_STATUS   0x772 */
};
