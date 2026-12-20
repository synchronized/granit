<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Granit contributors -->

# 开发指南

从[文档中心](../README.md)确认已有接口，再查[实施计划](../plans/implementation.md)
的任务与前置条件。设计目标在 [design](../design/README.md)，实测范围在
[验收记录](../records/acceptance.md)。

## 选择修改位置

- 公共接口放在 `include/granit/` 的对应组件，C++20 使用 `.h`。实现放在 `src/`，
  后端实现位于 `src/gpu/backends/`。新增公共头须进入安装文件集。
- 示例测试在 `examples/<示例>/tests/` 就地注册。SDK 调用方测试放在 `tests/packaging/`。
  复用现有设备、队列和 Caors 类型。后端依赖只进入私有目标。
- 源文件保留 SPDX 和版权标识，中文注释，LF 换行。按 `.clang-format` 使用两空格缩进、
  每行最多 100 个字符。公共接口说明所有权、借用、宿主线程、失败与退出行为。

## 提交前

先核对工作区和修改范围。公共能力从可编译的调用方开始，补齐失败路径和生命周期测试。
按[验证指南](ci.md)运行相关构建与测试。提交前执行 `git diff --check` 并检查暂存差异。
分支、提交、远端操作和发布授权遵守[仓库规范](../../AGENTS.md)。

## 维护 Agent 规范

根 [AGENTS.md](../../AGENTS.md) 和 `.agents/skills/` 由共享规范工具生成，请勿直接编辑。
项目架构约束维护在 `.agent-spec/project-profile.md`，工程流程维护在
`.agent-spec/project-workflow.md`。技能适配放在 `.agent-spec/adapters/`，并在
`.agent-spec/manifest.json` 声明。共享内容的 MIT 许可见 `.agent-spec/LICENSE`。

使用 [engineering-agent-spec](https://github.com/synchronized/engineering-agent-spec)
提供的 Python 工具。以下 PowerShell 示例从 Granit 根目录运行，假设两个仓库同级，
共享仓库的 `dist/` 已有锁定版本的发行包。

```powershell
$spec = "../engineering-agent-spec"
$cli = "$spec/tools/agent_spec.py"
$pin = (Get-Content -Raw .agent-spec/lock.json | ConvertFrom-Json).agent_spec
$bundle = "$spec/dist/engineering-agent-spec-v$($pin.release).zip"
$params = @("--project", ".", "--bundle", $bundle, "--sha256", $pin.bundle_sha256)
python $cli diff @params
```

核对预览并确认写入在授权范围内后，在同一会话执行以下命令。任一步失败均先排查原因。

```powershell
python $cli update @params --apply
python $cli check --project .
python $cli verify --project .
python $cli diff @params
```

最后一次预览应无变化。将项目输入、生成文件和锁文件一起提交。
升级共享版本时，预览前改用目标发行包及从可信来源核对过的 SHA-256。
