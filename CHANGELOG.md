# Changelog

## 1.2.0 - 2026-08-15

### 新增

- 新增 OpenCode Go Provider：通过官方额度接口显示 5 小时滚动、周、月三个额度窗口（`OC5`、`OC周`、`OC月`），API Key 使用 DPAPI 按当前 Windows 用户加密保存。
- 新增 `scripts/diagnose-opencode.ps1` 脱敏诊断脚本，用于检查 OpenCode Go API Key、额度接口与响应格式。

## 1.1.0 - 2026-07-15

### 新增

- Codex 支持 `Auto`、`Local`、`Off` 三种来源模式；Auto 优先调用本机官方 app-server，并回退到已知会话目录。
- 新增脱敏的 `scripts/diagnose-codex.ps1`，用于检查 CLI、app-server、额度窗口与快照新鲜度。
- 发布包包含 `TokenMonitor.dll`、`README.md`、`LICENSE` 和 `CHANGELOG.md`。

### 调整

- provider 核心统一为 `IProviderAdapter::Poll()`、稳定显示项 ID、注册 metadata 与独立工作线程轮询。
- 设置模型收敛为 DeepSeek 和 Codex 两个 provider，各自保留独立刷新间隔与显示项目。
- Codex 仅展示来源实际返回的额度窗口；账户未返回 5 小时限制时不再假定该窗口存在。
- 配置文件增加完整 JSON 校验与损坏保护，后台线程生命周期不再依赖 DLL 静态析构。
- Codex 脱敏诊断增加 app-server 与本地来源的分类状态摘要。
- 修复本地 Codex 事件超过五分钟后仍有有效额度窗口却被错误隐藏的问题。
- 任务栏显示项在标签与数值之间统一加入冒号。
- CI 固定执行 Debug x64 测试与 Release x64 构建。
- CI 增加最小权限、并发取消和可下载 DLL 制品；发布流程增加严格版本校验，手动运行不再创建正式 Release。
- 重写公开 README、安全、开发、provider 接入与发布文档，并清理过期规划说明。

## 1.0.0 - 2026-05-17

首个公开版本。

### 新增

- 支持在 TrafficMonitor 中显示 DeepSeek 总余额与当日消耗。
- 支持显示 Codex 5 小时额度与周额度。
- 支持在设置窗口中分别配置 DeepSeek 与 Codex。
- 支持通过 Windows DPAPI 加密保存 DeepSeek API Key。

### 工程化

- 提供构建、测试、校验和打包脚本。
- 提供 GitHub Actions 持续集成。
- 提供开发、provider 接入和发布流程文档。
