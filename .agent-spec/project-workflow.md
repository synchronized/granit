<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Granit contributors -->

## 工程入口

- 项目规范见 `docs/guides/development.md`，构建与平台说明见 `docs/guides/build.md`。
- 根 `AGENTS.md` 和 `.agents/skills/` 由工具生成。修改项目规则时编辑 `.agent-spec/` 中的
  输入并重新生成，维护步骤见 `docs/guides/development.md`。

## 代码规范

- 当前公共头使用 C++20，扩展名为 `.h`。可选 C 绑定须保持 C11 可表达性。
- 公共 API、文件名、函数和变量使用小写下划线命名。
- 排版遵循 `.clang-format`，每行最多 100 个字符，使用两个空格缩进。
- 仓库文本文件统一使用 LF (`\n`) 换行。
- 优先使用标准库和 RAII，避免不必要的裸 `new` / `delete`。
- 仅在单个 `.cpp` 内使用的自由函数、变量和辅助类型放入匿名 namespace。
- 公共接口应清晰表达所有权、生命周期、错误和线程安全约束。
- 新增复杂逻辑时补充简短中文注释，重点解释约束和原因，不重复代码本身。

## Caors 基础设施

- 按 `docs/guides/development.md` 的 Caors 约定选择容器与探测接口。拥有型动态容器和字符串
  优先使用 Caors，保留标准借用视图、固定数组和外部接口需要的类型。
- 自定义资源须活过存储。审查复制、移动赋值与交换的资源语义，提交前完成可能失败的分配。
- CMake 加载 CaorsBuild 后优先复用其平台、编译器、目标分组与测试接口。
  C++ 按实际用途选择 Caors 平台宏、编译信息或能力检测，不从编译器名称推断 ABI。

## 注释规范

- 源文件和头文件开头保留统一的 SPDX 许可证和版权声明。
- 不在文件头添加个人作者、创建日期或修改记录。
- 公共 API 使用简洁的中文 Doxygen 风格注释。
- 公共注释优先说明用途、参数、返回值、所有权、生命周期、线程安全、失败行为和限制。
- `.cpp` 不要求逐函数注释；跨平台差异、同步、资源状态、内存布局和复杂算法需要说明原因。

## 文档规范

- 修改文档前阅读并遵守根目录 `DOCUMENTATION_GUIDE.md`。
- README、Guide、Reference、Concept、Roadmap、Design、实施清单、ADR 和验收记录 保持职责分离。
- 同一事实只保留一个权威来源，其他文档使用简短摘要和相对链接。
- 当前行为、未来计划和历史记录不得混写；大段实现日志不得持续追加到计划正文。
- 新增领域设计进入 `docs/design/README.md`，其他新增文档进入 `docs/README.md` 的对应分类，不在根 README 堆叠完整文档清单。

## CMake 规范

- 使用现代 target-based CMake，不在全局范围滥用编译选项、宏和包含目录。
- 依赖和属性通过 `target_sources`、`target_include_directories`、`target_link_libraries` 和
  `target_compile_features` 等目标命令声明。
- 按层链接 `granit::gpu`、`granit::render_graph`、`granit::rendering`、`granit::standard`。
  GPU 层桌面默认共享，静态配置使用 `BUILD_SHARED_LIBS=OFF`。Web 使用静态库。
- GPU 公开符号使用 `GRANIT_GPU_API`，静态定义与安装导出由目标传播。
- 自有目标使用 `caors_target_warnings`，不得把警告选项传给第三方库或下游。
- 不随意删除或改名已有 preset；新增平台、编译器或链接模式时同步维护 configure、build 和 test preset。
- 新增公共头文件时同步加入安装 `FILE_SET`，并确认生成头与安装路径正确。
- 测试依赖不得进入 Granit 的安装导出或成为使用者的传递依赖。

## 第三方依赖

- 引入第三方依赖前说明用途、版本、许可证、替代方案和对构建及 ABI 的影响。
- 最外层配置 CaorsBuild 的缓存、离线策略和超时，统一锁定版本与摘要。子工程复用
  父工程工具和目标，用 DEFAULTS 提供独立默认值。宿主与插件共用一份 Caors 运行库。
- C++ 契约测试使用 Catch2 3。优先复用父目标或系统包，源码回退遵循仓库锁定清单。
- 不直接修改内置第三方源码；需要调整警告或编译选项时在 Granit 的 CMake 包装层处理。
- Vulkan SDK 只能是内部实现依赖，不得成为公共头文件依赖。
- Vulkan-Headers 与 Volk 必须锁定匹配版本并成对升级；不得移除编译期版本检查。

## 构建与测试

查看当前平台可用 preset：

```sh
cmake --list-presets
```

Windows Visual Studio 2022 动态库：

