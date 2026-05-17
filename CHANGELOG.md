# Changelog

## 1.0.0 - 2026-05-17

首个公开版本。

### 新增

- 支持在 TrafficMonitor 中显示 DeepSeek 总余额
- 支持基于余额快照差值显示 DeepSeek 当日消耗
- 支持显示 Codex 5 小时额度和周额度
- 支持 Codex 本地日志读取模式
- 支持 Codex 官方接口优先模式，并可单独设置官方接口刷新间隔
- 支持在设置窗口中按服务商切换配置区域
- 支持通过 DPAPI 加密保存 API Key

### 工程化

- 提供 `scripts/test.ps1`、`scripts/build.ps1`、`scripts/verify.ps1`、`scripts/package.ps1`
- 提供 GitHub Actions 持续集成和标签发布工作流
- 提供 provider 接入文档、开发约定和发布流程说明
