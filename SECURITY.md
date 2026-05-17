# Security Policy

## Supported Versions

当前维护版本为 `main` 分支上的最新代码和最新发布版本。

## Secret Handling

- 不要提交 API Key、配置文件快照、日志数据库或本机账户令牌
- 项目使用 Windows `DPAPI` 对本地保存的 API Key 进行加密
- 调试网络请求时，请先对日志和截图做脱敏处理
- 开启 Codex 官方接口模式前，请确认你了解本机登录态和访问频率设置

## Vulnerability Reporting

如果发现安全问题，请不要直接公开披露细节。

建议按以下顺序处理：

1. 通过 GitHub 的私密漏洞报告功能提交
2. 如果仓库尚未启用该功能，先联系仓库维护者
3. 在修复发布后，再公开讨论技术细节
