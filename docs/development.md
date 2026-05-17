# 开发流程

本文记录 `TrafficMonitor-TokenMonitor` 的日常开发约定。

## 分支

建议使用短生命周期分支：

```text
main
feature/<name>
fix/<name>
release/<version>
```

`main` 始终保持可构建状态。

## 本地验证

修改代码后运行：

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File .\scripts\verify.ps1
```

该脚本会执行：

- Debug x64 测试
- Release x64 插件构建

## 构建脚本

- `scripts/test.ps1`：构建并运行测试
- `scripts/build.ps1`：构建插件 DLL
- `scripts/verify.ps1`：组合执行测试和构建
- `scripts/package.ps1`：生成发布 zip 和 SHA256

## 配置与密钥

- API Key 只保存在 TrafficMonitor 提供的插件配置目录
- API Key 使用 Windows DPAPI 加密
- 不提交本机配置、日志、token 或包含完整密钥的截图

## Provider 开发

新增服务商时遵循三层结构：

- `TokenMonitor/`：TrafficMonitor 插件适配层
- `TokenMonitor/core/`：配置、provider 注册、轮询调度和金额快照计算
- `TokenMonitor/providers/<provider>/`：服务商协议实现

完整接入步骤见 [provider-integration.md](provider-integration.md)。

## 版本号

发布前同步更新：

- `TokenMonitor/TokenMonitor.cpp` 中的 `TMI_VERSION`
- `TokenMonitor/TokenMonitor.rc` 中的 `FILEVERSION` / `PRODUCTVERSION`
- 发布命令中的 `-Version`
- `CHANGELOG.md`

## 手工检查

发布前至少确认：

- 插件能在 TrafficMonitor 中加载
- 设置窗口可打开
- DeepSeek 余额和日消耗可显示
- Codex 三种读取模式符合预期
- tooltip 不显示 API Key 或 token
