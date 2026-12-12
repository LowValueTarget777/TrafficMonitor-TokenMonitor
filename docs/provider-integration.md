# Provider 接入指南

TokenMonitor 通过统一 adapter 接入数据来源。当前仓库注册 DeepSeek、Codex 与 OpenCode Go；扩展时必须沿用本指南的 `IProviderAdapter::Poll()`、metadata、设置和工作线程路径，不要创建第二套调度或设置架构。

## 1. Adapter 接口

接口位于 `TokenMonitor/core/ProviderTypes.h`：

```cpp
class IProviderAdapter
{
public:
    virtual ~IProviderAdapter() = default;
    virtual ProviderPollResult Poll() = 0;
};
```

`Poll()` 一次完成当前 provider 的读取与解析，并返回统一结果。它不接触 UI 控件，不直接持久化设置，也不发布全局快照。

成功结果示例：

```cpp
ProviderPollResult result;
result.success = true;
result.source_name = L"api";
result.fetched_at_unix = fetched_at_unix;
result.balance = ProviderBalanceSnapshot{
    L"CNY", total_balance, granted_balance, topped_up_balance, true, fetched_at};
return result;
```

Codex 使用同一个结果类型，将实际存在的窗口标记为 `MetricAvailability::Available`。未返回的窗口保持 `MetricAvailability::NotProvided`；不要用 `0%` 代替缺失，也不要因为 5 小时窗口缺失而丢弃仍然有效的周窗口。

失败结果只设置安全摘要：

```cpp
ProviderPollResult result;
result.error_message = L"Provider response did not contain a recognized balance snapshot.";
return result;
```

失败时 `success` 保持 `false`，不得附带响应正文、授权信息、账户标识、原始会话行或完整子进程 stderr。

## 2. 注册 metadata

在 `TokenMonitor/core/ProviderCatalog.cpp` 构造 `ProviderDefinition`，明确以下字段：

| 字段 | 要求 |
| --- | --- |
| `id` | 小写、稳定、用于配置查找；发布后不得随显示名称变化 |
| `display_name` | 设置页名称 |
| `taskbar_prefix` | 通用任务栏文案前缀 |
| `api_key_label` | 仅需要 API Key 时填写 |
| `supports_remote_balance` | 是否返回余额快照 |
| `supports_daily_spend` | 是否使用余额差值计算日消耗 |
| `requires_api_key` | 是否需要 DPAPI 凭据字段 |
| `supports_currency_preference` | 是否支持 CNY/USD 选择 |
| `supports_refresh_interval` | 是否展示刷新字段 |
| `supports_codex_quotas` | 是否展示 Codex 窗口项目 |
| `layout` | 声明该页的连接控件与显示项，顺序即布局顺序 |
| `min_refresh_seconds`、`default_refresh_seconds` | 表单和配置加载的间隔下限与默认值 |
| `supported_item_ids` | 此 provider 可发布的稳定显示项 ID |
| `settings_fields` | 此 provider 合法的持久化字段名 |
| `factory` | `ProviderAdapterFactory`，从设置创建 adapter |
| `refresh_seconds_resolver` | 可选；对 provider 刷新范围做最终归一化 |

DeepSeek、Codex 和 OpenCode Go 的现有定义是唯一内置参考。不要仅修改下拉框；catalog 是调度、配置和 UI metadata 的共同事实来源。

## 3. 设置字段与稳定 ID

设置结构位于 `TokenMonitor/core/PluginSettings.h`。当前合法字段：

- DeepSeek：`api_key_encrypted`、`currency_preference`、`refresh_seconds`
- Codex：`source_mode`、`refresh_seconds`、`cli_path`
- OpenCode Go：`api_key_encrypted`、`refresh_seconds`

显示项使用稳定 ID：

```text
DeepSeekBalance
DeepSeekTodaySpend
CodexFiveHour
CodexWeekly
OpenCodeFiveHour
OpenCodeWeekly
OpenCodeMonthly
```

稳定 ID 用于 TrafficMonitor 项目标识、配置迁移和 enabled-item 查找。文案、排序或前缀变化不得修改 ID。新增 ID 时同步默认设置、配置读写/迁移、catalog、展示层和测试。

设置页在 `TokenMonitor/core/ProviderCatalog.cpp` 的 `definition.layout` 中声明，`ProviderDialogLayout.cpp` 负责排版：

- `connection_fields` 只列出真实支持的设置字段。
- `display_items` 只列出真实支持的显示项。
- `hint_text` 仅用于必要的 provider 专属说明。
- 新增字段类型时同步字段枚举、label、控件绑定、资源和布局测试。

