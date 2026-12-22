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

## Caors 基础设施

- Granit 拥有的动态数据默认选 `caors::vector`、`caors::string` 和相应关联容器，
  嵌套容器也遵守分配器约定。只借用时传 `std::span`、`std::string_view`，固定集合用
  `std::array`。二进制所有权按[消费边界](../design/caors-integration.md)处理。
  文件系统、标准异常、原生 API 与独立测试输入可保留所需类型，在边界显式转换。
- 默认使用共享 Runtime 的固定资源。传入 `caors::memory_resource` 时由调用方保证寿命。
  普通复制构造选择默认资源，赋值保留目标资源，交换前保证资源等价。
  对批量编辑先构造候选，再以无抛操作提交。不得假定跨资源移动赋值不会分配。
  自定义结构体的成员不会自动继承外层分配器。GPU 资源预算和安全退休仍由设备管理。
- CMake 使用 `caors_detect_platform` 区分 `SYSTEM`、`ARCH` 与 `HOST_SYSTEM`、`HOST_ARCH`。
  启用对应语言后调用 `caors_detect_compiler`，区分 `ID`、`FRONTEND_VARIANT` 和 `SIMULATE_ID`。
  目标分组用 `caors_set_target_folder`，分类测试用 `caors_configure_test` 并保留既有筛选标签。
  自举脚本和验证纯安装消费的工程可使用 CMake 原生判断，避免新增工具依赖。
- C++ 条件包含用 `<caors/platform/detection.h>` 的 `#if CAORS_PLATFORM_*`。
  编译期判断用 `<caors/platform/build_info.h>` 的 `target_os`、`target_arch`、
  `target_compiler`、`target_abi` 和 `target_stdlib`。Caors 能力参见
  `<caors/platform/config.h>`。单独检测 Vulkan 扩展、Emscripten pthread 等具体能力。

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
