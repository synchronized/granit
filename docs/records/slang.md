<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Granit contributors -->

# Slang 与渲染接口联调

[阶段索引](acceptance.md) · 以下为各次验证当时的环境和结果。当前操作见[验证指南](../guides/ci.md)。

## 阶段 2 纹理采样探针

2026-12-22，Windows 使用本仓库锁定工具包和 `host_contract` 的 `compile_slang` 路径。
在构建目录复制测试输入，将副本的 `sample.slang` 换为
[混合片元入口](../design/gpu/texture-sampling.md#slang-与双目标核对)，输出原生 SPIR-V 和 WGSL。
用 Tint 的 `-f spirv` 回译 WGSL，两份二进制均通过 `spirv-val --target-env vulkan1.1`。
用 `spirv-dis` 对照结果如下。

| 输入 | 原生 SPIR-V | WGSL | Tint 回译 |
|---|---|---|---|
| 数组、Cube | 2D 且 Arrayed=1、Cube | texture_2d_array、texture_cube | 维度与数组标记保留 |
| 深度纹理 | OpTypeImage 的 Depth=1 | texture_depth_2d | 同一字段变为 0 |
| 比较采样器 | 与普通采样器共用 OpTypeSampler | sampler_comparison | 与普通采样器共用 OpTypeSampler |
| 比较采样 | OpImageSampleDrefExplicitLod | textureSampleCompareLevel | OpImageSampleDrefExplicitLod |

把深度声明改为 `Texture2D<float>` 时，Slang 在 WGSL 比较采样路径报 E41400，
要求显式深度类型。使用 `DepthTexture2D` 后通过。当前
[反射实现](../../src/shader_tools/reflection.cpp)仍拒绝数组、Cube 和明确的深度图。
本探针只验证源码到目标代码和校验器，未证明混合入口可打包或运行。

## Slang 专题 v0.59 范围索引

对照[专题契约](../design/rendering/shader.md#slang-专题-v059)和联合设计 v0.280，
Granit 范围已完成[本地验收](slang.md#slang-专题本地收口)。
下表只核对专题增量，不改变各任务整体状态。

| GRANIT | 使用路径 | 验收证据 |
|---|---|---|
| 086–089 | Slang 源码分析、入口配对、构建计划与依赖变更 | [联合编译](shader-tools.md#shader-tools-联合编译)、[缓存](shader-tools.md#program-编译缓存)、[入口泛型](slang.md#宿主入口泛型特化) |
| 086、090、094 | 阶段制品交接、设备隔离与绘制 | [制品解码](shader-tools.md#阶段制品交接)、[标准着色器双端回读](shader-tools.md#标准-program-双端像素验收)、[四组分批](material.md#四组材质与实例分批) |
| 123–126、130 | 材质参数映射、绑定预检与管线解析 | [资源预算](shader-tools.md#shader-资源预算)、[管线复用](shader-tools.md#跨-program-材质映射与管线复用)、[整数特化](slang.md#图形管线整数特化) |
| 127–130、162 | 候选失败保留旧快照、成功后整体替换 | [场景重载和设备重建](slang.md#着色器更新和设备重建)、[透明模式切换](slang.md#标准场景透明模式切换) |

自定义注解和链接常量待有具体调用需求时单列。业务允许值、编辑器资产关联、
Cooker 交付闭包、脚本代理和私有实例策略由上层负责，不计入 Granit 验收。

## Slang 专题本地收口

[核对范围](#slang-专题-v059-范围索引) · [调用示例](../design/rendering/shader-tools-api.md#两条使用路径)

以 `46a77e7e` 的源码为准。MSVC 严格警告暴露了阴影层向量下标的隐式收窄和
Vulkan 测试中 `VkBool32` 与 `bool` 的混用。阴影计划最多四层，按整数分量写入。
测试按 `VK_TRUE` 和 `VK_FALSE` 校验设备特性，保留警告即错误。

| 本地配置 | 验证结果 |
|---|---|
| Windows MSVC Release | 10/10，未开启真实设备测试 |
| Windows Clang 共享 Release | 10/10，其中 Vulkan 退休测试在修正比较后另行复跑通过 |
| Windows Clang 静态 Debug | 11/11 |
| Windows Clang Debug 查看器 | 模型和相机 2/2，测试程序 `--check` 和 `--smoke` 通过 |
| Emscripten Release | 9/9，浏览器单独验证 |
| Windows Clang Release 宿主工具 | Caors 共享和静态配置下，工具与安装消费者各 4/4 |

使用带宿主生成制品的独立安装消费者，在 Windows Vulkan 共享 Release、静态 Debug 和
Chrome WebGPU 上分别核对 `material-mask-ok`、`pipeline-specialization-ok`、
`alpha-transition-ok`、`image-regression-ok`、`scene-reload-ok`、`shader-update-ok`、
`device-rebuild-ok` 与 `gpu-live-ok`。双端回归由测试程序承担，示例只演示公开接口。

本机未启用 WSL，未验证 Linux。以上仅覆盖本专题的本地构建与运行，未执行远端合并或发布验收。

## 标准场景透明模式切换

[安装消费者](../../tests/regression/rendering/unlit_case.h)在同一个材质实例上改变透明模式和
自发光颜色。它同时用于左侧近层和右侧遮挡物之后的物体。按[整图规则](../guides/ci.md#整幅图像回归)
核对五帧 32×16 RGBA8，右侧始终为 (0, 0, 64, 255)，背景保持全透明。

| 帧 | 左侧预期 |
|---|---|
| 初始混合 | 近红远绿，(128, 64, 0, 191 或 192) |
| 已发布蓝色不透明材质，新场景仍在准备 | 继续显示近红远绿 |
| 不透明场景就绪 | 近层遮住绿色，(0, 0, 255, 255) |
| 恢复红色混合材质，缺少混合入口而被拒绝，补齐后等待新场景 | 继续显示不透明蓝色 |
| 混合场景就绪 | 恢复近红远绿 |

Windows Vulkan 共享、静态和 Chrome WebGPU 均输出 `alpha-transition-ok`、
`image-regression-ok` 与 `gpu-live-ok`。两次切换都观察到 `opaque_request::try_take`
未就绪。由测试调用方保留上一版完整通道，未单独注入驱动管线编译延迟。

## 宿主入口泛型特化

[宿主契约](../../tests/shader_tools/host.cpp)按 `int`、受 `IFloat` 约束的类型、`bool`、
`uint` 混排传参。修改调用方数组后，原计划仍生成旧代码。整数从 0 改成 1，
逻辑键相同，计划指纹、SPIR-V 和 WGSL 片元代码均不同。缺参、错位、类型约束不满足、
重复阶段、无关阶段和非法类型均拒绝。把整数 0 换成 `false` 不能复用有效缓存。
Windows 共享与静态配置的源码、安装消费者各通过 4 项测试。下述更新回读也使用
宿主特化的片元入口，启用时使用材质颜色，关闭时固定输出绿色。本次只绘制启用分支。

## 着色器更新和设备重建

[宿主测试](../../tests/shader_tools/host.cpp)修改 include 的颜色通道顺序。移除 Tint
路径使候选校验失败，旧制品仍可命中。恢复工具后重编译，离线编码两个版本。
[安装消费者](../../tests/backends/common/lifecycle.cpp)用两个材质族和两个对象建立场景，
每个视图只看到一个对象。按对象身份检查绘制包，按包内绑定和顶点数绘制。
Windows Vulkan 共享、静态和 Chrome WebGPU 各完成以下 8 次 4×4 RGBA 全像素回读。

| 提交顺序 | 左视图 | 右视图 |
|---|---|---|
| 拒绝缺少入口的管线请求后 | 红 | 黄 |
| 两个材质迁移，左侧保留覆盖，右侧重新赋值，按原对象身份更新场景 | 蓝 | 品红 |
| 提交新版后，从仍持有旧快照的视图重新收集并用旧管线绘制 | 红 | 黄 |
| 排空旧设备，以同一组 CPU 资产和实例重建场景与设备资源 | 蓝 | 品红 |

旧视图释放前后存活快照数从 2 降至 1。提交后立即释放旧视图和旧管线，再核对读回。
三种配置均输出 `scene-reload-ok`、`shader-update-ok`、`device-rebuild-ok` 和 `gpu-live-ok`。
本例使用顶点编号生成三角形，未模拟驱动创建失败、设备意外丢失或运行时文件监听。

## 图形管线整数特化

[宿主样例](../../tests/shader_tools/host.cpp)增加顶点专用 `vertex_shift` 后，
核对原始 SPIR-V、WGSL 和 v2 制品。顶点常量编号 0，默认值 −1。片元 `sample_count`
从编号 0 移到 1，默认值 4。两者均为 32 位有符号整数。安装消费者按名称赋值，
片元入口查询顶点专用名称失败。本例两端编号恰好相同，未人为改写目标代码。
[反射契约测试](../../tests/unit/gpu/core/shader_codec_test.cpp)另验跨阶段同名不同编号、
输入名称深复制和重复项拒绝。独立 v2 样本重算摘要后，旧版本、未知类型和越界编号均被拒绝。
Windows 共享和静态 SDK、Emscripten 的资源测试均通过。

[安装消费者](../../tests/backends/common/lifecycle.cpp)使用同一组顶点与片元制品、
同一布局和两份材质，发出请求后复用栈上输入。Windows Vulkan 共享、静态与 Chrome
WebGPU 均输出 `pipeline-specialization-ok` 并正常排空。每种配置分别核对下列结果。

| 片元输入 | 左视图 | 右视图 |
|---|---|---|
| 省略 | 红 | 黄 |
| `sample_count` 取 4 | 红 | 黄 |
| `sample_count` 取 8 | 青 | 青 |
| 片元未声明的 ID 0 | 请求失败 | 不提交绘制 |

[模拟设备](../../tests/unit/gpu/mock/lifecycle_test.cpp)核对编号乱序合并在途请求、
更换阶段或值独立创建、重复和越界编号拒绝、恢复旧输入复用。
未覆盖计算管线、非整数类型或取值会改变资源接口的情况。

## 管线特化产物探测

Windows Slang 2026.24.1 独立命令行实验。为片元入口声明
`[SpecializationConstant] const int shadow_sample_count = 4;`，红色通道输出
`float(shadow_sample_count) / 8.0`。SPIR-V 1.3 含 `SpecId 0` 和 `OpSpecConstant`，
原始 WGSL 含 `@id(0) override` 和默认值 4。按[宿主校验路径](../../src/shader_tools/artifact.cpp)
用工具包 v20260720.160313 的 Tint 回译后只剩常量 0.5，特化标识丢失。
两份 SPIR-V 均通过 `spirv-val --target-env vulkan1.1`。此结果只证明该样例的代码生成
和校验行为，未验证管线传参或设备输出。

## Slang 源码泛型特化

Windows 共享与静态 Shader Tools 的源码和安装消费者均通过
[granit.shader.program](../../tests/shader_tools/host.cpp)。
片元入口显式调用类型、整数、布尔形参混排的泛型函数。以 `float4, 0, false` 为基线，
分别将整数改为 1 和布尔值改为 `true`。两次修改均使 SPIR-V 与 WGSL 片元代码变化，
保持本例无资源绑定的接口。此处仅验证源码特化和联合编译，不覆盖宿主直接传递泛型
实参、缺参诊断或新入口的像素回读。

## 材质数值批量编辑

[使用方式](../design/rendering/material.md#123126-从参数到-uniform) ·
[数值测试](../../tests/unit/rendering/material_test.cpp) · [安装消费者](../../tests/regression/rendering/material_case.h)

- Windows Clang Debug 根工程 12 项通过，生命周期组 87 个用例通过。
  空列表、重复覆盖、首次显式默认值、同批设置和清除、重复 ID、未知 ID、
  非有限值和类型错误均检查修订和覆盖。模拟设备检查混合编辑捕获失败后候选仍可轮询。
- 重建 Windows Vulkan 共享 Release、静态 Debug 及 Chrome WebGPU 静态 Release 安装消费者。
  在迁移并开始准备后用无设备重载重复写入颜色，修订保持不变，原候选成功发布，
  主入口及附加入口回读一致，三端均通过 `material-publication-ok` 与 `gpu-live-ok`。
  以下较早的 P2 走读记录保留调整前的对照行为。

## 通用渲染到跨模块消费

[使用侧评审 P2–P7](../plans/archive/public-api-review.md)基于 `cd0d16ed` 至 `c90ab7a6` 的文档变更，
运行时代码和公共头与 `b6873157` 一致。以下为本轮实际复核。

- P2 使用 Windows Clang Release 安装包的临时独立消费者，无设备构造材质实例。
  首次写入相同默认值建立显式覆盖，第二次写入相同覆盖仍增加修订。随后用错误类型
  修改另一项失败，先前写入保留。场景快照容量设为 1，持有旧快照时应用下一批成功，
  发布返回 `capacity`，重复应用返回 `invalid_sequence`。释放旧快照后只重试发布成功。
- P2–P6 Windows Clang Debug 根工程 12 项通过。模拟设备覆盖管线实例准备、历史发布、
  设备丢失、关闭与诊断失败。安装消费者检查可选项跳过、必需输入缺失、几何保活、
  跨设备拒绝、实例分批、材质发布及图像回读。Windows Vulkan 共享 Release 沿用
  [本轮渲染图复验](#渲染图使用侧评审)的完整运行，另跑静态 Debug 和 Chrome WebGPU
  静态 Release。三者均输出 `geometry-retained-ok`、`material-pipeline-reuse-ok`、
  `forward-pixels-ok` 和 `gpu-live-ok`。
- P6 现有 Debug 目录残留的 ImGui 程序启动失败，该预设本次没有生成对应目标。
  使用当前 Windows 共享 Release SDK 单独配置 [ImGui 消费者](../../tests/packaging/imgui/CMakeLists.txt)，
  `imgui.contract`、`imgui.live` 和 `imgui.live.surfaces` 均通过。
- P7 Windows 共享和静态 Shader Tools 测试各 4 项通过。运行库消费者使用此前生成的
  双目标制品。查看器 Debug 隐藏窗口像素检查通过，双窗口结果见渲染图复验。
  未在本轮手工拖动窗口调整尺寸，未覆盖 Linux。材质批量编辑候选接口尚未实现，不计入测试。

## 渲染图使用侧评审

在[模块盘点](#公共头与命名基线)所用的 Windows Clang Release 安装环境中，将
[图示例](../design/rendering/render-graph.md)的 `start_copy` 与 `step_copy` 放入同一个
临时 C++ 消费者，只链接 `granit::render_graph`。Vulkan 上故意不初始化源缓冲区，
观察到 `rejected_reusable` 和 `uninitialized_read`。同队列补交 256 字节上传，
重试原执行对象后，完成与回读成功，逐字节匹配 0–255，关闭排空。

另行重跑现有 Windows Vulkan 安装消费者和 Debug 查看器，得到 `graph-decisions-ok`、
`graph-execution-ok`、`gpu-live-ok` 和 `viewer-dual-present-ok`。
核对[窗口调用](../../examples/model_viewer/viewer.h)与[提交实现](../../src/render_graph/execution.cpp)
的图像重试边界。没有在本轮重跑浏览器或 Linux。

## 公共头与命名基线

[使用侧清单](../plans/archive/public-api-review.md) · [公共命名](../design/architecture.md#公共命名与身份)

以 `b6873157` 的公共头为准，逐份比对本地 Windows 共享安装包与源码内容。
用 Clang 23.1.7、Ninja、Release 和 C++20 为每个头单独编译一个只包含该头的翻译单元。

- `GranitGPU` 的 24 个头通过。按组件使用导出目标，两个适配器额外提供宿主 SDL3
  或 ImGui 头。计数不含生成的 `export.h`、`options.h` 和标准 Slang 源码。
- `GranitShaderTools` 的 8 个头通过。首次配置缺少 Slang 包路径，
  指向本地 Slang 2026.24.1 SDK 的 CMake 配置后通过。
- v0.280 共享命名表与仓库 B01-D05 表的 Granit 项集合一致。三个命名空间下
  31 个类型均通过全限定名 `sizeof` 编译检查。只核对可见性和完整类型，
  未据此判断链接、运行结果或跨平台兼容性。
