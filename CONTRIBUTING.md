# 贡献指南

感谢关注 `TrafficMonitor-TokenMonitor`。

本文档面向两类场景：

- 你自己继续维护这个仓库
- 其他开发者为插件修复问题或接入新的 AI 服务商

## 开发环境

- Windows 10 或更高版本
- Visual Studio 2022
- Desktop development with C++
- MFC/ATL 组件
- Windows 10/11 SDK

仓库根目录附带了 `.vsconfig`，建议直接在 Visual Studio Installer 中导入。

## 本地开发流程

1. 从 `main` 拉出短生命周期分支，例如 `feature/<name>` 或 `fix/<name>`。
2. 修改代码前先确认影响范围，避免把本机配置或日志带入提交。
3. 完成修改后运行：

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File .\scripts\verify.ps1
```

4. 需要打包时运行：

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File .\scripts\package.ps1 -Version 1.0.0 -Platform x64
```

## 提交要求

- 提交前必须保证 `scripts/verify.ps1` 通过
- 不提交 API Key、配置快照、日志数据库或账号令牌
- 不在 UI 线程中加入阻塞式网络请求
- 新增 provider 时必须补充对应测试和文档

## 目录说明

- `TokenMonitor/`：TrafficMonitor 插件工程
- `TokenMonitor/core/`：通用配置、provider 抽象、轮询服务
- `TokenMonitor/providers/`：各服务商实现
- `TokenMonitor/util/`：HTTP、安全、字符串和时间工具
- `TokenMonitorTests/`：测试工程
- `scripts/`：构建、测试、校验和打包脚本
- `docs/`：开发与发布文档

## 新增服务商

新增服务商前，先阅读：

- [docs/provider-integration.md](docs/provider-integration.md)
- [docs/development.md](docs/development.md)

最小接入步骤如下：

1. 在 `TokenMonitor/providers/<provider>/` 下新增 provider 实现
2. 实现 `IProviderAdapter::PollBalance()`
3. 在 `TokenMonitor/core/ProviderCatalog.cpp` 注册 provider 元数据
4. 在 `TokenMonitor/core/UsageMonitorService.cpp` 中创建 provider 实例
5. 将新文件加入 Visual Studio 工程
6. 在 `TokenMonitorTests/TokenMonitorTests.cpp` 中补充测试

## Pull Request 建议

- 每个 PR 只解决一个明确问题
- 标题简洁，正文说明变更原因和验证方法
- 如涉及 UI、tooltip 或任务栏文本，附上截图
- 如涉及接入新的服务商，附上接口说明和失败场景处理方式
