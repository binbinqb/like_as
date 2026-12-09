# bench/ ——— 上板验收

## 职责

**在真实硬件上证明固件按契约工作。** 静态回归证明"配置与代码自洽"，这里证明
"板子上的行为正确"：CAN 收发、时序、故障注入、A/B 切换、诊断会话。

只读硬件、不写仓库；脚本失败必须非零退出。

## 台架接线（本机当前布置）

| 资源 | 连接 | 备注 |
|---|---|---|
| Kvaser ch0 | **CAN0**，500 kbit/s | 状态上报通道（0x200 等） |
| Kvaser ch1 | **CAN1**，500 kbit/s | 控制与矩阵报文（CCVS 0x18FEF121 等） |
| J-Link | JTAG | 复位、读内存；烧写走 `tools/flash/` |
| UART2 | 115200 8N1 | Shell 与串口断言 |

Kvaser 通道号可用 `--ch0/--ch1/--channel` 覆盖；串口用 `--port COMx` 覆盖。
同一时刻**只能有一个脚本占用某路 CAN**（Kvaser 不允许同通道多句柄），
双通道用例自己用 `_can_keeper.Keeper` 占住另一路做 ACK。

## 环境变量

| 变量 | 用途 | 缺省 |
|---|---|---|
| `JLINK_EXE` | JLink.exe 路径 | 先找 SEGGER 默认安装，再扫 `C:\app\Jlink\*` |
| `ARMGCC` | 固件交叉编译工具链 | 无，构建必需 |

## 入口

```powershell
python tools/bench/led_loop_check.py            # LED 闭环（CAN1 控制 → CAN0 上报）
python tools/bench/led_loop_check.py --static   # 只打印报文/位布局，不开总线
python tools/bench/m19_check.py                 # CAN1 真实矩阵 34 RX / 6 TX
python tools/bench/m10_check.py --channel 1     # Com 信号层
python tools/bench/can_tx_all_check.py          # 6 条 Com 发送报文逐个核对
python tools/bench/com_retry_check.py           # Com 重试/超时
python tools/bench/can_restart_check.py         # 总线关闭与恢复
python tools/bench/m0_check.py --port COM5      # 启动横幅 + printf + 心跳（串口）
```

## 脚本清单

| 脚本 | 覆盖 |
|---|---|
| `m0_check` | 启动、printf 自检、心跳节拍、串口回显 |
| `m2_check` / `m3_check` | CanIf 收发 / PduR + CanTp + Dcm |
| `m4_check` / `m5_check` | NvM + FEE / DTC + Dem |
| `m6_check` / `m7_check` | 0x2E 写 DID / 0x27 安全访问 |
| `m8_check` | 多扩展帧 + 软定时器 |
| `m9_check` | CanNm / Nm / ComM |
| `m10_check` | Com 信号层 |
| `m11_check` / `m12_check` | EcuM + 调度表 / 唤醒 + STOP |
| `m14_check` | 邮箱压测 |
| `m19_check` | CAN1 真实矩阵 34 RX / 6 TX |
| `m23_check` | 信号绑定 |
| `led_loop_check` | 双向闭环：控制 → LED → 状态上报 |
| `a1_s3_check` / `a2_validity_check` / `a3_isolation_check` | RTE 隔离与信号有效性 |
| `a9_biz_check` | 业务行为 |
| `can_tx_all_check` / `com_retry_check` / `can_restart_check` | 发送、重试、总线恢复 |
| `shell.py` / `uds_req.py` | 串口 shell / UDS 请求的共用小工具 |

## 前提

固件得先烧进板子：

```powershell
.\build.bat --app=App --flash        # 构建 + J-Link 烧写 + 复位运行（一条命令）
python tools/flash/jlink_flash.py --image App --boot --run   # 只烧写（含 Boot）
python tools/flash/flash.py --image App --boot --run         # 有 IAR 时走 CSpyBat
```

本层不负责烧写，只负责验收——烧写与验收分开，失败时才能判断是"没烧对"还是
"行为不对"。

## 不要做什么

- 不要在脚本里写死固件路径：用 `_env.firmware(镜像, 文件名)`，它读 `project.json`；
- 不要多个脚本同时跑：会抢 Kvaser 通道，报的是"打开失败"而不是真实故障；
- 不要把"超时没收到"当成失败就完事：Kvaser 打开失败、板子没上电、波特率不匹配
  的表现都是超时，先打印实际收到的帧再判断。
