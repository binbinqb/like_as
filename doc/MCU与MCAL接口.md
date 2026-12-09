# like_as 的 MCU 与 MCAL 接口

在 `like_as` 中，MCAL 提供 `Dio_WriteChannel()`、`Can_SetControllerMode()` 和 `Adc_ReadGroup()` 等通用接口。CVM0146 平台通过 `*Ac.c` 实现芯片相关操作，板级配置把逻辑通道映射到具体引脚、邮箱或 ADC 输入。以红灯为例，应用调用 DIO 接口，最终由曦华 SDK 写 PTD1。

## 1. 通用接口怎样接到 CVM0146

~~~text
应用 / BSW
    → MCAL 公共接口及通用实现
    → CVM0146 的 *Ac.c
    → 曦华 SDK 驱动
    → MCU 寄存器和外设
~~~

| 位置 | 职责 |
| --- | --- |
| `src/infras/include/`、`src/infras/mcal/` | 声明公共接口，按各模块的配置做参数检查、维护状态和分发调用 |
| `src/platform/cvm0146/src/*Ac.c` | 把逻辑请求翻译为 CVM0146 的端口、控制器、邮箱或采样组 |
| `project/cvm0146_evb/config/` | 定义引脚复用、DIO 通道、CAN 邮箱、ADC 物理输入等映射 |
| `src/platform/cvm0146/sdk/` | 提供寄存器定义和 `PinsDrv`、`FlexCanDrv`、`AdcDrv` 等厂商驱动 |

**构建时**，通用的 `Dio.c` 引用 `DioAc_WriteChannel()`，CVM0146 的 `DioAc.c` 提供同名实现。平台 `CMakeLists.txt` 按功能把 AC 和 SDK 源码编入当前镜像目标，把 `Dio_Cfg.c` 等配置注册给对应模块，链接器把调用解析到平台实现。

**启动时**，`Platform_Init()` 建立厂商驱动对象 `g_mcu` 并配置时钟，EcuM 初始化表再调用 Port、Can 和 Adc。以后 AC 层从 `g_mcu` 取得已经绑定硬件基址的驱动对象，例如 PTD 和 FlexCAN0。

[平台构建脚本](../src/platform/cvm0146/CMakeLists.txt) · [平台初始化](../src/platform/cvm0146/src/platform_cvm0146.c) · [EcuM 初始化表](../project/cvm0146_evb/app/src/runtime/EcuM_Cfg.c)

## 2. GPIO 从逻辑通道到 PTD1

板载红灯接在 **PTD1**，低电平点亮。

1. **板级配置建立映射。** `Board.json` 的 `pins` 保存 `LED_R` 的端口、引脚、MUX、方向和上电初值，`dioChannels` 把它排入逻辑通道表。生成的 `Board_Cfg.h` 分别由 `Port_Cfg.c` 和 `Dio_Cfg.c` 使用。
2. **Port 初始化引脚。** `Port_Init()` 按 `Port_Config` 遍历引脚，`PortAc_PinInit()` 通过 SDK 设置 MUX、方向和初值。PTD1 配为 GPIO 输出，初始高电平。
3. **DIO 运行时写电平。** `Dio_WriteChannel()` 按逻辑通道查 `Dio_Config`，`DioAc_WriteChannel()` 取得 PTD 驱动对象，再由 `PinsDrv_WritePin()` 拉低 PTD1。

~~~text
Dio_WriteChannel(DIO_CHANNEL_LED_RED, STD_LOW)
    → Dio_Config 定位端口 D、引脚 1
    → DioAc_WriteChannel()
    → Platform_GetPort() 取得 PTD 驱动对象
    → PinsDrv_WritePin() 拉低 PTD1
~~~

**Port 管引脚的复用、方向和初值，DIO 管运行时电平。** 如果业务通过 IoHwAb 表达“灯亮”，由 IoHwAb 根据板级配置把逻辑开关转换为低有效的电平。

[Board.json](../project/cvm0146_evb/config/Board/Board.json) · [Dio.c](../src/infras/mcal/Dio/Dio.c) · [DioAc.c](../src/platform/cvm0146/src/DioAc.c) · [PortAc.c](../src/platform/cvm0146/src/PortAc.c)

## 3. CAN 从 PDU 到邮箱，再由中断通知上层

Port 先配置 CAN0 的 PTE4/PTE5 复用和 PTC1 收发器 STB。上层请求 `CAN_CS_STARTED` 后，`Can_SetControllerMode()` 调用 `CanAc_Init()`。适配层结合板级波特率、通道和邮箱表初始化 FlexCAN。正常收发还需要收发器进入 Normal，并由 CanIf 放行相应的 PDU 模式。

~~~text
发送  CanIf_Transmit → TxPduId 映射到 HTH → Can_Write → FlexCAN 邮箱
确认  FlexCAN 邮箱中断 → 取回软件 PDU 句柄 → CanIf_TxConfirmation
接收  FlexCAN 邮箱中断 → 读取 ID、长度和数据 → CanIf_RxIndication
~~~

`Can_Write()` 直接由 `CanAc.c` 实现。发送时，它根据 HTH 找到控制器和邮箱，保存软件 PDU 句柄，提交给厂商驱动。邮箱发完后再用这个句柄向 CanIf 确认。**CAN ID 是线上报文标识，HTH 是硬件发送对象句柄，TxPduId 是 CanIf 的发送编号。** 排查收发时分别核对这三层和最终的发送确认。

[Can.c](../src/infras/mcal/Can/Can.c) · [CanAc.c](../src/platform/cvm0146/src/CanAc.c) · [控制器与邮箱表](../project/cvm0146_evb/config/Can_Cfg.c) · [CanIf PDU 映射](../project/cvm0146_evb/config/CanIf_Cfg.c)

## 4. ADC 从逻辑组到物理输入

`Adc.c` 管逻辑组和转换状态，`AdcAc.c` 根据配置找到 ADC 单元和组内槽位。应用发起 `Adc_StartGroupConversion()` 后，CVM0146 适配层通过 **TRGMUX 软件触发 PDB，再由 PDB 启动 ADC 转换**。确认完成后，应用调用 `Adc_ReadGroup()` 取得整组结果。

| 逻辑组 | 物理输入 | 读数顺序 |
| --- | --- | --- |
| 组 0 | ADC0_SE12、ADC0_SE13 | POT1、VBAT 分压输入 |
| 组 1 | ADC1_SE2 | POT2 |

修改物理输入、采样时间和参考电压时，检查 `Adc_Cfg.c` 与 ADC 适配。电池电压等业务物理量的换算由 IoHwAb 完成。

[Adc.c](../src/infras/mcal/Adc/Adc.c) · [AdcAc.c](../src/platform/cvm0146/src/AdcAc.c) · [ADC 板级配置](../project/cvm0146_evb/app/config/Adc_Cfg.c)

## 5. 改动应该放在哪

- **同芯片换引脚**。先改板级硬件映射和极性，再核对生成的 Port/DIO 配置。
- **同芯片改 CAN 波特率或邮箱**。从板级波特率配置和 CAN 邮箱表入手，改报文路径时核对 CanIf 的控制器和 HTH。
- **换 MCU**。保持已有 MCAL 公共接口及其调用语义，为新芯片提供启动、时钟、IRQ、厂商驱动及对应的 AC 实现，再为新板绑定实际资源。

[配置层约定](配置层约定.md) · [CVM0146 平台实现](../src/platform/cvm0146/src/)
