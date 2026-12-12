# 发布指南

当前发布目标为 **x64**。发布包中的 `TokenMonitor.dll` 只能由相同架构的 TrafficMonitor 加载。本流程描述如何准备发布；日常验证不得创建 tag、推送分支或发布 GitHub Release。

## 发布前检查

1. 确认工作树只包含计划发布的改动，没有 API Key、TokenMonitor 配置、Codex 会话、原始诊断输出、PDB 或本机路径。
2. 在正式发布任务中同步插件元数据版本、资源版本和 `CHANGELOG.md`；普通文档/CI 修改不要顺带改版本。
3. 运行完整基线：

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File .\scripts\verify.ps1
```

该命令依次完成版本校验测试、Debug x64 测试、诊断夹具、Release x64 构建和隔离 DLL 加载检查。

4. 运行脱敏 Codex 诊断，确认环境可用或记录明确的环境限制：

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File .\scripts\diagnose-codex.ps1 -Mode Local
```

5. 校验准备发布的版本与插件元数据完全一致。参数不包含标签前缀 `v`：

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File .\scripts\validate-release-version.ps1 -Version 1.3.0
```

## 生成发布包

不传 `Version` 时，脚本从当前插件元数据读取版本：

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File .\scripts\package.ps1 -Platform x64
```

显式传入的版本必须与插件元数据、资源和编译出的 DLL 一致，否则拒绝打包：

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File .\scripts\package.ps1 -Version 1.3.0 -Platform x64
```

输出：

```text
dist/TrafficMonitor-TokenMonitor-v<version>-x64.zip
dist/TrafficMonitor-TokenMonitor-v<version>-x64.zip.sha256
```

zip 根目录必须且只能包含：

```text
TokenMonitor.dll
README.md
LICENSE
CHANGELOG.md
```

检查命令：

```powershell
$zip = '.\dist\TrafficMonitor-TokenMonitor-v1.3.0-x64.zip'
Add-Type -AssemblyName System.IO.Compression.FileSystem
[IO.Compression.ZipFile]::OpenRead((Resolve-Path $zip)).Entries.FullName | Sort-Object
```

确认 SHA256 文件名与 zip 一致，并确认包内不含 PDB、LIB、EXP、OBJ、配置、日志、会话或子目录。

## 安装冒烟测试

1. 使用干净的 x64 TrafficMonitor 环境。
2. 将包内 `TokenMonitor.dll` 放入 `plugins` 目录并重启。
3. 确认插件名为 `TokenMonitor`，作者为 `lowvaluetarget`，插件链接为空，版本与计划发布版本一致。
4. 验证 DeepSeek 设置、余额和日消耗。
5. 验证 Codex Auto/Local/Off、动态窗口缺失、`--`、刷新失败缓存和 tooltip 脱敏。
6. 验证 OpenCode Go 的三个窗口、测试连接、立即刷新及设置切换。
7. 再次确认 DLL 与 TrafficMonitor 架构均为 x64。

## GitHub Actions

`.github/workflows/ci.yml` 在 pull request、`main` push 和手动触发时运行 Debug x64 测试与 Release x64 构建，并上传 `TokenMonitor.dll`。CI 使用只读仓库权限，不读取任何 Provider 凭据。

`.github/workflows/release.yml` 有两种运行方式：

- 手动触发：校验输入版本、运行完整验证、生成 ZIP/SHA256，并上传 Actions artifact；不会创建 GitHub Release。
- 推送标签：只有 `v<major>.<minor>.<patch>` 标签中的版本与插件版本一致时，才生成制品并创建正式 GitHub Release。

正式发布示例：

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File .\scripts\validate-release-version.ps1 -Version 1.3.0
git tag -a v1.3.0 -m "Release v1.3.0"
git push origin v1.3.0
```

创建和推送标签属于明确的发布操作。普通开发、PR 验证和手动打包不得创建 tag 或 GitHub Release。
