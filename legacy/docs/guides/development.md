<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Granit contributors -->

# 开发工作流与仓库约定

本文只说明开发者日常构建、测试、目录定位和提交流程。公共接口、CMake、代码和文档的强制规范
分别以仓库根目录的 [AGENTS.md](../../../AGENTS.md) 与[项目文档规范](../../../DOCUMENTATION_GUIDE.md)
为准；完整文档入口见[文档中心](../README.md)。如果本文与上述文件冲突，以它们为准。

## 选择维护范围

维护已发布接口时沿用下文的目录、C ABI 和测试约定。重建任务先读
[目标设计](../../../docs/design/README.md)、[模块处置矩阵](../../../docs/design/reconstruction.md)
和[实施清单](../../../docs/plans/implementation.md)。核对版本基线、任务依赖、允许复用的独立操作以及验收条件。
新契约与现行实现有差距时分别记录，不能将目标接口当作已安装的 API。

每批在对应 PR 或版本验收页记录提交、差异、配置、命令、预期与实测、日志位置、
未验证项和下一项可执行工作。区分模拟、实际设备和浏览器。
跨仓库变更、旧代码删除和发布分别遵循仓库授权规则。

## 现行公共头文件布局

- `legacy/include/granit/core`：导出宏、结果码、基础类型和版本信息，不依赖 Renderer。
- `legacy/include/granit/renderer`：Renderer、资源、Pipeline、命令录制、Surface 和 Swapchain。
- `legacy/include/granit/granit.h` 与 `granit.hpp`：面向普通用户的聚合入口。
- Window、Asset、Scene 等高层模块只在实际实现时增加目录，底层模块不得反向依赖高层。

核心库统一通过 `granit::granit` 使用；Window、AssetTools 等独立组件使用各自的目标。输入事件与
状态属于 Window component，不存在独立 Input 目标。
核心源码目录分层不等同于拆分动态库。

## 开发阶段兼容策略

当前处于早期开发阶段，兼容范围以[版本与兼容策略](../reference/compatibility.md)为准。
为了修正抽象、所有权和生命周期设计，
0.x 可以进行有记录的破坏性修改，不需要增加旧接口转发、兼容宏或废弃过渡期，但必须同步说明
影响范围、迁移方式和版本变化。

修改后仍应同步更新 C API、C++ 包装、测试、示例和文档，避免仓库内部同时保留多套含义重叠的
接口。该策略只免除对旧版本的兼容义务，不降低定宽 ABI、Vulkan 隔离和接口质量要求。

## 语言与格式

- 公共 C API 使用 C11 可表达的类型；实现和 C++ 包装使用 C++20。
- 使用仓库根目录 `.clang-format`，每行最多 100 个字符，缩进为两个空格。
- 文件名、函数、变量和命名空间使用小写下划线命名。
- C API 使用 `granit_` 前缀；宏使用 `GRANIT_` 前缀。
- C++ API 位于 `granit` 命名空间。
- 代码注释和项目文档使用中文。
- 每个源文件保留 SPDX 许可证头。
- Granit 自有目标统一通过 `granit_target_compile_warnings` 配置警告，第三方目标不应用该函数。

## 公共头文件

- `.h` 文件是 C API，不得依赖 C++ 标准库或 Vulkan。
- `.hpp` 文件是 C++20 包装，可包含对应 `.h` 文件。
- 每个公共头文件必须能够独立包含。
- 公共符号使用 `GRANIT_API`，内部符号不导出。
- C ABI 中禁止使用 `bool`、裸 `long` 和大小随平台变化的类型，优先使用定宽整数。

## 目录约定

```text
cmake/       CMake package 和辅助模块
docs/        设计及使用文档
legacy/      现行 SDK 的 include、src、assets、examples、tests、tools 和 benchmarks
include/     重建公共头及宿主集成
src/gpu/     新设备域、Vulkan 和 WebGPU 实现
tests/       重建测试、独立消费者和仓库共用检查
```

