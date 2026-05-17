# TrafficMonitor-TokenMonitor

`TrafficMonitor-TokenMonitor` 是一个适用于 [TrafficMonitor](https://github.com/zhongyang219/TrafficMonitor) 的任务栏插件。插件 DLL 名称为 `TokenMonitor.dll`，在 TrafficMonitor 中显示为 `TokenMonitor`。

当前版本用于显示 AI 服务账户信息，已经内置 DeepSeek 余额查询，并提供 Codex 额度显示。代码按 provider 结构组织，后续可以继续接入更多 AI 服务商。

## 功能

- 显示 AI 服务余额，例如 `DS余额:84.47`
- 显示当日消耗，例如 `DS日:0.12`
- 显示 Codex 5 小时额度，例如 `CX5:80%`
- 显示 Codex 周额度，例如 `CX周:27%`
- 支持在设置窗口中按服务商切换配置页
- API Key 使用 Windows DPAPI 加密后保存到本机配置文件
- 网络轮询在后台线程执行，不阻塞 TrafficMonitor UI

## 已支持的服务

| 服务 | 内容 | 说明 |
| --- | --- | --- |
| DeepSeek | 余额、当日消耗 | 调用 DeepSeek 余额接口，当日消耗按当天余额快照差值计算 |
| Codex | 5 小时额度、周额度 | 默认仅读取本地日志，可手动切换为官方接口优先 |

## 安装

1. 下载发布包 `TrafficMonitor-TokenMonitor-v1.0.0-x64.zip`。
2. 解压得到 `TokenMonitor.dll`。
3. 将 `TokenMonitor.dll` 放到 `TrafficMonitor.exe` 同级目录下的 `plugins` 文件夹。
4. 重启 TrafficMonitor。
5. 在 TrafficMonitor 的插件管理中确认 `TokenMonitor` 已加载。
6. 在插件设置中选择服务商并填写需要的配置。

发布说明、开发约定和接入新服务商的步骤见：

- [CONTRIBUTING.md](CONTRIBUTING.md)
- [docs/development.md](docs/development.md)
- [docs/provider-integration.md](docs/provider-integration.md)
- [docs/release.md](docs/release.md)
- [CHANGELOG.md](CHANGELOG.md)

## 设置说明

### DeepSeek

- `DeepSeek API Key`：DeepSeek API Key，仅加密保存在本机。
- `刷新间隔`：DeepSeek 余额刷新间隔，单位秒。
- `货币显示`：优先显示 `CNY` 或 `USD`。
- `启用 AI余额`：显示余额项。
- `启用 AI日`：显示当日消耗项。

### Codex

Codex 设置页提供三种读取模式：

- `仅本地日志（安全默认）`：只读取本机 Codex session/log，不请求官方接口。
- `官方接口优先（最准）`：读取本机 `~/.codex/auth.json` 中的登录令牌，请求 `https://chatgpt.com/backend-api/wham/usage`，失败后回退本地日志。
- `关闭`：完全停止 Codex 额度读取。

`官方接口间隔（秒）` 只影响 `官方接口优先` 模式，默认 `120` 秒，最小值为 `60` 秒。若希望进一步降低访问频率，可以设置为 `300` 秒或更长。

## 构建

环境要求：

- Windows 10 或更高版本
- Visual Studio 2022
- MSVC v143
- MFC/ATL 组件
- Windows 10/11 SDK

建议直接通过仓库根目录下的 `.vsconfig` 安装缺失组件。

运行测试：

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File .\scripts\test.ps1
```

构建 Release：

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File .\scripts\build.ps1 -Configuration Release -Platform x64
```

完整校验：

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File .\scripts\verify.ps1
```

生成发布包：

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File .\scripts\package.ps1 -Version 1.0.0 -Platform x64
```

输出文件：

- `dist/TrafficMonitor-TokenMonitor-v1.0.0-x64.zip`
- `dist/TrafficMonitor-TokenMonitor-v1.0.0-x64.zip.sha256`

## 项目结构

```text
TrafficMonitor-TokenMonitor/
├─ TokenMonitor/                 # 插件 DLL 工程
│  ├─ core/                      # 通用设置、provider 抽象、轮询服务
│  ├─ providers/                 # 服务商实现
│  └─ util/                      # HTTP、安全、字符串和时间工具
├─ TokenMonitorTests/            # 测试工程
├─ scripts/                      # 构建、测试、校验、打包脚本
├─ docs/                         # 开发和接入文档
└─ .github/                      # CI 和发布工作流
```

## Provider 接入接口

新增服务商时，核心入口是 `IProviderAdapter`：

```cpp
class IProviderAdapter : public IUsageSource
{
public:
    ~IProviderAdapter() override = default;
    virtual ProviderPollResult PollBalance() = 0;
};
```

余额结果统一返回：

```cpp
struct ProviderBalanceSnapshot
{
    std::wstring currency;
    double total_balance = 0.0;
    double granted_balance = 0.0;
    double topped_up_balance = 0.0;
    bool is_available = false;
    std::wstring fetched_at;
};
```

接入步骤：

1. 在 `TokenMonitor/providers/<provider>/` 下新增 provider 实现。
2. 实现 `IProviderAdapter::PollBalance()`。
3. 在 `TokenMonitor/core/ProviderCatalog.cpp` 注册 provider 元数据。
4. 在 `TokenMonitor/core/UsageMonitorService.cpp` 的 provider 工厂中创建实例。
5. 将新文件加入 `TokenMonitor.vcxproj` 和 `TokenMonitorTests.vcxproj`。
6. 在 `TokenMonitorTests/TokenMonitorTests.cpp` 增加解析和异常测试。

详细说明见 [docs/provider-integration.md](docs/provider-integration.md)。

## 安全约定

- 不提交 API Key、配置文件、日志快照或本机账户令牌。
- API Key 使用 Windows DPAPI 以当前用户上下文加密。
- Codex 官方接口模式为可选功能，默认不启用。
- 调试输出和截图需要先脱敏。

## 许可证

本项目当前未附带许可证文件。发布到公开仓库前，请根据自己的开源计划补充合适的 license。