## 4. Adapter 生命周期

1. `ProviderMonitorService` 读取 provider catalog 与当前设置。
2. 对启用且至少有一个显示项的 provider，调用 `factory(settings, error_message)` 创建 adapter。
3. 独立工作线程复用该 adapter，连接参数变化时重建。
4. 工作线程调用 `Poll()`；完成后服务验证 generation，再原子更新 runtime snapshot。
5. 配置变化会创建新 generation。旧任务返回时只有连接参数完全相同且仍启用才可发布。
6. 服务停止或 provider 被关闭时释放 adapter。测试连接使用独立临时实例，不能持久化草稿、改写日消耗或更新任务栏。

工厂只能从 `ProviderSettingsEntry` 提取构造所需值。构造失败应返回 `nullptr` 并设置脱敏 `error_message`，不得在工厂中启动长期 I/O。

## 5. 线程与 I/O

- 所有 HTTP、子进程、磁盘扫描和阻塞等待只能在 provider 工作线程执行。
- `DataRequired()`、设置窗口消息处理和展示函数只能读取内存状态或保存用户输入。
- `Poll()` 应有有限超时，并能在来源退出、格式错误或无数据时返回。
- 不同 provider 的阻塞不得互相抑制；DeepSeek 请求挂起时 Codex 仍应按自己的刷新间隔执行。
- 不要从 adapter 直接调用 TrafficMonitor UI，也不要从 UI 线程同步等待轮询完成。

## 6. DPAPI 与凭据

需要 API Key 的 provider 必须复用 `SecurityUtils`：

1. 设置窗口接收明文，只在保存边界调用 DPAPI 加密。
2. 配置文件只保存 `api_key_encrypted`。
3. adapter 工厂只把 DPAPI 密文交给 adapter，不在 UI 或工厂线程解密。
4. `Poll()` 在 provider 工作线程中临时解密，构造请求后立即清理明文与授权头。
5. 解密失败时保留原密文，避免用户仅打开设置窗口就破坏配置。
6. 明文不得进入日志、tooltip、异常文本、测试夹具或诊断输出。

Codex 不通过 TokenMonitor 保存登录凭据。Auto 使用本机官方 app-server，Local 读取已知会话目录；不得读取 `auth.json`、浏览器 Cookie或调用内部 ChatGPT 端点。

## 7. 快照与错误语义

- `success=true` 表示本次已取得可发布快照；`fetched_at_unix` 应代表来源时间，而不是无条件使用轮询完成时间。
- `balance` 仅在余额可用时设置；Codex 窗口分别表达可用性。
- `source_name` 使用短且不含用户数据的稳定标签，例如 `api`、`rpc`、`local-session`。
- 短期刷新失败可保留仍然新鲜的上次成功值，并标记“缓存（刷新失败）”。
- 超过过期阈值后必须清空展示值为 `--`；旧值不得无限保留。
- 新的部分成功快照必须清除本次未返回的旧窗口，防止展示过时额度。
- `error_message` 是面向 tooltip/诊断的摘要，必须单行、有限长度、可操作且已脱敏。

## 8. 工程文件

Visual Studio 不会自动发现新文件。新增 `.h`/`.cpp` 时同步更新：

- `TokenMonitor/TokenMonitor.vcxproj`
- `TokenMonitor/TokenMonitor.vcxproj.filters`
- `TokenMonitorTests/TokenMonitorTests.vcxproj`（测试直接编译或链接该实现时）

不使用预编译头的 provider `.cpp` 应显式设置：

```xml
<ClCompile Include="providers\example\ExampleProvider.cpp">
  <PrecompiledHeader>NotUsing</PrecompiledHeader>
</ClCompile>
```

## 9. 必需测试

每个新增或修改的 adapter 至少覆盖：

- 注册 metadata、合法设置字段与稳定显示项 ID
- 工厂成功、缺少/无法解密凭据及配置归一化
- 正常完整快照与来源时间
- 可选字段或单个额度窗口缺失的部分成功
- 非法 JSON、缺少关键字段、非法数字与未知币种
- HTTP、子进程、文件来源失败和超时的脱敏错误
- 刷新间隔、失败缓存、过期清空和配置 generation 隔离
- provider 独立工作线程，不因另一个 provider 阻塞而停轮询
- 设置布局 metadata、字段 label、显示项 label 与切页保留草稿
- DPAPI round-trip，以及解密失败时保留原密文
- 项目文件包含新增源文件

测试入口为 `TokenMonitorTests/TokenMonitorTests.cpp` 及同工程中的专项测试文件。提交前运行：

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File .\scripts\verify.ps1
```
