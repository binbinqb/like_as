/**
 * @file    CanAcDbg.c
 * @brief   CAN 平台层的调试接口（寄存器快照 / 发帧探针 / 接收状态）
 *
 * @details 只在 `CANAC_DEBUG_SUPPORT=y` 时编译（Kconfig 在 Can 模块菜单）。
 *          关掉后本文件编译为空，调用点由同一宏保护（`can_cmd.c`、boot `main.c`）。
 *
 *          为什么单独成文件：这些都是"出问题时才用"的代码，占核心驱动的
 *          阅读篇幅却不参与正常收发路径。拆开后 `CanAc.c` 只描述收发与状态。
 *
 * @author  binbina
 * @version V2.0.0
 */

#ifdef CANAC_DEBUG_SUPPORT

#include "CanAc_Dbg.h"
#include "CanAc_Local.h"

/* ============================ [ 调试 ] ============================ */

/**
 * @brief 打印控制器的关键寄存器（**仅供 bring-up 排查**）
 * @param[in] controller 通道号
 *
 * @details 为什么会需要它：bus-off 是"硬件状态机内部的事"，
 *          AUTOSAR 接口只能看到"当前是否 bus-off"，看不到
 *          `TEC/REC`、`FLTCONF`、`BOFFMSK` 这些决定性证据。
 *          排查"为什么没进中断"时，第一步永远是确认
 *          **错误计数到底涨没涨**——涨了说明总线真的在错，
 *          没涨说明帧根本没发出去，两个方向的修法完全相反。
 */
void CanAc_DbgDump(uint8_t controller)
{
	FlexCanDrvType *obj;
	const FlexCanRegType *r;
	uint32_t mcr;
	uint32_t ctrl1;
	uint32_t ecr;
	uint32_t esr1;

	obj = CanAc_DriverObj(controller);
	if (obj == NULL) {
		return;
	}
	r = obj->flexCanReg;

	mcr   = r->MCR;
	ctrl1 = r->CTRL1;
	ecr   = r->ECR;
	esr1  = r->ESR1;

	Platform_Printf("[canreg] ch%u mcr=%08x ctrl1=%08x ecr=%08x esr1=%08x\n",
	                (unsigned)controller, (unsigned)mcr, (unsigned)ctrl1,
	                (unsigned)ecr, (unsigned)esr1);
	/* 中断使能与标志：排查"收不到帧"的第一现场。
	 * mb5（0x7E0）对应 IMASK1 的 bit5 —— 若这里是 0，说明
	 * `FlexCanDrv_EnableMsgObjInterrupt()` 没生效，帧收进来也不会进中断。 */
	Platform_Printf("[canreg]  IMASK1=%08x IFLAG1=%08x IMASK2=%08x\n",
	                (unsigned)r->IMASK1, (unsigned)r->IFLAG1, (unsigned)r->IMASK2);
	Platform_Printf("[canreg]  waitFailed=%u \n", (unsigned)(obj->waitFailed ? 1u : 0u));
	Platform_Printf("[canreg]  TEC=%u REC=%u FLTCONF=%u BOFFINT=%u BOFFMSK=%u ERRMSK=%u\n",
	                (unsigned)((ecr >> FLEXCAN_ECR_TXERRCNT_SHIFT) & 0xFFu),
	                (unsigned)((ecr >> FLEXCAN_ECR_RXERRCNT_SHIFT) & 0x7Fu),
	                (unsigned)((esr1 & FLEXCAN_ESR1_FLTCONF_MASK) >> FLEXCAN_ESR1_FLTCONF_SHIFT),
	                (unsigned)((esr1 & FLEXCAN_ESR1_BOFFINT_MASK) >> FLEXCAN_ESR1_BOFFINT_SHIFT),
	                (unsigned)((ctrl1 & FLEXCAN_CTRL1_BOFFMSK_MASK) >> FLEXCAN_CTRL1_BOFFMSK_SHIFT),
	                (unsigned)((ctrl1 & FLEXCAN_CTRL1_ERRMSK_MASK) >> FLEXCAN_CTRL1_ERRMSK_SHIFT));
}

/* ============================ [ 主动发帧自检（bring-up） ] ============================ */

/**
 * @brief 忙等若干轮（约 30 ns/轮 @120 MHz）
 *
 * @details @section CANAC_PROBE_SPIN 为什么不用 `Platform_NowMs()`
 *          boot 的精简初始化里 SysTick 未必已经跑起来，用毫秒接口等一个
 *          "可能永远不前进"的计数会直接挂死。忙等的代价是时间不准，
 *          而这里只需要"发出去了、等一会儿"，不需要精确。
 */
