# 发布流程

## 本地发布

1. 更新版本号和 `CHANGELOG.md`
2. 运行完整校验：

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File .\scripts\verify.ps1
```

3. 生成发布包：

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File .\scripts\package.ps1 -Version 1.0.0 -Platform x64
```

4. 检查输出：

```text
dist/TrafficMonitor-TokenMonitor-v1.0.0-x64.zip
dist/TrafficMonitor-TokenMonitor-v1.0.0-x64.zip.sha256
```

5. 解压 zip，确认其中包含：

```text
TokenMonitor.dll
README.md
```

## GitHub Release

推送 tag 后会触发 `.github/workflows/release.yml`：

```powershell
git tag v1.0.0
git push origin v1.0.0
```

也可以在 GitHub Actions 页面手动运行 `release` workflow，并填写版本号。

## 发布前检查

- `scripts/verify.ps1` 通过
- DLL 文件版本与发布版本一致
- README 中安装说明和包名正确
- 发布包不包含 PDB、obj、lib、exp、配置文件或本地日志
- 未提交任何 API Key、token、配置快照或账号信息

## 安装验证

1. 将 `TokenMonitor.dll` 放入 TrafficMonitor 的 `plugins` 目录
2. 重启 TrafficMonitor
3. 插件管理中显示 `TokenMonitor`，状态为加载成功
4. 设置 DeepSeek API Key 后可显示余额
5. Codex 默认模式为 `仅本地日志（安全默认）`
