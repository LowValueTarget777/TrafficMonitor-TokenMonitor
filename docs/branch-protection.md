# main 分支保护建议

建议把 `main` 设置为受保护分支，规则如下。

## 必开项

- Require a pull request before merging
- Require approvals
  建议至少 `1`
- Dismiss stale pull request approvals when new commits are pushed
- Require status checks to pass before merging
- Require branches to be up to date before merging
- Block force pushes
- Block branch deletion

## 推荐状态检查

如果启用了当前仓库里的 GitHub Actions，建议至少要求以下检查通过：

- `build-and-test`

## 个人项目建议

如果当前主要是你自己开发，可以用这套折中配置：

- 允许自己合并 PR
- 审核数保留为 `1`
- 日常开发都从 `feature/*` 或 `hotfix/*` 分支发起 PR 到 `main`

这样不至于把流程搞得太重，也能保持 `main` 的稳定性。

## 建议的日常分支模型

- `main`
  只保留稳定版本
- `feature/*`
  普通功能开发
- `hotfix/*`
  紧急修复

## 在 GitHub 页面中的设置位置

1. 打开仓库 `Settings`
2. 进入 `Branches`
3. 点击 `Add branch protection rule`
4. Branch name pattern 填 `main`
5. 按上面的建议勾选规则
