# 安全策略

## 支持范围

安全修复面向 `main` 分支上的最新代码和最新公开版本。旧版本可能不再单独修复。

## 凭据与本机数据

- DeepSeek API Key 使用 Windows DPAPI 按当前用户加密后保存在 TrafficMonitor 插件配置目录。
- Codex Auto 会启动本机已安装的官方 `codex app-server`，通过其标准输入/输出读取额度摘要。CLI 可能联网。只选择来自可信安装的本地 `codex.exe`，插件不会验证其发行者。自动查询和测试连接共享冷却与失败退避。要避免插件发起 Codex 账号查询，请使用“仅本地”或“关闭”。
- Codex Local 只读取 `CODEX_HOME`（未设置时为当前用户的 `.codex` 目录）下已知的 `sessions` 与 `archived_sessions` 会话目录。
- 插件和诊断脚本都不读取 `auth.json`，不读取浏览器 Cookie，也不调用任何内部 ChatGPT 端点。
- Codex 会话文件可能包含敏感内容。实现只提取额度字段，但文件本身不得附到 issue、PR 或发布包。

## 日志与诊断

`scripts/diagnose-codex.ps1` 只报告可执行文件可用性、版本、app-server 初始化状态、选中来源、窗口摘要、新鲜度与有限错误分类。它不得输出账户标识、凭据文件内容、Token、原始 JSONL 行、原始 RPC 响应正文或完整 stderr。

开发和排障时还应遵守：

- 不记录请求授权头、API Key、Cookie、会话原文或响应正文。
- 不把 TokenMonitor 配置、Codex 目录、用户目录绝对路径或未脱敏截图提交到仓库。
- 错误消息只保留定位类别与修复建议，并限制长度。
- 发布包只能包含 `TokenMonitor.dll`、`README.md`、`LICENSE` 和 `CHANGELOG.md`。

## 漏洞报告

请勿在公开 issue 中披露可利用细节或敏感样本。优先使用 GitHub Private Vulnerability Reporting；如果仓库尚未启用该功能，请通过维护者公开资料中的私下联系方式报告。

报告中请包含受影响版本、可复现的最小步骤、影响范围和已脱敏的诊断摘要。不要附带真实 API Key、账户标识、配置文件、会话文件或原始网络内容。维护者确认并发布修复后，再协调公开披露。