static void CanAc_DbgSpin(uint32_t loops)
{
	volatile uint32_t i;

	for (i = 0u; i < loops; i++) {
		__asm volatile ("nop");
	}
}

/**
 * @brief 在一次调用里完成"看配置 → 发帧 → 看错误计数"三步
 *
 * @details 判读方法（一次运行就能定性，不必再猜）：
 *
 *          | 串口输出 | 含义 | 下一步 |
 *          |----------|------|--------|
 *          | `mbN cs=...0` 低 4 位为 `0` | 邮箱没被配置 | 查 `Can_Init`/`CanAc_Init` 是否真的跑过 |
 *          | `TEC` 一路上涨到 128+ | 帧发出去了但**没有节点 ACK** | 收发器没上总线 / 线束 / 终端电阻 |
 *          | `TEC` 保持 0，`IFLAG1` 的 TX 位被置起 | 发送完全正常 | 问题在 RX 侧（RXD、PE4、对端没发） |
 *          | `REC` 上涨、`FLTCONF` 变成 1 | 收到过波形但**位错误** | 波特率对不上（时钟或位时序） |
 *
 * @param[in] controller 通道号
 * @note  发送用的 ID/DLC 来自 `Can_HwCfg.h` 的诊断响应句柄，
 *        所以**只能在诊断邮箱已经配好之后**调用（即 `Can_Init` 之后）。
 */
void CanAc_DbgProbe(uint8_t controller)
{
	FlexCanDrvType *obj;
	const FlexCanRegType *r;
	const CanHw_HohType *hoh;
	Can_PduType pdu;
	uint8_t data[8];
	uint32_t mbRx = 0xFFFFFFFFu;
	uint32_t mbTx;
	uint32_t i;
	uint32_t u0;

	/* 分步检查点：探针本身也会出问题（第一版就卡在第一次打印之前，
	 * 串口静默 4 s 后被复位）。带编号打印，一次就能看出停在哪一步。 */
	Platform_Printf("[probe] 1 enter\n");

	if (controller >= CAN_CFG_NUM_CHANNELS) {
		Platform_Printf("[probe] 1b bad controller\n");
		return;
	}
	obj = CanAc_DriverObj(controller);
	if (obj == NULL) {
		Platform_Printf("[probe] 1c obj=NULL\n");
		return;
	}
	r = obj->flexCanReg;
	Platform_Printf("[probe] 2 num=%u\n", (unsigned)CanAc_MsgCount(controller));

	/* 从翻译后的邮箱表里反查"哪个邮箱在收 0x7E0" ——
	 * 不写死 mb5：改了 `Can_Cfg.c` 的邮箱分配，这里自动跟着走 */
	for (i = 0u; i < (uint32_t)CanAc_MsgCount(controller); i++) {
		if ((CanAc_MsgCfg(controller, (uint8_t)i)->msgId == CAN_HW_ID_DIAG_REQ) &&
		    (CanAc_MsgCfg(controller, (uint8_t)i)->msgType == FLEXCANDRV_MSGTYPE_RX)) {
			mbRx = (uint32_t)CanAc_MsgCfg(controller, (uint8_t)i)->msgBufId;
			break;
		}
	}
	hoh  = &CanHw_Hohs[CAN_HW_HTH_DIAG_RESP];
	mbTx = (uint32_t)hoh->msgBufId;
	Platform_Printf("[probe] 3 mbRx=%u mbTx=%u\n", (unsigned)mbRx, (unsigned)mbTx);

	/* 单个邮箱占 4 个 32 位字：CS / ID / DATA0-3 / DATA4-7。
	 * 每一读单独一行打印：上一版把三读塞进一条 printf，结果停在
	 * "读了但没打出来"的中间态，分不清是读越界还是打印出问题。
	 *
	 * @warning **不要读 `RXIMR[]`**。本片的 FlexCAN 只解码到 `base+0x87F`
	 *          （MSGBUF 之后就没有了），读 `RXIMR[5]` 即 `base+0x894`
	 *          会立刻触发精确总线错：
	 *          @code
	 *          cfsr=00008200 (BFSR: PRECERR|BFARVALID)  BFAR=40038894
	 *          @endcode
	 *          顺带说明 `flexcan_reg.h` 里 `RXIMR[128]` / `HR_TIME_STAMP` /
	 *          `ENHRXFIFO` 这些后续成员**不适用于本片**，只能当偏移占位看。
	 */
	if (mbRx < 128u) {
		u0 = r->MSGBUF[mbRx * 4u];
		Platform_Printf("[probe] 4a cs=%08x\n", (unsigned)u0);
		u0 = r->MSGBUF[(mbRx * 4u) + 1u];
		Platform_Printf("[probe] 4b id=%08x\n", (unsigned)u0);
	} else {
		Platform_Printf("[probe] 4 邮箱表里没有 0x7E0 的 RX 项！\n");
	}
	u0 = r->MSGBUF[mbTx * 4u];
	Platform_Printf("[probe] 5a txcs=%08x\n", (unsigned)u0);
	u0 = r->MSGBUF[(mbTx * 4u) + 1u];
	Platform_Printf("[probe] 5b txid=%08x\n", (unsigned)u0);

	/* 数据填一个容易在示波器/上位机上认出来的图案 */
	for (i = 0u; i < 8u; i++) {
		data[i] = (uint8_t)(0xA0u + i);
	}

	pdu.swPduHandle = 0u;
	pdu.length      = 8u;
	pdu.id          = CAN_HW_ID_DIAG_RESP;
	pdu.sdu         = data;

	Platform_Printf("[probe] 6 send x8\n");

	for (i = 0u; i < 8u; i++) {
		/* 逐帧打一个编号：卡在第几帧一目了然（发送邮箱可能一直是
		 * TX pending，第二帧就写不进去） */
		Platform_Printf("[%u]", (unsigned)i);
		(void)Can_Write((Can_HwHandleType)CAN_HW_HTH_DIAG_RESP, &pdu);
		CanAc_DbgSpin(40000u);      /* 约 1.2 ms，够发完 8 帧 */
	}

	Platform_Printf("\n[probe] 7 after TX x8: ecr=%08x tec=%u rec=%u fltconf=%u\n",
	                (unsigned)r->ECR,
	                (unsigned)((r->ECR >> FLEXCAN_ECR_TXERRCNT_SHIFT) & 0xFFu),
	                (unsigned)((r->ECR >> FLEXCAN_ECR_RXERRCNT_SHIFT) & 0x7Fu),
	                (unsigned)((r->ESR1 & FLEXCAN_ESR1_FLTCONF_MASK) >> FLEXCAN_ESR1_FLTCONF_SHIFT));
	Platform_Printf("[probe] 8 IFLAG1=%08x（bit4=TX完成 bit5=RX0x7E0 命中）\n",
	                (unsigned)r->IFLAG1);
}

