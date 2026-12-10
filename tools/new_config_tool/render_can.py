# -*- coding: utf-8 -*-
"""新配置工具：CAN 层 C 代码渲染。

输入是 `model.CanModel`，输出 `Can_Cfg.c` 文本。只做"数据 → 文本"，
所有校验在 model 里完成；这里不猜、不兜底。
"""

HEADER = '''/**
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

'''

FOOTER = '''
/** @brief 每个通道一张邮箱表，下标 = 通道号 */
const CanHw_MsgTableType CanHw_MsgTables[CAN_CFG_NUM_CHANNELS] = {
%s};

/**
 * @brief 硬件发送对象表：下标即 `Can_Write()` 的 `Hth`
 * @note  `CanIf_Cfg.c` 的 `hoh` 字段引用本表下标，不能重排。
 */
const CanHw_HohType CanHw_Hohs[CAN_HW_HOH_NUM] = {
%s};
'''


def _hex(value):
	return "0x%Xu" % value


def render(model):
	parts = [HEADER]

	# 上下文与通道配置
	parts.append("/** @brief 每通道运行上下文（控制器状态），驱动运行期改写 */\n")
	parts.append("static Can_ChannelContextType Can_ChannelContexts[CAN_CFG_NUM_CHANNELS];\n\n")
	parts.append("/** @brief 通道配置表（字段名与 Can_Priv.h 结构体一致） */\n")
	parts.append("static const Can_ChannelConfigType Can_ChannelConfigs[CAN_CFG_NUM_CHANNELS] = {\n")
	for channel in model.channels:
		parts.append("\t{\n")
		parts.append("\t\t.context      = &Can_ChannelContexts[%d],\n" % channel.index)
		parts.append("\t\t.baudrate     = BOARD_CAN%d_BITRATE,\n" % channel.index)
		parts.append("\t\t.samplePoint  = (uint8_t)CAN_CFG_SAMPLE_POINT,\n")
		parts.append("\t\t.hwInstanceId = %du,\n" % channel.index)
		parts.append("\t},\n")
	parts.append("};\n\n")

	# 硬件实例映射
	count = len(model.channels)
	mapping = ", ".join("%du" % channel.index for channel in model.channels)
	parts.append("/** @brief 硬件实例 → 通道号映射（两路一一对应） */\n")
	parts.append("static const uint8_t Can_HwIns2ChlMap[%d] = { %s };\n\n" % (count, mapping))

	parts.append("const Can_ConfigType Can_Config = {\n")
	parts.append("\t.channelConfigs     = Can_ChannelConfigs,\n")
	parts.append("\t.hwIns2ChlMap       = Can_HwIns2ChlMap,\n")
	parts.append("\t.numOfChannels      = (uint8_t)CAN_CFG_NUM_CHANNELS,\n")
	parts.append("\t.sizeOfhwIns2ChlMap = (uint8_t)ARRAY_SIZE(Can_HwIns2ChlMap),\n")
	parts.append("};\n\n")

	# 邮箱表
	id_width = max([len(_hex(box.can_id)) for ch in model.channels for box in ch.mailboxes] or [6])
	mask_width = max([len(_hex(box.hw_mask())) for ch in model.channels
	                  for box in ch.mailboxes if not box.is_tx] or [10])
	for channel in model.channels:
		parts.append("/** @brief CAN%d 邮箱表 */\n" % channel.index)
		parts.append("static const CanHw_MsgCfgType CanHw_MsgCfgs%d[] = {\n" % channel.index)
		for box in channel.mailboxes:
			if box.note:
				parts.append("\t/* %s */\n" % box.note)
			parts.append(
				"\t{ %2du, %du, %*s, %-5s, %-12s, %du, %-5s, %*s },"
				"   /**< mb%-2u %-12s %s 0x%X */\n" % (
					box.mb, box.len, id_width, _hex(box.can_id),
					"true" if box.ext else "false",
					"CAN_HW_MB_TX" if box.is_tx else "CAN_HW_MB_RX",
					box.dlc, "true" if box.int_enable else "false",
					mask_width, _hex(box.hw_mask()),
					box.mb, box.name, box.dir, box.can_id))
		parts.append("};\n\n")

	table_rows = "".join(
		"\t{ CanHw_MsgCfgs%d, (uint8_t)ARRAY_SIZE(CanHw_MsgCfgs%d) },   /* %d = CAN%d */\n"
		% (channel.index, channel.index, channel.index, channel.index)
		for channel in model.channels)

	hth_rows = []
	hth_by_number = {}
	for channel in model.channels:
		for box in channel.mailboxes:
			if box.is_tx:
				hth_by_number[box.hth] = (channel, box)
	for hth in sorted(hth_by_number):
		channel, box = hth_by_number[hth]
		hth_rows.append(
			"\t{ %du, %2du, %*s, %du },   /**< HTH%-2d CAN%u mb%-2u %-12s 0x%X */\n"
			% (channel.index, box.mb, id_width, _hex(box.can_id), box.dlc,
			   hth, channel.index, box.mb, box.name, box.can_id))

	parts.append(FOOTER % (table_rows, "".join(hth_rows)))
	return "".join(parts)
