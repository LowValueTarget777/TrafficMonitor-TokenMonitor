# 开发指南

本文说明 `TrafficMonitor-TokenMonitor` 的架构、日常命令与开发边界。内置 DeepSeek、Codex 和 OpenCode Go。

## 架构

```text
TrafficMonitor UI / DataRequired()
             |
             v
     RuntimeSnapshot（只读）
             ^
             |
 ProviderMonitorService（调度、缓存、过期）
       |                     |                      |
       v                     v                      v
 DeepSeek adapter       Codex adapter        OpenCode Go adapter
   HTTP + DPAPI       app-server / sessions     HTTP + DPAPI
```

- `TokenMonitor/` 负责 TrafficMonitor 插件入口、设置窗口和展示。
- `TokenMonitor/core/` 负责 provider 注册、配置、工作线程、快照和过期语义。
- `TokenMonitor/providers/deepseek/` 、`providers/codex/` 与 `providers/opencode/` 实现统一 `IProviderAdapter::Poll()`。
- `TokenMonitor/util/` 提供 HTTP、DPAPI、时间、JSON 与 Codex 本机来源工具。
- `DataRequired()` 只读取已发布快照，不执行网络、进程或文件 I/O。

每个 provider 有一个固定工作线程。关闭时释放 adapter 并休眠，保存无关页面不重建连接。配置变动后只接受连接参数一致且仍启用的结果；失败刷新可以短期保留仍然新鲜的上次成功快照，超过过期阈值后展示 `--`。

`GetSnapshot()` 在返回缓存副本时按当前时钟检查 `max(3 × 刷新间隔, 300 秒)`，不执行磁盘或网络 I/O。`fetched_at_unix` 必须是数据实际取得的时间，本地日志来源使用事件时间，不得用文件读取时间刷新旧数据。

`ApplyConfiguration()` 返回配置是否保存成功，失败时新设置仍在内存中生效，调用方必须向用户说明未落盘。后台持久化错误通过 `RuntimeSnapshot::persistence_error` 提供给显示层，后续成功保存清除错误。日消耗状态保存实际币种；凭据或货币设置改变时清除旧基线和缓存，同一凭据重新加密不视为账户变化。

### 1.3.0 运行机制

- `ReadPresentationIfChanged()` 按版本读取同一时刻的配置和快照，窗口重置与整体过期也会触发版本递增。没有变化时不重复生成任务栏和悬浮提示字符串。
- `TestConnection()` 在该供应商的工作线程中创建临时 adapter，以 future 返回结果。不要捕获窗口句柄或发布测试快照。立即刷新只唤醒目标线程。
- Codex 自动模式复用 app-server，使用初始化握手和独立请求 ID。正常请求和探测共用工作线程的重试策略，成功后至少间隔 15 秒，连续失败逐步退避到 1 小时。仅本地模式不启动 CLI。
- `CodexSessionIndex` 按文件大小和修改时间跳过未变化的日志。首次读取按 64 KiB 分块从末尾查找，单文件最多回看 8 MiB。单轮累计达到 16 MiB 后暂缓打开下一个变化文件。文件追加时校验旧边界的哈希并重读上次未完成的行。每轮一次性枚举文件名、大小与修改时间，不依赖目录时间戳判断是否有新会话。
- `verify.ps1` 除编译与单元测试外，还用临时目录和合成会话加载 Release DLL，检查导出入口、版本、七个稳定 ID、仅周额度和对话框资源。此步骤不代替 TrafficMonitor 真机验收。

## 开发环境

- Windows 10 或更高版本
- Visual Studio 2022、MSVC v143
- Desktop development with C++、MFC/ATL
- Windows 10/11 SDK
- PowerShell 5.1 或 PowerShell 7

仓库根目录的 `.vsconfig` 可用于安装 Visual Studio 组件。当前发布和 CI 平台均为 x64，手工加载时必须使用 x64 TrafficMonitor。

## 构建与测试

