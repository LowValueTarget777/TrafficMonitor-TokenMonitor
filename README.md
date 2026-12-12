# TrafficMonitor-TokenMonitor

[![CI](https://github.com/LowValueTarget777/TrafficMonitor-TokenMonitor/actions/workflows/ci.yml/badge.svg?branch=main)](https://github.com/LowValueTarget777/TrafficMonitor-TokenMonitor/actions/workflows/ci.yml)
[![Release](https://img.shields.io/github/v/release/LowValueTarget777/TrafficMonitor-TokenMonitor?display_name=tag&sort=semver)](https://github.com/LowValueTarget777/TrafficMonitor-TokenMonitor/releases)
[![License: MIT](https://img.shields.io/badge/License-MIT-yellow.svg)](LICENSE)

`TrafficMonitor-TokenMonitor` 是一个面向 [TrafficMonitor](https://github.com/zhongyang219/TrafficMonitor) 的 Windows 任务栏插件。插件文件名为 `TokenMonitor.dll`，可以同时显示 DeepSeek 余额与当日消耗，以及 Codex 与 OpenCode Go 账户当前返回的额度窗口。

当前源码版本为 **1.3.0**，发布平台为 **x64**。插件架构必须与 `TrafficMonitor.exe` 一致。

[下载最新版本](https://github.com/LowValueTarget777/TrafficMonitor-TokenMonitor/releases/latest) · [查看更新记录](CHANGELOG.md) · [报告问题](https://github.com/LowValueTarget777/TrafficMonitor-TokenMonitor/issues)

## 功能

| Provider | 显示项 | 数据来源 | 默认刷新 |
| --- | --- | --- | --- |
| DeepSeek | `DS余额`、`DS日` | 官方余额 API | 30 秒 |
| Codex | `CX5`、`CX周` | 本机官方 app-server 或本机会话快照 | 120 秒 |
| OpenCode Go | `OC5`、`OC周`、`OC月` | OpenCode Go 官方额度 API | 300 秒 |

- 每个显示项都能在 TrafficMonitor 中独立启用或关闭。
- 设置页中的 Provider 下拉框只切换当前编辑页面，不会隐藏其他 Provider 已启用的任务栏项目。
- 供应商查询、CLI 通信和会话扫描在后台执行，任务栏刷新只读取缓存。
- DeepSeek 与 OpenCode Go 的 API Key 使用 Windows DPAPI 按当前 Windows 用户加密保存。
- Codex 只显示数据源实际返回的额度窗口，不推测不存在的限制。

任务栏文本示例：

```text
DS余额:84.47  DS日:0.12  CX5:80%  CX周:27%  OC5:95%  OC周:73%  OC月:66%
```

鼠标悬停可以查看数据来源、新鲜度、最后成功时间、可用窗口、重置时间与脱敏错误摘要。

## 安装

1. 从 [Releases](https://github.com/LowValueTarget777/TrafficMonitor-TokenMonitor/releases) 下载 `TrafficMonitor-TokenMonitor-v<版本>-x64.zip`。
2. 确认正在使用 x64 版 TrafficMonitor。
3. 退出 TrafficMonitor。
4. 将压缩包中的 `TokenMonitor.dll` 放入 TrafficMonitor 的 `plugins` 目录。
5. 重新启动 TrafficMonitor，在“插件管理”中确认 `TokenMonitor` 显示为加载成功。
6. 打开插件设置，分别配置 DeepSeek、Codex 与 OpenCode Go，并勾选需要显示的项目。

发布包还包含 `README.md`、`LICENSE` 和 `CHANGELOG.md`。如果插件无法加载，请优先检查 DLL 与 TrafficMonitor 的架构是否一致，并安装最新的 Microsoft Visual C++ 运行库。

## 设置与刷新

在 TrafficMonitor 的“插件管理”中选中 TokenMonitor，点击“选项”。切换“AI 提供商”可以分别编辑三个页面，最后点“确定”一起保存。还要在 TrafficMonitor 的任务栏显示项目中勾选希望看到的项目。

- **测试连接**使用当前页面填写的参数，可能发起一次真实查询。结果只显示在对话框中，不保存草稿、不改任务栏和日消耗基线。
- **立即刷新**只查询当前供应商已保存的配置。修改 Codex 读取模式后请先点“确定”，重新打开设置再刷新。
- **运行状态**显示数据来源、上次成功时间，以及下一次轮询时间或最近错误。按钮触发后有 15 秒冷却时间。
- 在插件设置中取消某个供应商的全部显示项后，该供应商停止定时查询。仅在 TrafficMonitor 中隐藏项目不会修改插件设置。

## DeepSeek

### 配置

1. 在 DeepSeek 控制台创建 API Key。
2. 打开 TokenMonitor 设置，在 Provider 下拉框中选择 `DeepSeek`。
3. 填入 API Key，选择 `CNY` 或 `USD`，并设置刷新间隔。
4. 勾选 `余额（DS余额）` 和/或 `日消耗（DS日）`，保存设置。

DeepSeek 刷新间隔范围为 5-3600 秒。`DS日` 由当天余额快照差值估算，不代表 DeepSeek 控制台提供的精确账单；首次取得有效余额后才会建立当日基线。检测到余额增加时，只上调基线，保留当天已统计的花费。例如余额 `100 → 80 → 90 → 85`，日消耗依次为 `0 → 20 → 20 → 25`。

日消耗状态会跨重启保存，按本机日期跨天重新统计。修改 API Key 或货币后重新建立基线，不混算不同账户和币种；只切换设置页面或刷新间隔不会清零。两次轮询之间同时发生充值和消费时，余额差值无法区分两者，统计仍可能低于实际账单。

API Key 加密后保存在 TrafficMonitor 提供的插件配置目录中，不会以明文写入配置文件。DPAPI 密文与当前 Windows 用户绑定，复制到其他用户或系统后无法直接解密。

## Codex

### 前置条件

- 初次使用时，选择“Codex”并勾选 `CX5` 或 `CX周`。全新配置默认不勾选这两项。
- “自动”使用已登录的官方 Codex CLI。路径留空时，插件会检查 PATH、用户目录和 npm 常见安装目录。也可点击浏览，指定可信的本地 `codex.exe` 完整路径，不要选 `.cmd` 或 `.ps1`。插件不会验证二进制文件的发布者。
- 只希望查看已有记录、避免插件发起任何 Codex 账号请求时，选择“仅本地”。
- `Local` 模式读取 `CODEX_HOME` 中已存在的 `sessions` 和 `archived_sessions`；未设置 `CODEX_HOME` 时使用 `%USERPROFILE%\.codex`。

### 来源模式

| 模式 | 行为 |
| --- | --- |
| 自动 `Auto` | 优先通过本机官方 `codex app-server` 读取额度；失败时回退到本机会话目录 |
| 仅本地 `Local` | 只读取本机会话目录，不启动 app-server |
| 关闭 `Off` | 停止 Codex 轮询并将 Codex 项目标记为不可用 |

Codex 刷新间隔范围为 60-3600 秒，默认 120 秒。“自动”通过 [Codex App Server](https://developers.openai.com/codex/app-server/) 的 `account/rateLimits/read` 读取账户额度，复用后台进程，不发送聊天消息或兑换重置次数。CLI 可能联网。连续失败时按刷新间隔的 2、4、8 倍逐步延长重试等待，最长 1 小时，等待期间仍检查本地数据。成功后恢复正常间隔。120 秒是插件默认值，不代表官方承诺的安全频率。

只识别 Codex 主额度组及兼容的无分组数据。插件会独立识别 300 分钟窗口与 10080 分钟窗口：

- 300 分钟窗口显示为 `CX5`。
- 10080 分钟窗口显示为 `CX周`。
- 当前账户未返回某个窗口时，对应项目显示 `--`。
- `--` 表示没有可显示的新鲜值，不表示额度为 0。
- 以后重新返回对应窗口时，任务栏会自动恢复百分比。

窗口到重置时间后先显示 `--`，等待新数据。此规则也适用于 OpenCode Go。插件不会从旧快照补入最新响应中已经缺失的窗口。整个来源暂时失败时，可以短期保留仍处于新鲜期内的最后成功快照；超过新鲜度阈值后显示 `--`。

新鲜度阈值为 `max(3 × 刷新间隔, 300 秒)`，默认 Codex 设置下为 360 秒。本地来源会比较普通会话和归档会话的事件时间，选择较新的完整记录；重复读取同一文件不会延长有效期，额度尚未到重置时间也不表示记录仍然新鲜。休眠恢复或后台请求尚未完成时，读取显示缓存也会检查是否过期。

`Local` 不会主动向服务器更新额度。若长时间没有新的本地额度事件，显示 `--` 是预期行为；需要主动刷新时使用 `Auto`。保存配置失败会弹出提示，后台保存失败会显示在 tooltip 中；此时设置只在内存中生效，重启可能丢失设置或日消耗，请检查插件配置目录的写入权限和磁盘空间。

## OpenCode Go

### 配置

1. 在 [OpenCode](https://opencode.ai) 控制台创建 OpenCode Go 订阅，并获取 API Key。
2. 打开 TokenMonitor 设置，在 Provider 下拉框中选择 `OpenCode Go`。
3. 填入 API Key，并设置刷新间隔。
4. 勾选需要显示的额度窗口（`OC5`、`OC周`、`OC月`），保存设置。

OpenCode Go 刷新间隔范围为 60-3600 秒，默认 300 秒。插件查询官方额度接口，独立识别三个窗口：

- 滚动窗口（5 小时）显示为 `OC5`。
- 周窗口显示为 `OC周`。
- 月窗口显示为 `OC月`。
- 当前账户未返回某个窗口时，对应项目显示 `--`。

任务栏显示每个窗口的剩余额度百分比，tooltip 中会显示来源、新鲜度与重置时间。API Key 同样使用 Windows DPAPI 按当前 Windows 用户加密保存，不会以明文写入配置文件。

## 隐私与安全

- Codex `Auto` 只调用本机安装的官方 app-server。
- Codex `Local` 只读取已知会话目录中的额度事件。
- OpenCode Go 只调用官方额度接口，使用设置中保存的 API Key。
- 插件不读取 `auth.json`，不读取浏览器 Cookie，也不调用内部 ChatGPT 端点。
- 诊断脚本不输出账户标识、令牌、原始 JSONL、原始 RPC 响应或完整 stderr。
- 任务栏和 tooltip 只显示余额、额度与脱敏状态摘要。
- CI 和发布工作流不需要任何 Provider 凭据。

提交 issue 前请移除 API Key、账户信息、本机路径、会话内容和其他敏感数据。漏洞报告方式见 [SECURITY.md](SECURITY.md)。

## 故障排查

### 插件加载失败

1. 确认 TrafficMonitor 与 `TokenMonitor.dll` 都是 x64。
2. 确认 DLL 位于 TrafficMonitor 的 `plugins` 目录，而不是压缩包子目录。
3. 完全退出并重新启动 TrafficMonitor，插件 DLL 在进程运行期间无法安全替换。
4. 安装 Microsoft Visual C++ 运行库后重试。

### Codex 持续显示 `--`

在仓库目录运行脱敏诊断。下面的第一条只读本地记录，第二条会尝试用已登录的 CLI 查询额度。脚本不会读取插件配置，可用 `-RefreshSeconds` 和 `-CliPath` 指定与插件一致的参数。

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File .\scripts\diagnose-codex.ps1 -Mode Local
powershell -NoProfile -ExecutionPolicy Bypass -File .\scripts\diagnose-codex.ps1 -Mode Auto -RefreshSeconds 120
```

建议依次检查：

1. 先在设置中检查来源和最近错误。如果终端能运行 `codex --version` 但插件找不到 CLI，手动指定 `codex.exe`，或重启 TrafficMonitor 让新的 PATH 生效。
2. 在 Codex CLI 中确认已登录，并完成一次正常请求。
3. `Auto` 失败时尝试 `Local`。
4. 确认 `CODEX_HOME` 下存在近期会话数据。
5. 若 `CX周` 正常而 `CX5` 为 `--`，通常表示账户当前没有返回 5 小时窗口。

诊断脚本成功取得当前快照时退出码为 `0`，否则返回非零退出码并提供脱敏错误分类。

## 从源码构建

### 环境

- Windows 10 或更高版本
- Visual Studio 2022
- MSVC v143
- MFC/ATL
- Windows 10/11 SDK
- PowerShell 5.1 或 PowerShell 7

可以在 Visual Studio Installer 中导入仓库根目录的 `.vsconfig` 安装所需组件。

### 命令

```powershell
# Debug x64 测试
powershell -NoProfile -ExecutionPolicy Bypass -File .\scripts\test.ps1 -Configuration Debug -Platform x64

# Release x64 构建
powershell -NoProfile -ExecutionPolicy Bypass -File .\scripts\build.ps1 -Configuration Release -Platform x64

# 完整验证
powershell -NoProfile -ExecutionPolicy Bypass -File .\scripts\verify.ps1

# 生成 ZIP 和 SHA256
powershell -NoProfile -ExecutionPolicy Bypass -File .\scripts\package.ps1 -Platform x64
```

插件输出到 `bin/x64/Release/TokenMonitor.dll`，发布包输出到 `dist/`。

## 自动构建与发布

- Pull Request、`main` 推送和手动运行 `ci` 工作流时，会执行 Debug x64 测试、Release x64 构建和隔离的 DLL 加载检查，并上传 DLL 制品。
- 手动运行 `release` 工作流时，只验证并上传 ZIP/SHA256 Actions 制品，不创建 GitHub Release。
- 推送与插件版本一致的 `v<major>.<minor>.<patch>` 标签时，才会自动创建正式 GitHub Release。
- 标签、项目元数据和打包版本不一致时，发布会立即失败。

完整发布步骤见 [发布指南](docs/release.md)，建议的分支保护规则见 [main 分支保护建议](docs/branch-protection.md)。

## 项目结构

```text
TrafficMonitor-TokenMonitor/
|-- TokenMonitor/                  # TrafficMonitor 插件 DLL
|   |-- core/                      # 配置、Provider 注册、轮询与快照
|   |-- providers/deepseek/        # DeepSeek Adapter
|   |-- providers/codex/           # Codex Adapter
|   |-- providers/opencode/        # OpenCode Go Adapter
|   `-- util/                      # HTTP、DPAPI、时间与本机来源工具
|-- TokenMonitorTests/             # x64 测试工程
|-- scripts/                       # 构建、测试、诊断、版本校验与打包
|-- docs/                          # 开发、Provider 接入、安全与发布文档
`-- .github/workflows/             # CI 与标签发布工作流
```

新增 Provider 的统一入口是 `IProviderAdapter::Poll()`。架构与开发命令见 [开发指南](docs/development.md)，接入约定与测试要求见 [Provider 接入指南](docs/provider-integration.md)。

## 参与贡献

提交改动前请阅读 [CONTRIBUTING.md](CONTRIBUTING.md)，并运行：

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File .\scripts\verify.ps1
```

请勿提交 API Key、TokenMonitor 配置、Codex 会话、原始诊断响应、PDB、构建产物或包含本机路径的文件。

## 许可证与致谢

本项目由 `lowvaluetarget` 维护，基于 [MIT License](LICENSE) 开源。

感谢 [TrafficMonitor](https://github.com/zhongyang219/TrafficMonitor) 提供插件宿主与接口。Codex 数据来源设计参考了 [steipete/CodexBar](https://github.com/steipete/CodexBar) 的公开思路；CodexBar 使用 [MIT License](https://github.com/steipete/CodexBar/blob/main/LICENSE)。本项目未复制 CodexBar 的无关多 Provider 实现。