void CanAc_DbgStatus(uint8_t controller)
{
	FlexCanDrvType *obj;
	const FlexCanRegType *r;
	uint32_t mbRx = 0xFFFFFFFFu;
	uint32_t i;

	if (controller >= CAN_CFG_NUM_CHANNELS) {
		return;
	}
	obj = CanAc_DriverObj(controller);
	if (obj == NULL) {
		return;
	}
	r = obj->flexCanReg;

	for (i = 0u; i < (uint32_t)CanAc_MsgCount(controller); i++) {
		if ((CanAc_MsgCfg(controller, (uint8_t)i)->msgId == CAN_HW_ID_DIAG_REQ) &&
		    (CanAc_MsgCfg(controller, (uint8_t)i)->msgType == FLEXCANDRV_MSGTYPE_RX)) {
			mbRx = (uint32_t)CanAc_MsgCfg(controller, (uint8_t)i)->msgBufId;
			break;
		}
	}

	/* 一行打完：中断次数 / 累计帧数 / 诊断邮箱已收帧数 / 邮箱 CS / IFLAG1。
	 * 五个量放一起看才知道是"没收到"还是"收到了没人取"。 */
	if (mbRx < CANAC_MAX_MB) {
		Platform_Printf("[st] isr=%u rx=%u mb%u=%u cs=%08x iflag=%08x\n",
		                (unsigned)Platform_CanIsrCount(controller),
		                (unsigned)Platform_CanRxTotal(controller),
		                (unsigned)mbRx,
		                (unsigned)Platform_CanRxByMb(controller, (uint8_t)mbRx),
		                (unsigned)r->MSGBUF[mbRx * 4u],
		                (unsigned)r->IFLAG1);
	} else {
		Platform_Printf("[st] isr=%u rx=%u (no diag rx mb) iflag=%08x\n",
		                (unsigned)Platform_CanIsrCount(controller),
		                (unsigned)Platform_CanRxTotal(controller),
		                (unsigned)r->IFLAG1);
	}
}

#endif /* CANAC_DEBUG_SUPPORT */
