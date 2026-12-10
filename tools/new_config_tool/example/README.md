# 合成最小配置示例（CAN 层）

> 用途：给新项目/新人一个**不依赖 OEM DBC/UDS 资料**的最小真源，证明自研
> `new_config_tool` 能从零渲染出可读的 C 配置；示例只用于演示与自检，
> **不参与本工程构建**（真正的真源是 `project/cvm0146_evb/config/can.yaml`）。

## 内容

`minimal_can.yaml`：1 个 CAN 通道、2 个邮箱

| 邮箱 | 方向 | 说明 |
|---|---|---|
| mb0 | TX | 0x123 周期心跳（HTH0，CanIf 宏 `CANIF_TX_HEARTBEAT`） |
| mb1 | RX | 0x321 接收（全掩码） |

## 渲染（只读校验，不写仓库）

```powershell
python tools/new_config_tool/tool.py `
  --yaml tools/new_config_tool/example/minimal_can.yaml `
  generate --out build/example_Can_Cfg.c
```

渲染结果在 `build/`（被 gitignore），不会触碰 `project/cvm0146_evb/config/`。
自检脚本：

```powershell
python tools/checks/example_config_check.py
```

它做三件事：模型校验、渲染、断言关键条目存在；不读写真实工程配置。