```powershell
cmake --preset windows-vs2022-debug
cmake --build --preset windows-vs2022-debug
ctest --preset windows-vs2022-debug
```

Windows Clang + Ninja 动态库：

```powershell
cmake --preset windows-clang-debug
cmake --build --preset windows-clang-debug
ctest --preset windows-clang-debug
```

Windows 静态库示例：

```powershell
cmake --preset windows-vs2022-static-debug
cmake --build --preset windows-vs2022-static-debug
ctest --preset windows-vs2022-static-debug
```

Linux 示例：

```sh
cmake --preset linux-clang-debug
cmake --build --preset linux-clang-debug
ctest --preset linux-clang-debug
```

仓库开发 preset 默认将警告视为错误。修改代码后应运行与改动相关的构建和测试；涉及 ABI、
公共头文件、导出宏或 CMake 安装时，应验证共享库、静态库和各实际提供语言的独立消费者。
若环境缺失导致无法验证，最终说明必须列出未验证项和原因。

## 测试要求

- 新增 API、修复缺陷或改变行为时，应补充对应测试。
- 发行线 C 接口和可选 C 绑定的公共入口必须保留由 C 编译器构建的测试，公开 C API 的行为测试使用 Unity。
- C++ 公共接口的行为测试使用 Catch2，并覆盖成功路径、失败路径和生命周期边界。
- 句柄测试至少覆盖无效值、类型错误、generation 失效、跨设备混用和重复销毁。
- 动态库测试必须保证运行时能够定位 Granit DLL/SO/dylib，不依赖开发机全局路径污染。
- 不通过关闭警告、跳过失败测试或降低检查等级来掩盖问题。

## 修改原则

- 保持改动聚焦，避免无关重构和大范围格式化。
- 不回退用户已有修改，除非用户明确要求。
- 文档必须反映仓库当前实际状态，不把路线图能力描述为已经实现。
- 修改公共 API 时同步更新实际提供的语言层、消费者、测试和文档。发行线继续维护 C API 与 C++ 包装。
- 当前 0.x 阶段默认直接使用最新版 API，删除已经取代的函数、字段和兼容转发；只有用户明确要求
  跨版本兼容时才保留历史入口。
- 优先扩展现有抽象，不创建含义重叠的第二套接口或状态系统。
- 高频渲染操作应考虑批量记录和提交，避免为每个细粒度动作增加一次动态库调用。

## 推荐工作流

1. 默认复用当前开发分支，按逻辑分别提交。切换任务主题无需另开分支或拆分 PR。
   在主线上首次修改前创建开发分支。并行开发、独立交付、超出在审 PR 范围或发布冻结时，
   从合适的基线另开分支，隔离未完成的工作。
2. 修改前阅读相关源码、测试、构建文件和文档，确认边界及验证方式，并检查工作区已有修改。
3. 实施最小必要改动，同步补充测试和文档；子阶段完成且验证通过后自动创建聚焦的本地提交，除非
   用户明确要求暂不提交或保留工作区改动。
4. 开发期间优先运行本地格式检查、相关构建和测试；高风险改动扩大本地验证矩阵。
5. 获得对应授权后，默认在任务可评审时统一推送并创建一个 Pull Request。PR 自动运行 Quick Check。
   合并前按改动范围和授权补足 Linux、Windows、Emscripten 或 Documentation 等手动检查。
6. 只有本地无法覆盖的平台差异、远端集成环境或 CI 配置问题，才在任务完成前推送到同一个特性
   分支进行阶段验证；修复失败时继续复用同一 Pull Request。
7. 合并前手动触发的 Actions 通过后再合并；Release、依赖和镜像工作流遵守各自触发策略。用户
   明确要求立即推送、拆分 Pull Request 或阶段性远端验证时，以用户要求为准。
8. 每次提交前运行 `git diff --check` 并检查提交范围；最终总结说明变更内容、验证结果、未验证项
   和剩余风险。
9. 完成用户已授权的修改后可以自动创建本地提交，不需要逐次确认。推送、创建或合并 Pull Request、
    创建标签和发布版本仍须获得用户明确授权；已有授权只在其明确覆盖的任务范围内生效。

### 版本发布收口

- 创建 tag 或 GitHub Release 前，必须在 release 分支完成版本页（含实施计划）、验收记录和
  CHANGELOG 的最终收口，并将该提交合入 main。
- 版本页不得仍为“规划中/实施中”，实施计划须标明已完成，验收记录必须包含“发布状态”章节，
  Changelog 对应版本章节不得为空。
- 新版发布入口必须执行 scripts/check_release_docs.cmake，门禁失败时不得手工创建
  tag 或 Release。
- 正式发布后只记录公开制品复核和外部链接；不得把版本状态修正作为常规的 post-release 收口步骤。