两条线的 Vulkan 相关声明只能位于各自的 `src/` 内部目录，不能通过公共头文件间接泄漏。

Vulkan-Headers 与 Volk 必须锁定同一 registry 版本并成对升级，升级时同步更新
[新工程的源码清单](../../../cmake/dependencies/catalog.cmake)和编译期版本检查。
旧工程的内置版本单独记录在 [3rd/README.md](../../../3rd/README.md)。

## CMake 配置归属

- 根 `CMakeLists.txt` 调度 GPU、渲染和可选宿主工具，使用 CaorsBuild 进行平台探测和源码缓存。
- 现行 SDK 单独从 `legacy/CMakeLists.txt` 配置，专用模块与构建预设位于 `legacy/` 下。
- `legacy/src/CMakeLists.txt` 统一创建核心目标、版本头和公共头文件集合；后端目录只追加源码和私有配置。
- 版本查询、结果码、Render Graph 和安装导出跨平台共用；只有尚无浏览器实现的原生组件保持
  平台条件，不用 `EMSCRIPTEN` 代替具体功能的可用性判断。
- Window、AssetTools、SDL3 与 ImGui 集成的目标和安装规则位于各自源码目录的 `CMakeLists.txt`。
- 浏览器目标使用 `cmake/granit_web.cmake` 复用 Port、页面和输出配置；Fetch、Asyncify 与预加载
  资产由实际需要它们的运行层或可执行目标声明。
- 新增跨目录配置时明确变量作用域和目标依赖；保留既有目标名、preset 和安装接口。

## 提交前检查

```sh
cmake --build --preset <preset>
ctest --preset <preset>
```

修改公共 API 时，同时检查 C 和 C++ 独立使用场景，并评估 ABI、所有权、线程安全和句柄失效语义。

公开 C API 的行为测试使用 Unity，并由 C 编译器构建，确保 `.h` 公共入口没有意外引入
C++ 语法。C++20 包装层和内部实现测试使用 Catch2 3。两套测试统一由 CTest 执行。

新增公共 `.h` 或 `.hpp` 时，应在 `legacy/tests/contracts/headers/` 增加单独的编译单元，不能只通过
总入口头文件间接验证。测试的目录归属和 CTest 命名规则见
[`legacy/tests/README.md`](../../tests/README.md)。

## 分支、提交与 Actions

一个完整路线图任务或可独立评审的功能使用一个特性分支，例如
`feat/f10-frame-context`。设计、C ABI、C++ 包装、示例迁移和文档等子阶段应在同一分支连续完成，
不为每个子步骤创建单独 Pull Request。

子阶段完成后可以创建聚焦的本地提交，并运行与改动相关的本地构建和测试。默认等完整任务达到
可评审状态后再统一推送并创建一个 Pull Request。Linux、Windows 和 Documentation 不因 Pull
Request 更新或合并到 `main` 自动运行；合并前在 Actions 页面手动触发需要的工作流，避免重复
运行矩阵。

以下情况允许提前推送到同一特性分支进行阶段验证：

- 本地无法覆盖 Linux、Windows 或特定编译器差异；
- 需要容器、安装 Consumer、图形会话或其他远端集成环境；
- 正在修改 Actions、发布、缓存或镜像配置；
- 用户明确要求立即推送或检查远端结果。

CI 修复继续复用同一 Pull Request，不创建重复 PR。合并前手动运行的 Actions 全部通过后再合并。
推送前应整理提交范围并运行 `git diff --check`；不要通过空提交或无实质变化的反复推送观察 CI。

纯 `docs/**`、README、CHANGELOG 或文档规范修改在合并前只需手动运行轻量 Documentation；涉及
源码、CMake、测试或工作流配置时手动运行 Windows/Linux，必要时同时运行 Documentation。

## 维护 Agent 规范

根 [AGENTS.md](../../../AGENTS.md) 和 `.agents/skills/` 由共享规范工具生成，请勿直接编辑。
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