```powershell
# Debug x64 测试
powershell -NoProfile -ExecutionPolicy Bypass -File .\scripts\test.ps1 -Configuration Debug -Platform x64

# Release x64 插件
powershell -NoProfile -ExecutionPolicy Bypass -File .\scripts\build.ps1 -Configuration Release -Platform x64

# 依次执行上述基线
powershell -NoProfile -ExecutionPolicy Bypass -File .\scripts\verify.ps1
```

不要并行执行 `test.ps1` 与 `build.ps1`，否则共享的 MSBuild/PDB 输出可能发生竞争。CI 在 `windows-2022` 上执行同样的 Debug x64 tests 与 Release x64 build。

Codex 来源排障使用：

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File .\scripts\diagnose-codex.ps1
powershell -NoProfile -ExecutionPolicy Bypass -File .\scripts\diagnose-codex.ps1 -Mode Local
```

诊断输出必须保持脱敏；不要为了排障打印原始 RPC、JSONL 或 stderr。

## 配置模型

provider 设置保存在 `PluginSettings::providers` 中。DeepSeek 字段为 `api_key_encrypted`、`currency_preference`、`refresh_seconds`；Codex 字段为 `source_mode`、`refresh_seconds`、`cli_path`；OpenCode Go 使用 `api_key_encrypted`、`refresh_seconds`。显示开关使用稳定 ID，而不是数组位置或界面文案。

范围与默认值：

| Provider | 刷新范围 | 默认值 | 其他设置 |
| --- | --- | --- | --- |
| DeepSeek | 5–3600 秒 | 30 秒 | DPAPI API Key、CNY/USD |
| Codex | 60–3600 秒 | 120 秒 | Auto/Local/Off、可选 CLI 路径 |
| OpenCode Go | 60–3600 秒 | 300 秒 | DPAPI API Key |

设置页由 `ProviderDialogLayout` metadata 驱动。复用已有字段或显示项时通常无需修改 `OptionsDlg.cpp`；只有新增控件类型时才扩展枚举、文案、绑定和测试。

配置加载器会识别旧版 Codex 模式/刷新字段和已移除 provider 条目，仅用于一次性迁移：支持的数据映射到 schema v2，不支持的 provider 及其凭据会被丢弃，后续保存不会再写回旧字段。配置文件会先完成整体 JSON 校验；文件损坏或截断时只报告错误，不会用默认配置覆盖原文件。

## Provider 开发

统一入口为：

```cpp
class IProviderAdapter
{
public:
    virtual ~IProviderAdapter() = default;
    virtual ProviderPollResult Poll() = 0;
};
```

adapter 只处理来源协议并返回快照或脱敏错误。注册、设置字段、稳定 ID、生命周期、线程与测试要求见 [provider-integration.md](provider-integration.md)。

## 安全边界

- DeepSeek 和 OpenCode Go 的 API Key 使用 Windows DPAPI 绑定当前用户；adapter 只在后台 `Poll()` 中临时解密并及时清理明文。
- Codex Auto 启动本机官方 app-server；Local 只读 `sessions` 与 `archived_sessions`。
- 不读取 `auth.json` 或浏览器 Cookie，不调用内部 ChatGPT 端点。
- 不提交 TokenMonitor 配置、Codex 会话、凭据、用户路径、原始诊断内容或未脱敏截图。
- 错误摘要不得包含授权头、响应正文、账户标识或完整 stderr。

## 手工检查

提交前至少确认：

- x64 插件可被 x64 TrafficMonitor 加载，设置窗口可正常打开。
- DeepSeek 页面只显示 API Key、刷新、币种、余额与日消耗。
- Codex 页面只显示 Auto/Local/Off、刷新、CLI 路径、5 小时与周窗口。
- OpenCode Go 页面包含 API Key、刷新、5 小时、周与月窗口。
- 切换设置页不会丢失尚未保存的另一 provider 配置。
- 账户未返回 5 小时窗口时，`CX5` 不显示伪造值。
- 来源失败或快照过期时显示 `--`，tooltip 中没有凭据或原始内容。
- `scripts/verify.ps1` 通过，打包内容与 [release.md](release.md) 一致。

## 版本与发布

版本发布需要同步插件元数据、资源版本、`CHANGELOG.md` 与打包参数。日常文档或 CI 修改不得顺带更改版本。完整流程见 [release.md](release.md)。
