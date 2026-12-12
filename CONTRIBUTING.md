# 贡献指南

感谢参与 `TrafficMonitor-TokenMonitor`。当前支持 DeepSeek、Codex 和 OpenCode Go；请保持统一 provider 架构，不要为单一来源复制独立的轮询或设置页面。

## 开发环境

- Windows 10 或更高版本
- Visual Studio 2022、MSVC v143
- Desktop development with C++、MFC/ATL
- Windows 10/11 SDK
- x64 版 TrafficMonitor，用于手工加载验证

可在 Visual Studio Installer 中导入仓库根目录的 `.vsconfig`。

## 开发流程

1. 从最新的 `main` 创建短生命周期分支。
2. 修改前确认不包含本机配置、凭据、会话原文或构建产物。
3. 新增或修复行为时先补充对应测试。
4. 运行完整校验：

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File .\scripts\verify.ps1
```

5. 涉及 Codex 来源时额外运行脱敏诊断，并只在 issue/PR 中粘贴其摘要输出：

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File .\scripts\diagnose-codex.ps1 -Mode Local
```

6. 涉及打包时使用项目版本检查内容，脚本会拒绝与插件版本不一致的包名：

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File .\scripts\package.ps1 -Platform x64
```

7. 修改发布工作流或版本逻辑时，额外运行版本校验测试：

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File .\scripts\tests\validate-release-version.Tests.ps1
```

## 代码约定

- provider 通过 `IProviderAdapter::Poll()` 返回统一 `ProviderPollResult`。
- 网络、进程和文件 I/O 只能发生在 provider 工作线程，不得放入 TrafficMonitor 的 `DataRequired()` 或 UI 线程。
- 注册信息、设置字段和稳定显示项 ID 必须在 provider catalog 中声明。
- DeepSeek API Key 仅通过现有 DPAPI 边界进入 adapter；不要记录明文或解密失败内容。
- Codex Auto 只能调用本机官方 app-server，Local 只能读取已知会话目录；不得新增浏览器 Cookie 或内部 ChatGPT 端点依赖。
- 错误信息应简短、可操作且已脱敏，不得包含响应正文、会话原文、令牌或账户标识。
- Visual Studio 工程不会自动发现新文件，新增源文件时必须同步工程文件和测试工程依赖。

完整要求见 [docs/provider-integration.md](docs/provider-integration.md)，架构与命令见 [docs/development.md](docs/development.md)。

## 测试与文档

每项 provider 改动至少覆盖正常快照、部分窗口缺失、解析失败、来源失败、刷新与过期语义、稳定 ID 和设置 metadata。公共行为、隐私边界或发布内容变化时，同步更新 README、SECURITY、CHANGELOG 与对应 `docs/` 文档。

CI 的基线是：

- Debug x64 构建并运行 `TokenMonitorTests.exe`
- Release x64 构建 `TokenMonitor.dll`，用隔离配置验证 DLL 和设置页

`release` 工作流的手动运行只能生成 Actions artifact；正式 GitHub Release 必须由与项目版本一致的 `v*` 标签触发。

不要并行运行本地 `test.ps1` 与 `build.ps1`，避免 MSBuild/PDB 竞争。

## Pull Request

- 一个 PR 聚焦一个明确问题，并说明动机、行为变化和验证命令。
- UI 或任务栏文本变化应附脱敏截图。
- provider 变化应说明设置字段、来源顺序、失败语义和新增测试。
- 不要提交 API Key、TokenMonitor 配置、Codex 会话内容、原始诊断响应、PDB 或本机路径。
- 发布前检查见 [docs/release.md](docs/release.md)，安全问题请按 [SECURITY.md](SECURITY.md) 私下报告。
