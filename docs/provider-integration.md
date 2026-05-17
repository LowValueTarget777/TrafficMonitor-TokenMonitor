# Provider 接入指南

本文说明如何为 `TokenMonitor` 接入新的 AI 服务商。

## 设计约定

插件显示层不直接了解任何服务商 API。所有服务商都通过 `IProviderAdapter` 暴露统一能力：

- 查询账户余额
- 返回统一余额快照
- 把错误转换成可读信息

任务栏显示、tooltip、余额快照差值计算和配置保存都由通用层处理。

## 目录约定

新增服务商时，在 `TokenMonitor/providers/` 下创建独立目录：

```text
TokenMonitor/providers/example/
├─ ExampleProvider.h
└─ ExampleProvider.cpp
```

目录名建议使用小写 provider id，例如 `openai`、`anthropic`、`siliconflow`。

## 实现接口

接口定义位于 `TokenMonitor/core/ProviderTypes.h`。

```cpp
class IProviderAdapter : public IUsageSource
{
public:
    ~IProviderAdapter() override = default;
    virtual ProviderPollResult PollBalance() = 0;
};
```

最小实现示例：

```cpp
class ExampleProvider : public IProviderAdapter
{
public:
    ExampleProvider(std::wstring api_key, std::wstring currency_preference);

    bool SupportsExactUsage() const override { return false; }
    ProviderPollResult PollBalance() override;

private:
    std::wstring api_key_;
    std::wstring currency_preference_;
};
```

`PollBalance()` 成功时返回：

```cpp
ProviderPollResult result;
result.success = true;
result.snapshot.currency = L"CNY";
result.snapshot.total_balance = 100.0;
result.snapshot.granted_balance = 0.0;
result.snapshot.topped_up_balance = 100.0;
result.snapshot.is_available = true;
result.snapshot.fetched_at = L"2026-05-17 12:00:00";
return result;
```

失败时返回：

```cpp
ProviderPollResult result;
result.success = false;
result.error_message = L"Unable to parse provider balance response.";
return result;
```

## 注册元数据

在 `TokenMonitor/core/ProviderCatalog.cpp` 中追加一条定义：

```cpp
{L"example", L"Example", L"EX", L"Example API Key", true, true, true, true, true, false}
```

字段含义依次为：

- `id`：配置文件和工厂使用的稳定标识
- `display_name`：设置窗口显示名称
- `taskbar_prefix`：任务栏显示前缀
- `api_key_label`：API Key 输入框标签
- `supports_remote_balance`：是否支持余额查询
- `supports_daily_spend`：是否支持按余额快照计算日消耗
- `requires_api_key`：是否需要 API Key
- `supports_currency_preference`：是否显示货币偏好设置
- `supports_refresh_interval`：是否显示刷新间隔设置
- `supports_codex_quotas`：是否显示 Codex 专属设置

## 接入工厂

在 `TokenMonitor/core/UsageMonitorService.cpp` 中包含头文件：

```cpp
#include "../providers/example/ExampleProvider.h"
```

然后在 `CreateDefaultProvider()` 中添加分支：

```cpp
if (_wcsicmp(provider_definition->id.c_str(), L"example") == 0)
{
    return std::make_unique<ExampleProvider>(api_key_plaintext, settings.currency_preference);
}
```

## 加入工程文件

Visual Studio 工程不会自动发现新文件，需要手动加入：

- `TokenMonitor/TokenMonitor.vcxproj`
- `TokenMonitorTests/TokenMonitorTests.vcxproj`

provider 的 `.cpp` 文件如果不使用预编译头，需要加：

```xml
<ClCompile Include="providers\example\ExampleProvider.cpp">
  <PrecompiledHeader>NotUsing</PrecompiledHeader>
</ClCompile>
```

## 测试要求

至少补充以下测试：

- 正常响应解析
- 缺字段响应
- 非法数字或非法币种
- HTTP 失败时的错误信息
- 多币种余额选择逻辑

测试入口位于 `TokenMonitorTests/TokenMonitorTests.cpp`。

## 实现建议

- 不要在 `DataRequired()` 中执行网络请求
- 网络请求统一放在后台轮询线程中
- provider 内部只处理对应服务商的协议和 JSON
- UI 文案、显示项启用状态和 provider 下拉框由通用层处理
- 不要把 API Key 写入日志或错误信息
- 优先使用官方 API，不建议依赖网页抓取
