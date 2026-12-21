<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Granit contributors -->

# 分阶段验收记录

[实施计划](../plans/implementation.md) · [交付缺口](../plans/implementation.md#gneiss-交付缺口核对)

## 公共 API 版本内验证

[开发顺序](../plans/public_api_implementation.md#单版本开发顺序) ·
[使用示例](../../examples/headless/README.md) · [接口](../reference/modules.md#材质与前向渲染)

- 01、04、05a 保留现有上传、几何、场景和图入口。独立桌面示例使用单次上传回读、
  两个自定义通道及无外部模型的标准三角形。Windows Clang 共享 Release 和静态
  Debug 安装包各自编译运行三个程序，分别读回 4、4 和 65536 字节。
- 02 对比默认 Program 与完整路径的编码结果、空目标和失败阶段。03a 已迁移
  模板创建调用，覆盖数值与资源按名查询、大小写不同及缺失名称。
- 06a、06b 共用一个配置启动两个状态，拒绝重复开始，丢弃其一，移动另一个，
  销毁原协调器和输入后仍可取出一次 recipe。追加回读通道，在同一后端逐字节比较
  32×16 场景与手工组合的全部像素。Windows Vulkan 共享 Release、静态 Debug 和
  Chrome WebGPU 均观察到 `forward-view-state-ok` 和 `gpu-live-ok`。
- 原查看器逐帧收集绘制列表、准备阴影、天空和场景再组合，现改为 begin 和
  try_take。保留图提交、ImGui 与窗口控制。Windows Clang Debug 两项查看器测试、
  隐藏窗口回读、取消和双窗口呈现通过。未据此推断性能收益。

本地构建使用本分支源码，覆盖 `01226ec6`、`f703d6f6` 和 `917016bd` 的实现。
静态和共享按对应的 Caors 链接模式验证宿主工具，宿主工具本身是静态库。

| 复验配置 | 结果 |
|---|---|
| Windows Clang 共享 Release、静态 Debug | 完整 CTest 分别 10/10、11/11 |
| Windows MSVC Release | 完整 CTest 10/10，未开启实机测试 |
| Emscripten Release | 完整 CTest 9/9，浏览器另验 |
| Windows Clang 宿主工具及安装消费 | 两种配置的四组测试各 4/4，独立示例各输出两个目标、四份阶段制品 |
| 交付脚本 | 10/10，CI 范围策略检查通过 |

Web 消费者首次在 Standard 链接完成前安装，混用旧静态库导致未定义符号。
完整构建后重新安装并链接，Chrome 通过整图对照。
本轮未执行 Linux、七组候选 SDK、发布下载复核或真实 Gneiss 接入。
03b、05b 和异步适配仍按需求评估。发布验收以[固定候选](../guides/release.md)为准。

### 通用视图迁移复验

在 `ce7a795c` 之后的本地实现上，Windows Clang 共享 Debug 的 CTest 通过 12/12。
覆盖同一快照的独立剔除和 LOD、正交与透视移轴、非法更新保留旧结果、移动及尺寸不匹配。
另运行前向示例、查看器像素回读、取消和双窗口呈现。共享 Release 安装包通过 Slang
绘制消费者和场景基准的运行检查，未据此比较性能。

Windows Vulkan 共享 Release、静态 Debug 和 Chrome WebGPU 分别通过
[安装消费者](../../tests/regression/rendering/unlit_case.h)的原有固定图像基线与新增的
32×16 移轴正交对照。主视锥排除遮挡物，阴影仍使用完整快照。启动后更新输入视图，
取回结果与同后端独立构造非对称投影的手工路径逐字节相同。此次未复验 Linux、MSVC
或任意子矩形视口。

### 材质发布与异步推进复验

在 `fbfde68d` 之后的本地实现上，[无窗口前向示例](../../examples/headless/forward_rendering.cpp)
与查看器采用 `prepare` 和 `try_publish`。Windows Clang 共享 Debug 的 CTest 通过 12/12，
前向回读 65536 字节，查看器离屏、双窗口和取消检查通过。补充附加 Program 在途和过期
断言后单独复跑生命周期测试，90 个用例通过。覆盖等待、错实例、错设备、移动、候选过期、
准备失败保留旧快照及重复发布。

Windows Clang 共享 Release、静态 Debug 的 Vulkan 安装消费者及 Chrome WebGPU
使用[自定义材质](../../tests/regression/rendering/material_case.h)验证发布结果与当前快照的绑定一致，
均通过 `material-publication-ok`、`forward-view-state-ok` 和 `gpu-live-ok`。
此次未复验 Linux、MSVC 或完整发布矩阵，未引入协程适配器。

### 公共 API 一致性复验

2026-12-20，基于 `5de3eb1d` 的本地修复。逐项核对默认 Program 编译、材质候选、
视图与前向状态、图执行及安装消费。对照 v0.76.0 标签整理[迁移步骤](../guides/build.md#从-v0760-迁移到当前开发版)。

- 复现重复选择原纹理、采样器和数值时修订从 2 变为 3，导致旧候选过期。
  修复后重复整批或仅重传采样器均保持修订和候选。原所有者释放后仍拒绝失效引用。
- MSVC 19.41 严格检查拒绝用整数初始化正交高度的可选浮点值。测试改用浮点字面量。
  旧构建目录的阴影缓存对象记录了零个头文件依赖，仍引用旧的绘制列表签名。
  新目录记录了 337 个依赖。共享、静态 Release 分别通过 10/10，包括安装与父工程消费，
  均未开启实机测试。
- Windows Clang Debug 除打包外通过 11/11，生命周期 90 例，前向回读、查看器离屏和
  双窗口通过。Emscripten Release 修复前通过 9/9，修复后复跑单元 7/7。
  Windows Clang 共享 Release Vulkan 和 Chrome WebGPU 重新安装、编译并运行消费者，
  均输出 `material-publication-ok`、`forward-view-state-ok` 和 `gpu-live-ok`。
- 交付脚本 10/10，规范锁文件及文档检查通过。本机未启用 WSL。本轮不覆盖 Linux、
  同一冻结提交的七组 SDK 验收或发布下载复核。

## API-07 协程观察

07c 的隔离实验见提交 `256af457`，07d 的独立适配器见 `7b45ffae`。
07e 使用 Caors 0.19.0 和[直接等待接口](../design/public-api.md#api-07-可选协程适配)。
本地发布归档通过 SHA256 校验，各配置分别安装 Caors 与 Granit 再构建
[独立消费者](../../tests/backends/common/async.cpp)。

- Windows Clang 共享 Release 和静态 Debug 的 Vulkan 消费者通过 CTest，
  Emscripten Release 在 Chrome 无头 WebGPU 下输出 `async-gpu-ok`。直接等待设备和
  缓冲区，上传 42，取消一份提交观察，验证另一份观察成功且回读字节与 42 一致。
  宿主只推进实例和渲染执行器。
- 上述三种配置分别通过七组 GPU 与渲染图契约测试。Windows 两种配置还独立构建并运行
  非协程的 `gpu_minimal` 与 `graph_minimal`，各回读四字节。
- 模拟后端覆盖立即失败、初始化途中关闭、作用域拒绝登记、无续体许可和取消观察。
  比较回读等待与直接查询在前序提交失败、数据缺失、映射期间设备丢失时的错误。
- 复验时以 `tests/packaging/caors_async` 为独立 CMake 源目录，
  `CMAKE_PREFIX_PATH` 指向对应安装前缀。桌面构建后运行 CTest。Web 还需指定
  Emscripten 工具链并将前缀加入 `CMAKE_FIND_ROOT_PATH`，通过本地 HTTP 打开
  构建目录中的 `lifecycle.html`，检查上述输出。

本轮未验证 Linux、跨线程恢复、真实设备丢失或 Gneiss 宿主集成。
未运行发布矩阵或联网冷构建。

## API-00 使用侧基线

[目标程序与候选签名](../design/public-api.md#api-00-使用侧评审稿)。
审计起点为文档分支 `a8847506`，相对 `main@7d6d3046` 仅修改文档，工作区干净。
以下在 Windows 使用已有构建目录和安装包复跑，未做干净构建，未验证候选接口。

| 检查 | 本轮结果 |
|---|---|
| Windows Clang 共享 Release、静态 Debug，Emscripten Release 的 CTest unit 标签 | 分别 8/8、8/8、7/7 |
| Windows Clang Release 宿主工具和安装消费，Caors 共享、静态 | 四组各 4/4 |
| Windows Clang Debug 查看器 | viewer 模型和相机 2/2，隐藏窗口回读 viewer-pixels-ok |
| 安装消费者 lifecycle | Windows Vulkan 共享、静态及 Chrome WebGPU 均观察到 graph-execution-ok、material-publication-ok、forward-pixels-ok 和 gpu-live-ok |

另用两个临时 CMake 消费者从安装包查找 GranitGPU，Windows Clang 共享 Release 与静态
Debug 分别编译运行。只链接 gpu 的程序将整数 12345 的四字节表示上传并在同一编码器
读回，一次提交后逐字节一致。只链接 render_graph 的程序清零四字节临时资源并用
副作用 Pass 读回，全零。两者均在宿主推进下排空。第三个程序以现有
[查看器](../../examples/model_viewer/viewer.h)的手工装配为基线。

复验时对上述运行库目录执行 `ctest --test-dir <目录> -L unit --no-tests=error`，
宿主和安装消费者去掉标签条件，查看器使用 `-R viewer` 及测试程序的
`--smoke`。设备和浏览器步骤见[实机指南](../guides/build.md#验证无窗口设备)。
临时程序只验证 API 组合可行性，下一阶段再纳入独立示例和回归。未复跑 Linux、
MSVC、完整打包及发布矩阵。阶段结果不替代固定提交的候选验收。

## Slang 专题本地收口

[核对范围](../plans/implementation.md#slang-专题-v059) · [调用示例](../design/rendering/shader-tools-api.md#两条使用路径)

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

[使用侧评审 P2–P7](../plans/public-api-review.md)基于 `cd0d16ed` 至 `c90ab7a6` 的文档变更，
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

[使用侧清单](../plans/public-api-review.md) · [公共命名](../design/architecture.md#公共命名与身份)

以 `b6873157` 的公共头为准，逐份比对本地 Windows 共享安装包与源码内容。
用 Clang 23.1.7、Ninja、Release 和 C++20 为每个头单独编译一个只包含该头的翻译单元。

- `GranitGPU` 的 24 个头通过。按组件使用导出目标，两个适配器额外提供宿主 SDL3
  或 ImGui 头。计数不含生成的 `export.h`、`options.h` 和标准 Slang 源码。
- `GranitShaderTools` 的 8 个头通过。首次配置缺少 Slang 包路径，
  指向本地 Slang 2026.24.1 SDK 的 CMake 配置后通过。
- v0.280 共享命名表与仓库 B01-D05 表的 Granit 项集合一致。三个命名空间下
  31 个类型均通过全限定名 `sizeof` 编译检查。只核对可见性和完整类型，
  未据此判断链接、运行结果或跨平台兼容性。

## 跨 Program 材质映射与管线复用

[材质绘制契约](../design/rendering/material.md#alpha-mask-与纯深度绘制) ·
[独立安装消费者](../../tests/regression/rendering/mask_case.h) · [测试着色器](../../tests/shader_tools/mask.slangh)

- Windows Vulkan 共享 Release、静态 Debug 和 Chrome WebGPU 静态 Release 均通过
  `material-mask-ok`、`material-pipeline-reuse-ok` 及 `gpu-live-ok`。
- 深度入口交换透明度与阈值的偏移，更改字段名和默认值，将 Uniform 和纹理从槽
  0、1 移至 2、3。主模板按 ID 提供数值和纹理。阈值依次为 0.5、1、0，
  每轮核对颜色、纯深度相等探测和阴影各 16 个像素的全部通道。
- 每轮重新解析四条绘制管线，保留上一轮所有者。后两轮逐项核对新旧公开身份不同、
  底层记录 ID 相同且至少有两个公开身份。四个用途的记录彼此不同。
  这里验证设备内仍存活的管线复用，不涉及驱动缓存持久化。

## 绘制预检与模块隔离

[绘制管线](../design/rendering/material.md#130-绘制管线解析) ·
[模块测试](../../tests/unit/gpu/mock/lifecycle_test.cpp) · [安装消费者](../../tests/backends/common/lifecycle.cpp)

- Windows Clang Debug 12 项通过，查看器像素和双窗口呈现通过。模拟设备确认槽位冲突、
  Uniform 范围超限或布局缺槽时，绘制请求直接失败，后端模块创建次数不变。
- Windows 动态和静态 Shader Tools 缓存测试确认更改导入文件后，SPIR-V 和 WGSL
  的片元代码均改变。模拟设备用同名库快照注入候选模块失败，两个设备仍命中旧模块，
  随后分别创建新模块。旧版本由调用方保留。
- Windows Vulkan 共享 Release、静态 Debug 和 Chrome WebGPU 静态 Release 中，
  两台逻辑设备从同一库请求相同计算代码，库释放后分别取得模块。互查身份被拒绝，
  释放第二台设备的模块后第一台仍通过计算和图像回读。真实设备未注入后端更新故障。

## Shader 资源预算

[Portable 资源预算](../design/rendering/shader.md#portable-资源预算) ·
[设备绑定预检](../design/gpu/binding-pipeline.md#设备绑定预检)

- Windows 共享和静态 Shader Tools 的源码及安装消费者各通过 4 项测试。实际编译覆盖
  跨组 12 与 13 个 uniform、顶点位置 16、256 次工作组调用和共享存储边界。
  SPIR-V 和 WGSL 均接受 4096 个 `uint` 的共享数组，拒绝 4097 个。
- Windows Clang Debug 根工程 12 项测试通过，模拟设备覆盖跨阶段绑定合并、冲突、
  设备限额及关闭后调用。查看器通过隐藏窗口和双窗口呈现检查。
- Windows Vulkan 共享 Release、静态 Debug 和 Chrome WebGPU 静态 Release 安装消费者
  在创建模块前预检计算入口绑定，均通过图像、Forward、材质遮罩回读及 `gpu-live-ok`。

## 阶段制品交接

[公共接口](../design/rendering/shader.md#从-program-到运行库) ·
[生成与复验](../guides/build.md#宿主着色器工具) ·
[解码测试](../../tests/unit/gpu/core/shader_codec_test.cpp)

- Windows Clang Debug 根工程 12 项测试通过。检查截断、摘要损坏、版本及长度错误、
  尾随数据、同格式重名、整批失败和输入释放后的读取。查看器通过隐藏窗口像素和双窗口呈现。
- 用同一份双端编码表和回归基准构建 Windows 共享 Release、静态 Debug 和 Web 静态
  Release 的独立安装消费者。22 个标准入口各有两种目标格式。按目标比对代码后，
  Vulkan 与 Chrome WebGPU 均通过图像、Forward、材质遮罩回读及 `gpu-live-ok`。
  Chrome 的 `broken` 诊断来自故意提交的无效 WGSL。
- 验收覆盖 Granit 代码与反射的交接。未运行 Linux 或 Gneiss 的资产导入、打包和发布。

## Program 编译缓存

[公共调用](../design/rendering/shader.md#program-增量编译) ·
[宿主契约测试](../../tests/shader_tools/host.cpp)

- Windows Clang Release 在共享和静态 Caors 下分别构建 Shader Tools 与安装包独立消费者。
  四种配置各通过 host、program、cache 和 portable 检查。新增导入路径用例单独复验 cache。
- 验证双目标顺序归一、单目标隔离、会话移动、工作会话重建计划、工具链摘要变更、
  跨线程及回调重入拒绝、零容量、最近使用顺序与淘汰后只读制品寿命。
- 导入 `palette_color` 时先仅提供 `palette-color.slang`。新增优先路径
  `palette_color.slang` 后，即使正文相同，复核旧计划仍报读取错误。
  新会话重新分析后选择优先路径。另覆盖依赖删除、正文变化、读取异常与验证器缺失。
- 使用宿主契约测试模拟 Cooker 的工作会话，未接入真实 Gneiss 资产队列、磁盘缓存或设备预算。
  本轮未在 Linux 上运行验证器。

## 查看器和回归测试分离

- Windows Clang Debug 根工程 12 项测试通过。分别运行查看器测试程序的隐藏窗口回读、
  设备初始化取消和双窗口呈现，确认相机输入、像素变化和交换链生命周期。
- Windows Release 离线执行 [桌面安装验证](../../scripts/check_desktop.cmake)，
  查看器 5 项、ImGui 3 项通过。使用本轮安装目录的标准源码重新生成 Vulkan 头，
  关闭测试入口重建示例，确认 Ninja 构建图未引用测试目标或回归目录。
  恢复测试入口后查看器 5 项复验通过。
- [标准编译工具](../../tools/shader_compiler/main.cpp)在共享和静态 Caors 下分别从源码、
  已安装的 Shader Tools 构建，各通过 3 项检查。生成的双端头与迁移后的基准逐字节一致。
  Vulkan 和 Chrome WebGPU 消费者均通过图像、Forward 和材质遮罩回读。
- 未在本机执行 Linux Wayland 验证。查看器使用 Vulkan 制品，浏览器覆盖来自独立消费者。

## 标准 Program 双端像素验收

[生成与安装步骤](../guides/build.md#宿主着色器工具) ·
[组合清单](../../tools/shader_compiler/main.cpp) ·
[设备消费者](../../tests/backends/common/lifecycle.cpp)

- Windows Clang Release 复用[源码分析](#shader-tools-源码分析)的工具配置。
  共享和静态 Caors 的源码构建、安装后独立消费均通过三项 Shader Tools 测试。
  18 个绘制组合覆盖标准库全部 22 个入口。共享阶段在不同组合中的目标代码与反射一致。
  生成头与仓库基准逐字节相同，SHA-256 为
  `353557b69e266fa20d7de28b6b3f3baa6c4ca431dafd6688506793fdfd59335b`。
- 将同一个生成头通过 `GRANIT_TEST_PORTABLE_HEADER` 传给已有 Windows 共享及 Web
  静态 GPU SDK 的全新消费者构建。Vulkan `lifecycle --live` 和 Chrome WebGPU
  `lifecycle.html` 都返回 `image-regression-ok`、`forward-pixels-ok`、
  `material-mask-ok` 与 `gpu-live-ok`。浏览器的 `broken` 语法诊断来自故意提交的无效模块。
- 本轮验证标准代码生成和现有设备回读场景。未逐组合建立独立像素基准，
  未覆盖 Linux 或真实 Gneiss Cooker。

## Shader Tools 联合编译

[公共契约](../design/rendering/shader.md#program-联合编译) ·
[宿主消费](../../tests/shader_tools/host.cpp) · [复验入口](../../tests/shader_tools/CMakeLists.txt)

使用[源码分析](#shader-tools-源码分析)的 Windows 环境，静态及共享 Caors 的源码构建、
安装后独立消费均通过 `granit.shader.host`、`granit.shader.program`、
`granit.shader.portable`。带空格的临时目录也通过安装消费者的 Program 用例。

- 同模块及跨模块图形组合均能输出两端代码。分别验证单目标图形、WGSL 计算、
  共享 Uniform、实际入口、依赖和目标摘要。跨会话计划、缺失验证器及第二目标失败
  不交付部分结果。
- 拒绝 location、分量数、插值、资源类型与字段类型冲突，并拒绝组号 4。
  单独请求 WGSL 时，回译曾漏检等长的 `float4` 与 `uint4` 冲突。
  加入同源 SPIR-V 复核后原用例失败如预期，合法请求仍只返回 WGSL。
- 本轮未验证 Linux、真实 Gneiss Cooker、完整设备预算或新制品的双端像素结果。

## Shader Tools 构建计划

[计划接口](../design/rendering/shader.md#构建计划) · [宿主消费](../../tests/shader_tools/host.cpp)

使用[源码分析](#shader-tools-源码分析)的 Windows 配置。共享和静态 Caors 的源码构建、
安装后独立消费均通过 `granit.shader.host` 与 `granit.shader.portable`。

- 交换目标顺序、用显式零代替默认零、提供合法但未消费的维度均保持原指纹。
  目标集合变化只影响指纹，快照变更后旧定义被拒绝，重建定义产生新指纹。
- 拒绝空目标、重复目标、未知配置、非法供值及条件宏冲突。真实 Slang 片元入口
  被投影宏移除时，计划失败。
- 同输入在独立工作线程重建后指纹一致。跨线程使用原会话、跨会话认领计划均被拒绝。
  移动构造和赋值转移身份，原会话被覆盖后仍可读取旧计划。

未覆盖 Linux、真实 Cooker 队列、联合链接或计划到双目标制品的端到端交付。

## Shader Tools Program 配对

沿用[源码分析](#shader-tools-源码分析)的 Windows 宿主环境，静态和共享 Caors 的
源码构建及安装消费者均通过 `granit.shader.host` 和 `granit.shader.portable`。
[消费用例](../../tests/shader_tools/host.cpp)使用 Slang 目录验证自动图形与计算组合、
显式共享顶点与纯深度、函数体更新、新增入口不抢占、规则摘要和会话结束后的变体投影。

缺失历史、切换来源、签名变化、快照不符、跨条件组合、孤立片元、重复键、
同键换绑和孤立规则均拒绝。未覆盖源码内组合声明、联合链接或真实 Gneiss 持久化。

## Shader Tools 源码分析

[源码接口](../../include/granit/shader_tools/source.h) ·
[独立消费者](../../tests/shader_tools/host.cpp) ·
[构建方法](../guides/build.md#宿主着色器工具)

Windows Clang 23.1.7 Release、Slang 2026.24.1。宿主工具为静态库，分别搭配
Caors 0.18.0 共享库与静态库。源码构建与安装后的独立消费均通过
`granit.shader.host` 和 `granit.shader.portable`。安装消费时使用同一前缀下对应的
Caors SDK 和 CaorsBuild 配置。

覆盖普通函数库、显式片元入口、顶点与片元互斥条件、计算入口、重复分析修订、
读取错误、失败后恢复、重入、移动、跨线程拒绝和会话销毁后的目录读取。
本轮未验 Linux、完整 Program 解析或真实 Gneiss 导入流程。

## Shader Tools 会话原型

[候选契约](../design/rendering/shader-tools-api.md) ·
[独立实验](../../tests/shader_tools/session_probe/probe.cpp)

Windows Clang 23.1.7 Release、Caors 0.18.0、Slang 2026.24.1。使用已安装的宿主 SDK，
在仓库根目录执行以下命令，两个变量分别指向宿主安装前缀和 Slang SDK 根目录。

```powershell
cmake -S tests/shader_tools/session_probe -B build/session-probe -G Ninja `
  -DCMAKE_CXX_COMPILER=clang++ -DCMAKE_BUILD_TYPE=Release `
  "-DCMAKE_PREFIX_PATH=$hostSdk" "-DGRANIT_SLANG_ROOT=$slangSdk"
cmake --build build/session-probe
ctest --test-dir build/session-probe --output-on-failure --repeat until-fail:5
```

- Slang 在三个宏配置中分别枚举顶点、片元及两者，能显式检查未标注片元函数。
  原型逐条件检查入口名，拒绝跨条件拼接。同一条件新增片元后原配对仍有效，
  新配对可独立建立，沿用旧键和旧证据换绑则失败。
- 会话移动后原计划随身份转移。被覆盖、已销毁、其他线程或其他会话的身份均未通过。
  两个异步任务在收集会话销毁后独立重建，源码或宏变化未通过编译前检查。
  同输入经现有 `compile_slang` 生成的 SPIR-V 和 WGSL 各自逐字节一致。
- 连续五次通过。实验固定单模块、无重载签名和工具链，按值核对源码、入口与宏。
  配对和会话是实验内模型，未接入真实 Sidecar、正式计划摘要或 Gneiss 调度器。
  未测吞吐量及跨平台一致性。

## Slang 双目标反射与制品打包

[使用契约](../design/rendering/shader.md#语言与编译) ·
[混合字段](../../tests/shader_tools/mixed.slang) · [宿主消费](../../tests/shader_tools/host.cpp)

- 37 组输入中，34 组将入口、绑定、成员及目标代码一起生成至示例头。另三组分别核对
  混合字段、计算步长和不受支持的结构体。8 个叶片变体单独验证。
  混合用例的最后一个标量结束于第 68 字节，最小绑定覆盖尾部填充后为 80 字节。
  异阶段、绑定数量不符、同槽异长和非浮点顶点对象表均被拒绝。
- 标准示例、材质换槽、遮罩和计算消费者使用生成的接口。四组探针经相同宿主入口核对
  Mesh 和材质，组 3 的只读对象表步长为 80 字节。Vulkan 与 Chrome WebGPU 均通过
  双视图分批、覆盖和像素回读。Model Viewer 通过模型、相机与像素检查。
- Windows 共享及静态 Caors 独立安装消费者各通过 2/2。Windows Clang Release 共享
  10/10、Debug 静态 11/11、Emscripten Release 9/9。首次并行复验中共享库压力测试在
  关闭阶段超过 30 秒。保留原限制，单项连续两次及整套重跑通过，超时原因未确认。
  未验 Linux、远端 CI 及 Gneiss 资产导入。

## Slang 双目标迁移

[宿主契约](../design/rendering/shader.md#语言与编译) · [复验步骤](../guides/build.md#宿主着色器工具)

- Windows x64 使用 Slang 2026.24.1。联网冷配置下载并校验 SDK，离线配置复用缓存。
  共享与静态 Caors 下宿主及其独立安装消费者各通过 2/2，Tint 单工具包通过清单校验。
  [宿主测试](../../tests/shader_tools/host.cpp)覆盖受控 import、依赖失效、阶段冲突及跨组绑定。
  [制品检查](../../tests/shader_tools/portable.py)对 36 组制品和 8 个叶片变体执行独立验证。
- 实测同时指定位置和旧语义会使 WebGPU Mesh 顶点槽位偏移。改为只指定位置后，
  对比原生与 WGSL 回译制品的输入输出槽位。Chrome WebGPU 通过图像回归、前向光照和
  材质遮罩回读。Vulkan 验证层下完成真实设备生命周期，未报告验证错误。
  Windows Clang Debug 的 model_viewer 通过模型、相机和像素测试。
- Windows Clang Release 共享 10/10、Debug 静态 11/11、Emscripten Release 9/9。
  [专项探针](../../tests/shader_tools/slang/probe.py)另用 slangc 检查 25 组双目标入口，
  对 Mesh 与材质从两端反射生成一致的绑定表。Vulkan、Chrome 均通过双视图分批绘制。
  专项生成器只覆盖连续 float4 记录。未验 Linux 和远端工作流。

## HLSL 增量编译和材质管线复用

[调用契约](../design/rendering/shader.md#宿主增量编译) · [宿主测试](../../tests/shader_tools/host.cpp)
· [管线测试](../../tests/unit/gpu/mock/lifecycle_test.cpp)

- 叶片 12 次请求首次编译 8 份。重排宏后重建 0 份，修改裁剪 include 重建 4 份，
  修改主文件重建 8 份。覆盖嵌套文件变化、依赖删除、解析器异常、恢复旧内容、
  容量淘汰、零容量和外部快照寿命。相同输入跨缓存摘要相同，更换工具链摘要或依赖后不同。
- 模拟设备保留颜色、深度、阴影三条管线。分别修改颜色、阈值和纹理后新增 0 条。
  替换主入口代码新增 1 条，复用相同代码和深度状态新增 0 条，再修改深度状态、
  颜色格式各新增 1 条。旧快照仍可复用原管线。
- Windows Clang Release 宿主工具在共享和静态 Caors 0.18.0 下各通过 2/2，
  两个独立安装消费者均通过。Windows 共享 Release、静态 Debug 和 Emscripten Release
  的生命周期测试通过。未运行 Linux，未测真实驱动创建次数、Gneiss 持久化或 Slang 缓存。

## Program 离线 Feature 投影

[使用契约](../design/rendering/shader.md#按-program-投影离线-feature) · [样例](../../tests/shader_tools/leaf.slang)

- 叶片的 AlphaTest、Detail 各取两个值，三个程序共请求 12 次。测试调用方按逻辑键去重，
  实际编译颜色 4 个、深度 2 个、阴影 2 个。8 份 SPIR-V 均由 Tint 翻译为 WGSL，
  原始和回译 SPIR-V 均经校验。只在 AlphaTest 开启时读取裁剪依赖。
- 供值和声明重排不改变逻辑键，修改宏编码只改变编译输入。覆盖未确认消费、缺少必填值、
  非法来源、越界、重复值、宏冲突及程序引用诊断。
- Windows Clang Release 下，宿主工具分别链接动态和静态 Caors，两个配置各通过 2/2，
  独立安装消费者均完成编译和运行。根工程复用已安装的动态 Caors，着色器测试 2/2。
  未运行 Linux。本项不测设备管线重建次数或 Slang 特化。

## Alpha Mask 颜色、深度与阴影覆盖

[材质管线](../design/rendering/material.md#alpha-mask-与纯深度绘制) · [安装消费者](../../tests/regression/rendering/mask_case.h)

- 全屏三角形覆盖 4×4 像素，四列纹理 Alpha 字节分别为 0、64、128、255。
  同一材质依次发布阈值 0.5、1、0，复用管线。三条路径各保留 8、4、16 个像素。
  每次逐像素对照 CPU 预期并核对四个通道，包括阈值相等时保留。
- 纯深度入口没有颜色输出。下一遍加载深度，使用无裁剪的相等测试显示已写入区域。
  阴影入口共用标准 `cast.hlsl` 的编码函数，用 Alpha 区分零深度与透明清除值。
- Windows Clang Release 共享库 10/10、Clang Debug 静态库 11/11、Emscripten Release 9/9，
  宿主着色器工具 2/2。Vulkan 和 Chrome WebGPU 均输出 `material-mask-ok` 和 `gpu-live-ok`。
  未运行 Linux。
- 此项覆盖 HLSL 测试材质和真实附件，未覆盖标准场景自动选择投影物、级联和接收端过滤。

## 多个片元入口共用材质参数

[调用契约](../design/rendering/material.md#多个-program-共用一份材质参数)

- CPU 测试用模拟反射将主模板的裁剪阈值映射到深度与阴影布局的不同位置，
  检查默认值、覆盖和清除，拒绝未知 ID、类型冲突、重复用途、嵌套及跨族组合。
- 模拟设备在主入口完成、附加入口仍上传时拒绝部分发布。重新编辑使整批候选过期，
  两个旧绑定都保持可用。静态 Debug 增补测试曾发生一次崩溃，修正测试对模拟命令
  的重复访问后，原随机种子 104609759 通过，Windows 两个配置各连续通过 20 次生命周期测试。
- Windows Vulkan 和 Chrome WebGPU 安装消费者均输出 `material-programs-ok`。
  旧命令回读红色，新主入口和附加入口分别用双槽和单槽采样，均回读
  `(0, 128, 127, 255)`。此项验证共享数据的两份颜色输出，未验证真实深度和阴影裁剪。
- Windows Clang Release 共享库 10/10、Clang Debug 静态库 11/11、Emscripten Release 9/9。
  增补模拟设备用例后单独复测三项配置的生命周期测试。未运行 Linux。

## 同族材质资源迁移

[调用契约](../design/rendering/material.md#持续资源选择) · [Slang 专题](../plans/implementation.md#slang-专题-v059)

- 模板测试覆盖 ID 和名称冲突、漏绑、重复映射与槽位类型错误。设备测试检查拒绝迁移后
  旧候选仍可用，成功迁移撤销旧候选，显式丢弃不兼容选择后旧快照仍可用。
- 安装消费者先录制旧命令，再释放原视图和采样器的所有者。纹理参数 101 从槽 1
  展开到槽 3 和 4，采样器参数 202 从槽 2 移到槽 5。新模板重新准备、发布并解析管线。
  Windows Vulkan 和 Chrome WebGPU 回读的 RGBA 分别为 `(255, 0, 0, 255)` 和 `(0, 128, 127, 255)`。
- Windows Clang Release 共享库 10/10、Clang Debug 静态库 11/11、Emscripten Release 9/9，
  宿主着色器工具 2/2。两端均输出 `material-publication-ok` 和 `gpu-live-ok`。未运行 Linux。
- 使用 HLSL 样例验证第零组片元资源，未覆盖多 Program 投影或 Gneiss 资产重载。

## 材质持续资源选择

[调用契约](../design/rendering/material.md#持续资源选择) · [资源保活](../design/gpu/resource-ownership.md#采样资源持有)

- 设备生命周期测试验证同一 View 和 Sampler 的独立捕获、公开 Ref 失效、
  资源权限与类型、参数和绑定重复、跨设备整批拒绝及失败后旧候选仍可轮询。
  部分清除保持设备关联，清空后可改用另一设备。持有选择不阻止设备关闭。
- 安装消费者先录制旧绑定，再由两个材质捕获同一组资源。释放原 Owner 后放弃准备，
  只改数值再准备并发布。清除选择、释放材质后才提交两份命令，分别检查旧、新像素。
- Windows Clang Release 共享库 10/10、Clang Debug 静态库 11/11、Emscripten Release 9/9，
  包括安装与父工程集成。Chrome 运行安装版 WebGPU 消费者得到
  `material-publication-ok` 和 `gpu-live-ok`。未运行 Linux。
- `2f92482b` 阶段仅按物理绑定号选择资源，跨模板迁移见上节。

## Slang 专题 v0.59

Windows，安装版 Granit GPU，Clang Release 共享库及 Emscripten Release 静态库。
外部输入为 `gneiss-granit-slang-codex-v0.59/validation`，未随仓库分发。
交接包的 33 个 Python 模型和 12 个 C++20 探针通过。以下为独立实验，未接入默认构建。

### 首轮对照（36912658）

使用 Vulkan SDK 的 `slangc 2025.11-12-gc5295eae2`。默认生成的 SPIR-V 1.5
及入口 main 与本次消费条件不符，显式指定 `-profile spirv_1_3 -fvk-use-entrypoint-name`。
原样组和对照组各有 23 对阶段产物，均通过 Vulkan 1.1 spirv-val、入口、Mesh 绑定和
字段偏移、依赖及缺失 Program 诊断检查。叶片按颜色、深度、阴影分别生成 4、2、2 组。

| 输入 | Windows Vulkan | Chrome WebGPU |
|---|---|---|
| 原样 Mesh | 23 个模块及四组读回通过 | 第三个模块 meshVS 失败，单独调用 getCompilationInfo 确认同一结构重复声明 location 0 |
| 对照 Mesh | 23 个模块及四组读回通过 | 23 个模块及四组读回通过 |

对照组只改构建目录中的输入副本。去掉 legacy.hlsli 的 POSITION 语义消除重复位置，
并用 SV_VulkanInstanceID 使 SPIR-V 直接使用 InstanceIndex，原样组额外使用 BaseInstance
和 DrawParameters。两种索引在非零首实例时需另测。这些改动仅用于定位差异。

四组检查分别为绿色三角形、固定参数丢弃、固定参数细节颜色和开启 Detail 的颜色入口。
后三组使用自制顶点入口传入 0.25。尚未绘制 Mesh、完整叶片深度和阴影，
也未验证真实泛型特化、Linux 或生产编译器集成。

### 固定版本复验（a109b20a）

使用 [Slang v2026.24.1](https://github.com/shader-slang/slang/releases/tag/v2026.24.1)
的 `slang-2026.24.1-windows-x86_64.zip`，下载后校验 SHA-256
`ce59e80bc83f2d7356e77ee5bb91ba28fa22efed293c1215e1cf3ed99c2a4cd2`。
探针默认检查工具版本，未将编译器加入 Granit 安装依赖。

- 原样 Mesh 无需修改。Windows Vulkan 与 Chrome WebGPU 均加载 25 个模块，
  各通过 10 组像素读回并正常排空。包含首轮四组以及颜色、深度、阴影各两组。
- 输入透明度 0.25，绑定阈值 0.25 时保留，0.5 时丢弃。直接创建无颜色输出的
  depthFS 管线时两端均失败。新增两个片段包装入口调用原深度或阴影函数并补颜色输出，
  随后清除颜色、加载深度、等深重绘，验证实际深度写入。未验证纯深度管线。
- 独立 WebGPU 页面使用原样 Mesh、64 字节视图和步长 80 的两条对象记录。
  首实例为零时，绘制一个实例得到透明黑，两个实例得到红色。
  对照绘制从实例一开始也得到红色。该页面直接使用浏览器设备，未通过 Granit 绘制 Mesh。
- 原样 SPIR-V 反汇编仍含 InstanceIndex 减 BaseInstance，WGSL 直接使用 instance_index。
  v0.59 规定首实例为零，两个后端均固定传零。非零值只用于观察差异，
  未在 Vulkan 实测。尚需验证 Granit 多组绑定绘制、泛型特化和其他宿主平台。

### 纯深度与 Mesh 消费者复验

固定使用上述 2026.24.1 工具，移除两个颜色包装入口，新增一个单组 Mesh 顶点入口，
合计 24 对阶段产物。Windows Vulkan 和 Chrome WebGPU 的安装版 Granit 消费者均通过以下检查。

- 直接用原始 depthFS、shadowFS 创建无颜色附件管线。片元输入为 0.25，
  阈值 0.25 保留、0.5 丢弃。下一次绘制加载深度并等深测试，连同颜色用例共 10 组读回。
- 保留原始两组 Mesh 编译及加载。实际 Granit 绘制使用构建目录中的单组副本，
  将对象表从组 3 绑定 0 改到组 0 绑定 1，采用 SV_VulkanInstanceID，首实例始终为零。
  视图大小 64 字节，对象步长 80 字节。声明最小范围仅 64 字节时管线请求失败。
  按两条记录绑定 160 字节，同一顶点流绘制一个实例得到全透明，两个实例得到全红，
  验证完整 8 × 8 目标。原始多组布局尚未通过 Granit 绘制。
- 所有读回完成后排空设备。标准阴影图仍将深度编码到颜色纹理，未切换到深度采样。

Windows Clang Release 共享库 10/10、Clang Debug 静态库 11/11、
Emscripten Release 9/9，含安装消费。覆盖纯深度加载前置、跨设备拒绝、
管线缓存隔离、数值等值覆盖迁移、清除后候选过期与已发布快照保留。
浏览器绘制由独立探针执行。未覆盖 Linux。

### 原始 Mesh 多组绘制

使用 Slang 2026.24.1 对 v0.59 的 validation/slang 再生成 24 对阶段产物。
[安装消费者](../../tests/shader_tools/slang/draw.cpp) 在 Windows Vulkan 和 Chrome WebGPU
保留单组对照，另以原始 meshVS、meshFS 绘制。视图为组 0 的 64 字节 Uniform，
对象表为组 3 的 160 字节只读 Storage，组 1、2 复用空组。首实例为零。

- 逐字节检查 8 × 8 目标。一个实例全透明，两个实例全红。仅平移相机后全透明，
  仅反向平移第二条对象记录后恢复全红。最后一轮在开始通道后释放输入组和缓冲区所有者。
- 无效组在通道开始时被拒绝。缺组、组序错误在绘制时被拒绝，之后仍可正常录制。
- Vulkan 对声明 DrawParameters 的模块要求设备支持 shaderDrawParameters。
  本次设备支持该能力，未在缺少该能力的硬件上复验。
- 安装包生命周期场景还覆盖两组复用同一采样视图、第二组与附件冲突、动态偏移越界和重试。
  Vulkan 校验层曾发现采样布局转换漏掉部分 mip，修正去重条件后，两个消费者均无校验错误。
  Chrome WebGPU 同样通过生命周期和图像读回。
- 原始 Mesh 仅有两个有效输入组，未验证四组均有业务数据、材质多组反射或容量分批。

### 四组材质与实例分批

在原始 meshVS 上增加[片元探针](../../tests/shader_tools/slang/material.slang)，
固定版 Slang 共生成 25 对阶段产物。安装消费者手工声明测试接口，生成脚本核对两个
目标的反射。视图和对象表仍在组 0、3。组 1 的光照与组 2 的材质均使用绑定 0、
名为 color 的 16 字节向量。只将组 2 交给材质实例准备和发布。

Windows Vulkan 和 Chrome WebGPU 均通过场景快照、视图、绘制列表和材质管线完成读回。
三个对象使用同一几何和材质。每条记录 80 字节，矩阵按行写入，单批预算 160 字节。

| 起始包 | 实例数 | 绑定范围 | 8 × 8 实测 |
|---|---|---|---|
| 0 | 2 | 起点零，160 字节 | 两个对象均移出视野，全部透明黑 |
| 2 | 1 | 对齐后的非零起点，80 字节 | 原点对象可见，青色光照乘黄色材质，全部不透明绿 |

首视图两批分别清除和读回，首实例均为零。第二视图使用同一场景快照，只保留首视图
索引 1 的对象。核对带代次身份后，将该对象重新打包为批内索引 0，复用尾批范围，
更新相机矩阵后全部为不透明绿。Windows Vulkan 已开启校验层，未报告校验错误。

Windows Clang 共享 Release 10/10、静态 Debug 11/11、Emscripten Release 9/9，
含安装消费。浏览器另运行生命周期消费者并读回图像。未覆盖自动生成材质映射或
生产 Slang 工具链。

### 复现

按[宿主工具指南](../guides/build.md#宿主着色器工具)构建 `host_contract`，用
`host` 指向它的可执行文件。将 slangc、spirv-val、spirv-dis、tint 加入 PATH。
在仓库根目录执行以下命令。
固定版本直接使用原样输入。旧工具对照可显式传 `--version 2025.11-12-gc5295eae2`，
输入改写另加 `--adapt-mesh`。不同实验使用不同目录，生成后重新构建对应消费者。

```sh
python -B tests/shader_tools/slang/probe.py ../gneiss-granit-slang-codex-v0.59/validation/slang build/sl059/original --host "$host"
cmake -S tests/shader_tools/slang -B build/sl059/native -G Ninja -DPROBE_DIR="$PWD/build/sl059/original" -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_COMPILER=clang++
cmake --build build/sl059/native
```

配置前将 Granit 和 Caors 安装前缀加入 CMAKE_PREFIX_PATH 环境变量。
运行 slang_draw。Windows 上另设 `VK_INSTANCE_LAYERS=VK_LAYER_KHRONOS_validation`
和 `VK_LOADER_DEBUG=layer`，对 slang_draw 和安装消费者的 `lifecycle --live` 核对校验层
加载日志，并检查有无 Validation Error 和 VUID。仅核对读回颜色无法排除布局错误。

Web 使用独立目录、Emscripten 工具链和对应 Web 安装包，
省略原生编译器选项。通过本地 HTTP 服务打开 lifecycle.html，成功时显示
`slang-draw-ok`。另从生成目录提供 HTTP 服务，打开 mesh.html 检查 `mesh-ok`。

## Gneiss 交付核对

### 窗口输出复验

Windows Clang Debug 共享库，开启 `GRANIT_BUILD_EXAMPLES` 和 `GRANIT_GPU_TEST_LIVE`。
14 项测试通过，包含 `viewer.present`、`viewer.live`、取消和安装消费。
另在 Intel UHD Graphics 630 上加载 Vulkan 验证层运行 `--present-smoke`，未见验证错误。
测试检查提交接纳、呈现结果和左窗关闭后的右窗输出路径。只在离屏用例比较像素，
不据此认定窗口色彩管理、增强路径或其他平台已通过。

### 初次审计复验范围

Windows Clang Debug 共享库，`GRANIT_BUILD_EXAMPLES=ON`。将根工程和 Caors 分别安装，
用 [GPU 消费者](../../tests/packaging/gpu/CMakeLists.txt) 的 `GranitGPU_DIR` 和 `caors_DIR`
指定两份安装包，打开 `GPU_TEST_LIVE`。6 项通过，包含 Vulkan 实机、启动和双窗口。
根工程 11 项测试分两批通过，含 `granit.gpu.packaging`。其中父工程的
[`gpu.shared_runtime`](../../tests/packaging/gpu/host.cpp) 比较宿主和插件中 Caors
错误域的地址并通过，覆盖该测试进程。未运行实际 Gneiss 宿主。本轮未复验 Linux、
浏览器、静态库、增强呈现或真实设备丢失。其余能力依据分节记录与源码核对。

## 当前入口

GRANIT-000 的基线核对与 GRANIT-001 的[模块处置](../design/reconstruction.md)已完成。
GRANIT-002 的[独立构建入口](../guides/build.md#构建-gpu-core)已建立。
003 已完成[运行库接入](../design/caors-integration.md)。
004 已验证提交契约。005、006 已完成模拟后端与故障注入。007 已验证日志不可用时的错误报告和回收。
M0 的 000–007 已按原范围完成。M1 的 010–012 已验证内部资源契约。已完成
[公共调用评审](../design/public-api.md#使用侧评审结论)，013–016 已实现无窗口初始化和默认队列检查。
[设备复审](../design/gpu/device-api.md#独立消费者复审)的三项问题已修复。Chrome 注入异常丢失通知，
先关闭和先推进均在排空后保留故障。硬件真实丢失未复现。

### 023–025 M1 验收

025 按无窗口设备与生命周期范围通过。复现入口见[构建指南](../guides/build.md#验证无窗口设备)。
[公共 API 复审](../design/public-api.md#今天能调用什么)区分独立消费和内部生产者。

| 证据 | 实际覆盖 |
|---|---|
| T1 内部 | 010–012、017–022 的资源表与状态机验证跨设备、失效、拒绝与接纳不明、乱序、共享保活、故障和排空。 |
| 023 Windows Vulkan | 静态和动态各用父工程、迁移安装包跑正常与首次启动退出。另用静态程序提交一次真实命令，前三轮延后读取 Fence，确认载荷未释放，随后只退休和析构一次。这只控制观察时点，不推断 GPU 忙了三轮。SDK 1.4.321.1 的 Khronos 验证层在 9 次运行均确认加载，未见验证错误。 |
| 024 Chrome 158.0.8127.108 | Emscripten 5.0.6、emdawnwebgpu v20251002.162335、单线程。两种消费者各四组，静态提交三组，共 11 组。正常提交等待无关宿主定时器后才交付真实完成通知。两种丢失注入均先看到失败，放行通知后才退休、排空。 |
| 退出顺序 | 首次请求推进一次即关闭，取到取消，仍保留实例。浏览器先收到独立定时器事件，再继续推进。最后一轮确认工作记录已析构、设备和实例排空，才停止宿主推进。无普通绘制帧。 |

丢失为通知注入，接纳不明用可控后端覆盖。未触发真实驱动丢失，未覆盖 Linux、呈现或业务数据。
公开提交、读写与内容验证见 [048 无窗口验收](#048-无窗口验收)。

### 021–022 关闭和丢失

- 021 的[独立消费者](../../tests/backends/common/lifecycle.cpp)验证设备局部关闭、其他设备继续使用、
  实例整体排空和停止接纳。[提交用例](../../tests/backends/common/progress.cpp)在提交后停止普通工作，
  仅靠宿主事件推进。故障和排空按[公共快照](../design/gpu/device-api.md#关闭和设备丢失)分别判断。
- 022 的[可控后端](../../tests/unit/gpu/mock/lifecycle_test.cpp)覆盖接纳不明、同轮丢失、迟到通知、
  先解除执行载荷再等待回调。Chrome 通过[测试页](../guides/build.md#验证无窗口设备)注入丢失，
  只用公开结果判断故障。在途用例延迟真实完成通知，验证先失败、再排空。
- Vulkan 正常提交在 Windows 上实测。按[设备丢失规则](https://docs.vulkan.org/spec/latest/chapters/devsandqueues.html#devsandqueues-lost-device)
  区分提交与零超时 Fence 等待。仅后者返回丢失时解除对应使用，不发布成功。
  未在驱动上触发真实丢失。两端生命周期验收见上节。

### 017–020 提交观察与退休

[调用方式](../design/gpu/submission-retirement.md#017020-从调用方观察一次提交)和
[状态机](../../src/gpu/command/timeline.cpp)已接入默认队列。生产提交的入口仍在内部。

- 017–018 的[契约测试](../../tests/unit/gpu/mock/lifecycle_test.cpp)覆盖跨队列、乱序、失败缺口、
  槽位和序号耗尽、回滚与隔离。最后一个观察者可先离开，历史副本可跨越设备释放。
- 019 的[静态验证程序](../../tests/backends/common/progress.cpp)在 Windows Vulkan 和 Chrome WebGPU
  各提交一个最小命令缓冲，立即关闭，靠宿主推进至排空，再读取成功终态。
  原生启用 `GRANIT_GPU_TEST_LIVE` 后运行 `granit.gpu.progress`。浏览器用 localhost
  提供构建目录的 `contract-tests/progress.html`，成功输出 `gpu-live-ok`。
- 020 在宿主线程同步销毁原生命令。契约测试分别跟踪安全证明、执行载荷解除、通知记录析构
  和共享 4096 字节测试页的预算归还。真实上传页分配器接入后还需用业务负载回验。
  缺少安全证明时保留记录，可能持续等待。故障交错见上节。

#### 早期设计推演

[调用示例](../design/gpu/submission-retirement.md#017020-从调用方观察一次提交)区分单项终态、
队列前缀与安全回收。以下为独立的单线程设计模型。

两条队列的 A1、A2、B1 共用一份资源。每项各有一次终态交付和一次独立的使用结束证明，
再加入一次撤销 A2 的两个观察者之一。枚举七个事件的全部顺序与三项各自的成功或失败，
共 40,320 种。逐步核对队列内连续成功前缀、跨队列隔离和共享资源最后一次解除。
模型均在三份使用结束证明到齐时释放一次。该模型未执行 Granit 状态机，不覆盖真实后端、
回调静默或销毁线程。

### 013–016 无窗口设备与默认队列

[设备公共头](../../include/granit/gpu/device.h)使用 Caors 结果类型。
[独立消费者](../../tests/backends/common/lifecycle.cpp)在父工程与迁移安装目录只链接 `granit::gpu`。
复现方法见[无窗口设备验证](../guides/build.md#验证无窗口设备)。

- 013 在首次推进前取消，验证重复操作、关闭后拒绝新请求、后端启动后丢弃请求仍能排空。
- 014 用无法满足的缓冲区限制请求 Adapter，检查错误分类。重新选择不依赖 Surface。
- 015 从默认和显式 Adapter 两条路径创建设备。检查启用限制、超限拒绝及两个设备独立关闭。
- 016 移动设备后保留队列归属，跨设备、非法操作和关闭后检查均失败。队列实际提交在 040 回验，
  不同队列的完成值隔离在 017–019 验证。

[模拟生命周期](../../tests/unit/gpu/mock/lifecycle_test.cpp)链接真实请求状态机与测试后端，
覆盖交付前取消、失败重试和旧回调、丢失、超过单轮预算后继续排空。驱动实际丢失和
永久未静默仍未验证。Windows Clang 共享与静态使用 Vulkan，Emscripten 静态在 Node
验证非硬件路径，真实设备另用 Chrome 验证。Linux 未运行。未提交绘制或计算工作。

### 启动与退出的顺序推演

针对[请求语义](../design/gpu/device-api.md)，用单请求模型枚举一次后端返回、回调静默、
取消、丢弃请求、实例关闭、两次取值和一次推进的顺序。约束返回先于静默，两次取值按序，
最后补一次推进。成功与失败各 10,080 种。成功时 1,392 种交付一次，8,688 种未交付，
模拟对象均只销毁一次。失败时不交付设备。所有序列最终都包含关闭和回调静默。

这是设计推演。模型没有运行 Granit 代码，也不覆盖永久未静默、真实并发、多个设备或平台唤醒。
实际验收见 013–016 及后续任务。

### 从调用方复核已完成项

| 编号 | 已有证据 | 公共使用侧仍需验证 |
|---|---|---|
| 000–001 | 基线、模块处置和复用边界 | 仅作设计输入，无可调用功能 |
| 002–003 | [独立消费者](../../tests/packaging/gpu/main.cpp)通过公开头调用 `compiled_backend()`、`runtime_version_matches()` | 只证明构建选择和版本匹配。运行时探测与创建设备见 013–016 |
| 004–006 | 内部提交契约、模拟完成及故障注入 | 019–025 验证完成和清理，040–048 由用户代码判断重试与业务结果 |
| 007 | 模拟设备故障与真实日志缓冲 | 015、022 验证用户在没有日志时仍能从公开结果判断创建失败或设备丢失 |
| 010–012 | 设备域、资源记录、内部 Owner 与借用 | 030–031 验证公开创建与移交，039–048 验证录制、重试、回读及实际寿命 |

以上接口范围只指 `granit::gpu`。下文的内部证据不能用来关闭最右列。

### 010–012 设备身份与资源保活验证

[资源测试](../../tests/unit/gpu/core/resource_test.cpp)覆盖[所有权与借用](../design/gpu/resource-ownership.md)的内部实现。

- 010 用两个设备域和同址重建验证跨域及旧代拒绝，资源类型由编译期区分。
- 011 检查创建中断、表项搬移、槽位复用和最后一次释放。Windows 另用拒绝分配的内存资源
  验证插入异常后的回收。Emscripten 默认关闭异常捕获，未执行该异常用例。
- 012 检查 Owner 移交、设备先销毁、旧引用失效，以及两条队列共用资源时的延迟释放。
  已录制命令在 Owner 析构后仍可提交，回调失败后等到确认使用结束才回收。

Windows Clang 共享和静态、Emscripten 静态（Node）的 granit.gpu.resource 均通过。
范围为单个 Caors Runtime 内的 CPU 表和模拟队列，未验证跨插件身份、并发关闭或原生销毁域。

### 007 诊断验证

[诊断测试](../../tests/unit/gpu/mock/diagnostics_test.cpp)用模拟设备和 Caors 的真实日志缓冲验证
[错误归属](../design/diagnostics-testing.md#实施摘要)。关闭接收、缓冲关闭或满载时，业务记录
仍保留失败原因和操作身份，确认安全后仅释放一次。设备销毁后可以读取已缓冲的错误。
Windows Clang 共享和静态、Emscripten 静态（Node）的 granit.gpu.diagnostics 各通过
3 个用例、79 条断言。模拟身份只用于 T1，真实设备身份与后端回调留给 M1 验证。

### 006 故障注入验证

[故障测试](../../tests/unit/gpu/mock/fault_test.cpp)在取得资源后、预留记录时、提交返回时及回调登记和交付时
注入失败。拒绝不占序号，接纳不明时停止受影响队列，回调失败只报告一次终态。
重复清理后按资源核对释放次数。Windows Clang 共享和静态、Emscripten 静态（Node）的
granit.gpu.fault 均通过。结果限于 T1，未覆盖真实驱动或多线程竞争。

### 005 模拟队列验证

[模拟后端](../../tests/unit/gpu/mock/mock_backend.h)只用于 T1 测试。测试线程显式交付事件，
[重放用例](../../tests/unit/gpu/mock/mock_backend_test.cpp)对照预期序列核对跨队列共享资源、
乱序完成、重复通知及设备丢失后的清理。Windows Clang 共享和静态、Emscripten 静态
（Node）的 granit.gpu.mock 均通过。没有运行真实 GPU 队列。

### 004 提交契约验证

[内部契约](../design/gpu/submission-retirement.md)按可证明的接纳范围移交资源。
[计数测试](../../tests/unit/gpu/core/submission_test.cpp)覆盖本地拒绝、未入队时的命令消费差异、
已接纳与接纳不明的保活，以及多次调用部分接纳。Windows Clang 共享和静态、
Emscripten 静态（Node）各通过 4 个用例、60 条断言。测试由 CPU 模拟后端返回值及
安全释放时点，真实队列的接纳证据、设备丢失与完成通知仍需后续验证。

### 003 运行库消费验证

Windows Clang 23.1.7 共享和静态、Emscripten 5.0.6 静态均使用 Release 和默认异常配置。
父工程、迁移安装、数学与错误语义测试通过。Web 使用 Node 执行测试，另以 Chrome 158
运行安装消费者。错误摘要、缺少运行库、构建模块版本不符、安装包链接模式冲突及左手系
GLM 配置分别被拒绝。未运行 Linux 和跨插件身份测试。复现入口见[构建指南](../guides/build.md)。

### 002 构建验证范围

[消费者检查](../../tests/packaging/check_gpu_core.cmake)覆盖独立配置、父工程接入、安装迁移、
后端不匹配、关闭后端、依赖缺失及 Web 共享库拒绝。Windows Clang 23.1.7 共享和静态、
Emscripten 5.0.6 静态配置通过。共享与 Web 使用固定源码，Windows 静态使用单独安装的
CaorsBuild。Web 消费者在 Node 25.1 和 Chrome 158 运行了编译后端查询。
Linux 尚未运行。这里不包含运行库接入、设备创建、GPU 完成或像素验收。
完整平台与分发验证仍由 211–213 负责。

## M2 无窗口绘制和计算 · GCR/GRO/GSR/GSH/GBP/GMT

### 048 无窗口验收

[独立消费者](../../tests/backends/common/lifecycle.cpp)只通过公共头和导出目标完成设备启动、
资源与管线创建、录制、提交、读回、内容比较和关闭。复现见[构建指南](../guides/build.md#验证无窗口设备)。
当前范围为单条命令独立提交、单颜色附件、静态第零组读入和基础传输。

| 任务 | 调用侧证据 |
|---|---|
| 030 Buffer | [请求与借用](../design/gpu/resource-api.md)。检查越界、用途、偏移、设备归属与失效身份。移动后可用原借用，重置后拒绝新增依赖。046 的颜色输入和 047 的计算缓冲区在提交前释放 Owner，仍能读回正确内容。 |
| 031 Texture View | 先拒绝非法层与 mip，再创建有效视图。释放原纹理后仍能用不同层的视图绘制、采样和回读。046 的第二次绘制验证前一次的实际写入。 |
| 032 Sampler | [采样器请求](../design/gpu/resource-api.md#采样器请求)覆盖过滤、寻址、比较创建与错误枚举。普通绑定拒绝比较采样器。释放采样器后仍通过绑定组读取颜色。 |
| 033 Shader Module | [目标代码](../design/rendering/shader.md#033-从目标代码请求模块)覆盖临时输入、目标不符、损坏的 SPIR-V、错误 WGSL、取消和入口匹配。 |
| 034–036 布局与绑定组 | [显式绑定](../design/gpu/binding-pipeline.md#显式绑定的调用路径)覆盖布局复用、独立身份、重复项、对齐、跨设备、显式接口、实际入口和组序。释放绑定组后仍能提交。 |
| 037–038 图形和计算管线 | [管线创建](../design/gpu/binding-pipeline.md#从入口创建管线)拒绝错误阶段、缺失入口、采样数、缺组及范围不足。核对工作组边界，提交前释放管线。 |
| 039–040 录制和提交 | [直接录制](../design/gpu/command-recording.md#039040-从录制到提交)覆盖原生双线程与浏览器独立录制器、反序提交、错误队列重试、消费后拒绝重提、完成观察和关闭归还。 |
| 041–043 通道与访问 | [通道检查](../design/gpu/command-recording.md#通道录制与提交检查)拒绝嵌套、错误通道、未结束录制和附件自采样。覆盖跨提交补写、范围合并、层隔离、候选回滚与先前接纳保留。 |
| 044–045 上传和回读 | [传输接口](../design/gpu/memory-transfer.md#基础上传与回读)验证临时输入、共享字节输入、异步映射、行填充剥离和设备关闭后 CPU 数据寿命。 |
| 046 离屏三角形 | 第 1 级 mip 的 32×16 图像。上传红色，先采样透明黑，核对三角形内部 (8,12) 红色及外部 (8,3)、(31,15) 透明黑。交换输入和附件后采样红色，核对 (8,12) 变绿。 |
| 047 无窗口计算 | 分两段上传 7、8、9、10。仅后半段有效时拒绝提交，前半段补齐后重试同一命令。按元素计算三倍加索引，逐项核对 21、25、29、33。 |

[可控后端](../../tests/unit/gpu/mock/lifecycle_test.cpp)补充拒绝、接纳不明、安全释放、前序失败、
映射失败和设备丢失。两个设备的默认队列分别验证归属和完成前缀。
[无帧推进](../../tests/backends/common/progress.cpp)覆盖放弃观察和通知延后。
048 按上述无窗口范围通过。Windows Clang 静态 8/8、共享 7/7，父工程及安装消费者
共四组启用 Vulkan 验证层，未见同步或接口错误。Emscripten 静态 7/7，另在 Chrome
单线程 WebGPU 完成十组消费者运行与三组进度运行。仅正常与缓冲区错误恢复路径核对实际内容。
未复现驱动真实丢失，Linux 运行仍由平台矩阵补验。当前不覆盖深度比较绘制、
多附件、细粒度同步、传输池或窗口呈现。

## M3 帧与呈现 · GFP/GWP

先核对 [M2 使用侧复审](../design/public-api.md#m2-使用侧复审)及
[呈现公共 API](../design/gpu/presentation-api.md)。055 须在录制和提交时校验取得资格，
沿用 [M2 的提交诊断](../design/public-api.md#m2-使用侧复审)区分拒绝原因和命令处置。

050–052 已接入[独立消费者](../../tests/backends/common/lifecycle.cpp)。
Windows 用 `lifecycle --live surfaces` 运行双窗口探测，浏览器用
[`lifecycle.html?surfaces`](../../tests/backends/common/lifecycle.html) 验证双 Canvas、
不兼容的第二目标和同名替换。两端都要核对默认与显式选择、局部关闭后继续离屏工作、
排空后宿主仍持有窗口。[可控后端](../../tests/unit/gpu/mock/lifecycle_test.cpp)覆盖跨实例和
选择过程中关闭。Linux XCB 与 Wayland 实机验收待补。053 复用双目标入口检查实际配置、零宽暂停、
恢复与关闭。另以可控后端验证重配失败后不暴露旧配置。双目标用例还按 BGRA8 离屏绘制、
采样并核对字节顺序。这些检查不计入取得和呈现验收。

054–057 的独立消费者在窗口上检查旧命令拒绝、提交后取消、错误完成点、连续呈现、
重配后重新取得以及末次绘制后直接关闭。浏览器另测跨事件资格失效，复制实际画布核对三角形内部与外部像素。
可控后端检查跨目标混用、重复提交、暂忙后重试和未提交命令阻止排空。
[Vulkan 退休测试](../../tests/backends/vulkan/retirement.cpp)用可控分派表驱动生产代码，
覆盖 KHR 与 EXT 归还、重复取得、逐图像呈现 Fence、末帧排空、目标失效与等待故障。
[生命周期测试](../../tests/unit/gpu/mock/lifecycle_test.cpp)验证退休尚未结束时，设备丢失立即
通知设备和实例，其他使用继续阻止释放。复现命令见[构建指南](../guides/build.md#验证无窗口设备)。
本机 Intel UHD Graphics 630 未报告交换链 maintenance1，Windows 实机只覆盖基础路径。
[设备选择测试](../../tests/backends/vulkan/retirement.cpp)用可控分派表执行生产代码的
设备扩展枚举、特性查询、逻辑设备创建参数组装和取消归还。枚举 KHR、EXT 两种表面支持、
两种设备扩展和特性位的 32 种组合，逐组检查缺少基础交换链时拒绝、同族配对、KHR 优先、
特性未开启时只启用基础交换链，以及归还所调用的实际分派入口。表面支持由测试输入给出，
未经过真实实例扩展协商。Windows Intel UHD 630 上单独打开[退休日志](../guides/ci.md#桌面安装消费者)，
双窗查看器报告三次呈现队列空闲，关闭日志重建后双窗仍通过。

058–059 已接入[帧上下文和租约](../design/gpu/presentation-api.md#058059-帧上下文与租约)。
独立消费者用同一租约创建两个录制器，回收后再用该槽绘制窗口。
可控后端覆盖双窗口快慢提交、未提交命令、延迟映射、队列容量不足后的重试、
局部关闭和设备丢失。按 GFP29 另测两个视图共享一个槽，结束租约后保留第三个未提交的 CPU 录制器。
分别先归还录制器、先结束慢提交，确认另一方仍可阻止复用。两者解除后复用同一槽，
检查代次已改变。Windows Clang Debug 单元测试 8 项通过。此处只验证录制器借用，
不涉及独立的帧临时缓冲区接口。

060–062 的[复现入口](../guides/build.md#验证无窗口设备)覆盖 Windows 原生窗口、可选 SDL3
窗口和浏览器双 Canvas。两个交换链共用设备，左侧呈现后用零尺寸暂停，右侧仍可呈现。
左侧关闭排空后由宿主销毁原生窗口，右侧继续重配、绘制并直接退出。Web 另测替换左侧
Canvas 后拒绝旧引用。SDL3 消费者检查实例未声明来源时创建失败，换用正确实例后可复用窗口。
可控后端延迟左侧退休，按轮核对推进次数，分别在提交前后恢复右侧操作，提交与呈现各一次。

### 063 跨平台呈现与关闭

按[验证矩阵](../design/diagnostics-testing.md)复核本节的独立宿主、双目标、分路径退休、
CPU 录制借用和停止普通帧后的排空。Windows 原生 Vulkan 基础路径见上文。
[Linux 桌面作业](https://github.com/synchronized/granit/actions/runs/49843498881) 的
`33f0387c` 使用 Lavapipe，核心 10 项、查看器 5 项、ImGui 消费者 3 项通过。
按[退休日志](../guides/ci.md#桌面安装消费者)，Wayland 记录 1 次 EXT 图像归还和
4 次呈现 Fence 完成，XCB 分别为 2 次和 8 次。两者均通过末帧后直接关闭。
这些次数是本次观察值，不能作为驱动选择图像数量的固定要求。

Chrome WebGPU 使用 Emscripten Release 父工程消费者的
[`lifecycle.html?surfaces`](../../tests/backends/common/lifecycle.html)。
真实队列完成后测试页保留通知，库暂停推进，独立定时器报告 `window-host-event`。
恢复推进后确认右侧交换链未提前排空，再交付通知，依次得到 `surface-pair-ok`
与 `gpu-live-ok`。页面还验证末帧 Canvas 像素，并拒绝同队列追加提交。

063 的上述路径通过。EXT 使用实际软件驱动，KHR 归还和等待错误另由可控分派验证。
未在硬件驱动上验证增强路径。设备丢失仅有注入证据，未复现真实硬件故障。

## M4 传输、着色器和管线服务 · GMT/GBP/GSH/GSL/GDT

070–072 已接入[内存意图、预算与上传暂存池](../design/gpu/transfer-api.md)。
[独立消费者](../../tests/backends/common/lifecycle.cpp)检查偏好与硬要求、跨设备查询、
独立大块上传后立即覆盖源、读回末尾字节、零预算下普通提交和在途统计。
[可控测试](../../tests/unit/gpu/mock/lifecycle_test.cpp)覆盖共享资源去重、乱序归还、空闲切片复用、
整页释放和预算拒绝。

073–075 已接入[批量上传、纹理布局和映射租约](../design/gpu/transfer-api.md)。
独立消费者在第 1 层第 1 级上传带填充的 3×2 纹理，覆盖右下角并逐字节回读。
Vulkan 另测映射写入、GPU 复制、冲突拒绝与映射读取。WebGPU 验证硬要求失败和复制路径。
可控测试覆盖取消、放弃写、刷新失败、设备丢失和关闭等待。直接映射目前仅有 Vulkan 实现。

076–078 已接入[异步回读与流式接纳](../design/gpu/transfer-api.md#076078-回读接纳和多级上传)。
[可控测试](../../tests/unit/gpu/mock/lifecycle_test.cpp)在映射期间放弃回读、单独保留提交观察者，
并用 1、2、4 个提交槽反复验证容量拒绝、乱序回收和普通提交。
[独立消费者](../../tests/backends/common/lifecycle.cpp)使用 6×4、3×2、1×1 三级纹理，
核对边缘覆盖、跨层未初始化读取、提交重试及设备排空后的字节。
首版只支持未压缩颜色格式，多次局部写不能替代首次完整初始化。

079–080 已接入[等价布局与独立所有权](../design/gpu/binding-pipeline.md#等价布局与独立所有权)。
[设备内索引](../../src/gpu/pipeline/pipeline_cache.h)使用 Caors 哈希表，按规范化内容查找弱引用。
[可控测试](../../tests/unit/gpu/mock/lifecycle_test.cpp)强制哈希碰撞，逐字段核对组布局和组序，
并覆盖在途取消、失败重建、跨设备隔离和清理。
[独立消费者](../../tests/backends/common/lifecycle.cpp)用两份顺序不同的等价描述分别创建绑定组和
管线布局，释放布局所有者后继续绘制并回读。

081 已接入[动态偏移与小常量](../design/gpu/binding-pipeline.md#动态偏移与小常量)。
绘制和分派按设备对齐与实际绑定范围校验偏移。独立消费者用同一组切换两份颜色常量，
补写缺失区间后重试，并回读非零偏移的 Storage 计算结果。

082–083 已接入[设备内管线复用与在途合并](../design/gpu/binding-pipeline.md#同一设备的管线请求)。
可控测试统计后端创建次数，覆盖代码碰撞、独立取消、失败重试和关闭排空。
独立消费者分别释放重复请求得到的计算和图形管线，继续用另一份身份分派、绘制和回读。

084–085 已接入[驱动缓存与预热](../design/gpu/binding-pipeline.md#驱动缓存与预热)。
[Vulkan 快照](../../src/gpu/backends/vulkan/driver_cache.cpp)核对封装、设备、驱动与负载，
无显式缓存的后端保留普通创建。预热沿用管线请求与独立所有者，按设备限制未交付项。
可控测试覆盖额度、取消与失败重试，独立消费者分别释放和持有预热结果。

086–087 已接入[离线制品与模块复用](../design/rendering/shader.md#086087-离线制品与模块复用)。
[公共入口](../../include/granit/gpu/shader_library.h)支持无设备加载、按目标查找和独立反射。
可控测试覆盖输入释放、非法布局、候选失败、设备隔离与模块复用。独立消费者以固定
反射样本检查布局并执行计算回读。同源编译验证见下文。

088–090 已接入[宿主编译与定义](../design/rendering/shader.md#宿主编译与定义)。
[测试](../../tests/shader_tools/host.cpp)验证 Include 依赖、定位诊断与定义引用。
[双目标复验](../../tests/shader_tools/portable.py)重新生成制品、比对物理接口及交付样例，
独立消费者运行同源绘制、无绑定计算与运行时 Storage 数组分派，回读核对有效范围和边界。

### 094 便携路径复验

运行库与工具基线为 `096fd2e1`。按[宿主工具指南](../guides/build.md#宿主着色器工具)
使用 Windows Clang Debug、Caors 0.15.0、锁定工具包 v20260720.160313。
宿主源码构建、安装工具读取迁移后的 Windows SDK、安装工具读取 Web SDK 三组均通过
`granit.shader.host` 和 `granit.shader.portable`。显式给出缺失的输入目录时编译失败。
比较对象为同源 HLSL 生成的 SPIR-V、WGSL、反射布局和 `examples/common/portable.h`。
运行时消费者使用与生成结果逐字节相符的样例，未验证任意外部资产包的热加载。

- [可控测试](../../tests/unit/gpu/mock/lifecycle_test.cpp)覆盖暂存页整体计费、切片复用与整页释放、
  容量不足时的普通提交、取消回读、布局及管线键碰撞、预热和重试。
- [安装消费者](../../tests/backends/common/lifecycle.cpp)核对多级纹理、非零偏移绑定、实际回读，
  等待在途计数归零后检查暂存页仍可复用、回读分配已释放。Windows Vulkan 通过驱动缓存
  导出与跨设备检查。WebGPU 报告无驱动缓存，普通创建和绘制继续通过。
- Emscripten 5.0.6 Release 静态安装消费者在 Node 通过 3 项基础测试。
  Chrome 158.0.8127.108 另以 WebGPU 运行基础、双 Canvas、缓冲区错误、启动退出及两种
  丢失注入顺序，六组均到达 `gpu-live-ok`。双 Canvas 检查窗口三角形像素，
  丢失由测试页注入。运行方法见[设备验证](../guides/build.md#验证无窗口设备)。

此结论限于 070–090 的当前便携范围。直接映射仅在 Vulkan 验证，WebGPU 走复制路径。
091–093 仍为可选。Linux 和最终交付候选版本另由 211–213 核对。

## M5 渲染图 · GRG

100–102 已接入[图定义、逻辑版本与导入预检](../design/rendering/render-graph.md#100102-从导入资源开始)。
[定义测试](../../tests/unit/render_graph/definition_test.cpp)覆盖旧读、冲突写、跨图和失败后修正。
[独立消费者](../../tests/backends/common/lifecycle.cpp)用真实资源检查槽位重绑、别名、描述和失效。
预检检查资源身份与描述，实际内容和录制寿命见下方执行验证。

103–110 已接入[临时资源与计划](../design/rendering/render-graph.md#103110-临时资源与计划)。
[编译测试](../../tests/unit/render_graph/compile_test.cpp)检查版本、范围、循环、稳定顺序、裁剪、
寿命和回调所有权。独立消费者从安装包及父工程调用计划检查和录制校验。

111–118 的[执行与复用](../design/rendering/render-graph.md#111117-执行与复用)覆盖串行单队列路径。
[独立消费者](../../tests/regression/rendering/graph_case.h)在 Vulkan 与浏览器上检查未初始化拒绝、
补写重试、重绑回读、过期引用、单级单层附件和禁止重放。
[可控测试](../../tests/unit/gpu/mock/lifecycle_test.cpp)验证设备预算不足时释放部分分配、
在途不复用及退休后复用。094 同批桌面与浏览器安装消费者均观察到 `graph-execution-ok`、
`geometry-retained-ok`、`material-publication-ok` 和 `forward-pixels-ok`。
绘制覆盖标准场景及后处理。118 的模拟测试让同一计划先接纳一批，再返回接纳不明。
第二批不能重放，观察点仍指向第一批。关闭时分别提供安全证据，确认两批资源独立释放，
最终保留接纳不明故障。此项只验证故障处理，未在真实驱动制造接纳不明。
直接呈现的图输出目前只在 Windows 的 Viewer 验证。

### 115 与 118 图诊断复验

[编译测试](../../tests/unit/render_graph/compile_test.cpp)覆盖七种保留和裁剪原因。
[模拟测试](../../tests/unit/gpu/mock/lifecycle_test.cpp)对照跟踪开关，两组 GPU backing
均从 64 字节回落到零。另覆盖图预算不足、设备分配拒绝、在途与退休后复用、
跨设备重试和接纳不明。完成失败后原设备拒绝新工作，切换设备后重新分配，
诊断保留前批失败原因。故障由模拟后端注入。

[安装消费者](../../tests/regression/rendering/graph_case.h)在 Windows Vulkan 与 Chrome WebGPU
检查导入重绑、预算拒绝、放弃和复用，输出 `graph-decisions-ok`。
同一清除计划分别关闭、开启跟踪，4 × 2 纹理回读均为 32 个零字节。
此处只核对声明资源与 GPU 占用，未测量诊断数组的 CPU 内存开销。

## M6 材质、几何与保留场景 · GSC/GMS/GRP

120–122 已接入[几何与网格](../design/rendering/render-scene.md#120122-几何与网格)。
[可控测试](../../tests/unit/gpu/mock/lifecycle_test.cpp)核对属性、流、索引范围和共享资源寿命。
[独立消费者](../../tests/backends/common/lifecycle.cpp)释放网格后提交录制好的命令并回读索引。
顶点与索引的实际消费见[场景网格绘制](../design/rendering/render-pipeline.md#场景网格绘制)。

123–130 已接入[材质定义与发布](../design/rendering/material.md#123126-从参数到-uniform)。
[打包与迁移](../../tests/unit/rendering/material_test.cpp)核对稳定编号、布局和覆盖策略。
[独立消费者](../../tests/regression/rendering/material_case.h)验证同源 Shader 的新旧绑定与像素回读。
材质入口可用于程序化三角形，标准场景路径按几何布局准备图形管线。

131–138 已接入[场景增量、快照与视图](../design/rendering/render-scene.md#131138-增量快照与可见性)。
[场景测试](../../tests/unit/rendering/scene_test.cpp)覆盖身份失效、强保证、替换、背压和边界裁剪。
[独立消费者](../../tests/regression/rendering/material_case.h)在场景销毁后保留网格和材质版本，
验证缺级需求与驻留回退，并从快照读取绑定进行像素验证。

139–141 已接入[绘制包、排序与实例数据](../design/rendering/render-scene.md#139141-绘制包排序与实例数据)。
独立消费者验证跨设备拒绝、稳定排序、顺序边界、分批上限和矩阵字节布局。
标准不透明路径消费相同的批次，并为每个实例追加世界到裁剪变换后的矩阵。

142–146 已接入[组合管线与历史](../design/rendering/render-pipeline.md#142146-使用侧契约)。
[独立消费者](../../tests/regression/rendering/graph_case.h)通过两个特性传递逻辑版本，执行清除与回读。
[可控测试](../../tests/unit/gpu/mock/lifecycle_test.cpp)覆盖独立实例、历史发布、失效和保活。
历史输出与提交的对应关系由宿主保证，当前不自动从图导出纹理。

147 已接入[视图反馈](../design/integration/streaming.md#147-视图反馈)，按来源验证场景和版本。
接收端对局部更新检测缺号，关闭消息独立撤销来源。跨视图需求聚合由宿主负责。

148 的[综合消费者](../../tests/regression/rendering/material_case.h)让远近两个视图消费同一旧快照，
检查已驻留与未驻留的期望级别，撤销远视图后用近视图的材质验证新旧像素。
[场景测试](../../tests/unit/rendering/scene_test.cpp)验证慢视图先关闭可解除发布背压，
快视图先关闭也只释放自己的版本。场景换代并销毁后，慢视图仍可将旧快照交给新视图读取。
清除与回读另测，网格经图提交的实测范围见 M7。

## M7 标准渲染与示例 · GRP/GMS/GSC

150–151 已接入[标准颜色材质](../design/rendering/material.md#150-标准材质与自定义-slang)
和[独立无光照特性](../design/rendering/render-pipeline.md#151-独立无光照输出)。
[宿主](../../tests/shader_tools/host.cpp)校验[默认](../../include/granit/standard/slang/unlit.slang)
与[自定义](../../tests/shader_tools/custom.slang)入口的双目标布局。
[独立消费者](../../tests/regression/rendering/unlit_case.h)复用同一组参数，组合绘制与回读并核对像素。
无光照配置使用程序化三角形和只读常量。

152 已接入[独立的深度附件](../design/gpu/binding-pipeline.md#152-深度附件)
及[不透明双输出](../design/rendering/render-pipeline.md#152-不透明颜色与深度)。
[可控测试](../../tests/unit/gpu/mock/lifecycle_test.cpp)核对跨设备、尺寸、保留前初始化与管线缓存。
[独立消费者](../../tests/regression/rendering/unlit_case.h)交换远近物体的绘制次序和材质，
验证近处颜色遮挡远处颜色。目前按绘制项分别开启通道，后续项保留前一项的颜色和深度。
程序化入口与网格入口共用此绘制路径。

153–156 已接入[米制世界、光源打包和直接光照](../design/rendering/render-pipeline.md#153156-米制世界与直接光照)。
[打包测试](../../tests/unit/standard/lighting/lighting_test.cpp)核对容量、单位、方向和非法参数。
[自定义 HLSL 入口](../../tests/shader_tools/lit.slang)调用安装的光照函数，
[独立消费者](../../tests/regression/rendering/unlit_case.h)在固定着色点验证方向光、点光、聚光、
多光源、无光照自发光和金属响应。验证使用线性 UNORM 目标，这些直接光照用例未覆盖 IBL 或 HDR。

[场景网格绘制](../design/rendering/render-pipeline.md#场景网格绘制)使用[顶点流与实例](../design/gpu/binding-pipeline.md#顶点流索引与实例)。
独立消费者在释放场景后分别提交非索引、16 位及 32 位索引网格，核对两个实例与间隙的像素。
[可控测试](../../tests/unit/gpu/mock/lifecycle_test.cpp)覆盖布局缓存、错误范围、跨设备和提交前初始化。

157–158 接入[标准阴影入口](../design/rendering/render-pipeline.md#标准阴影入口)。
[视图测试](../../tests/unit/standard/shadow/shadow_test.cpp)覆盖自动分级、稳定性、光源裁剪和非法投影。
[独立消费者](../../tests/regression/rendering/unlit_case.h)用画面外遮挡物验证方向光与聚光阴影、
部分覆盖的过滤边缘、未遮挡区域和自发光，以及重复准备、分辨率改变和主动失效。
阴影与不透明接收、回读共用一个主图。未命中时逐级验证到接收 Pass 的数据依赖，
成功复用时仅保留接收与回读。投影物及接收物的实例上传仍在准备阶段提交。
当前一次接收一个投影光源，使用不透明网格、固定深度偏移和分级独立贴图。
没有遮挡材质的透明度测试、级联间渐变或多光源图集。

159–161 的[环境光与天空](../design/rendering/render-pipeline.md#159161-环境光与天空)接受解码后的
线性立方体。[离线测试](../../tests/unit/standard/environment/environment_test.cpp)核验标定、制品加载与非法输入。
[消费者](../../tests/regression/rendering/unlit_case.h)从离线制品异步上传，在同一图内组合天空、直接光、
IBL 与可选的级联阴影，回读核对倍率、旋转及遮蔽。这些环境用例使用线性 UNORM，
超过 1 的值会截断。

162 的[标准材质透明绘制](../design/rendering/render-pipeline.md#162-标准材质透明绘制)
按冻结的材质模式选择[混合管线](../design/gpu/binding-pipeline.md#颜色混合)。
[像素用例](../../tests/regression/rendering/unlit_case.h)交换半透明物体顺序，检查不同深度和相同深度、
裁剪常量、背景透明度和实心遮挡。仅处理标准网格的常量 Alpha，不包含透明纹理或相交面排序。

163 的[线性 HDR 目标](../design/rendering/render-pipeline.md#163-线性-hdr-目标)
支持 RGBA16Float 离屏绘制和传输。[消费者](../../tests/regression/rendering/unlit_case.h)
检查前向光照红通道约 3.104、蓝色自发光及 Alpha，并逐字节核对非紧密源行上传与紧密回读。
窗口仍按表面能力选择格式，曝光与色调映射单独验收。

164–166 的[手动曝光与映射](../design/rendering/render-pipeline.md#164165-手动曝光与离屏输出)
和[可选 FXAA 与编码](../design/rendering/render-pipeline.md#166-可选抗锯齿与输出编码)
通过 [post.h](../../include/granit/standard/post/post.h) 独立准备，使用[全屏采样](../design/rendering/render-graph.md#全屏采样)
连接实际颜色版本。[消费者](../../tests/regression/rendering/unlit_case.h)复用映射管线调整曝光，
验证预乘、透明黑、边缘覆盖率、单次 sRGB 编码、预算不足和输入缺失。当前为离屏输出，
未覆盖窗口的显示色彩管理。

167 的 [Canvas](../../include/granit/standard/canvas/canvas.h) 按[逻辑视口](../design/rendering/render-pipeline.md#167-canvas-逻辑视口)
独立绘制或叠加到颜色版本，无需 Scene。[列表测试](../../tests/unit/standard/canvas/canvas_test.cpp)
检查索引、颜色、裁剪和有序合批，[消费者](../../tests/regression/rendering/unlit_case.h)回读
1、1.25、2 倍目标，检查纹理混色、裁剪恢复、空层与连续叠加。当前只接受图外纹理。

168 的 [Text](../../include/granit/standard/text/text.h) 接收[已定位字形](../design/rendering/render-pipeline.md#168-text-与不可变字形)，
按批发布不可变内容。设备[故障用例](../../tests/unit/gpu/mock/lifecycle_test.cpp)覆盖冲突、缺字、
预算拒绝、放弃请求和传输失败。[消费者](../../tests/regression/rendering/unlit_case.h)回读跨页字形、
裁剪与覆盖率，换键后释放图集再绘旧图层。当前按变化页整页上传，不包含字体排版后端。

169 的[屏幕图元](../../include/granit/standard/debug/debug_draw.h)支持限量批量追加、清空复用和
按顺序转换至 Canvas。[列表测试](../../tests/unit/standard/canvas/canvas_test.cpp)覆盖拒绝和退化路径，
[消费者](../../tests/regression/rendering/unlit_case.h)回读线段、三角形与裁剪。[世界空间绘制](../design/rendering/render-pipeline.md#世界空间调试绘制)
在色调映射后叠加。两档曝光下对照半透明与实体遮挡、始终可见三角形、跨近面线段与像素宽度。

170 的[单点拾取](../../include/granit/standard/picking/picking.h)使用[独立的 1×1 图](../design/rendering/render-pipeline.md#170-单点对象拾取)，
跳过半透明和未通过遮罩测试的表面。[消费者](../../tests/regression/rendering/unlit_case.h)覆盖
双视图交错、跨字节编号、近远遮挡、多图元、背景、删除复用与放弃请求。
[模拟设备](../../tests/unit/gpu/mock/lifecycle_test.cpp)验证损坏编号、回读失败及提交后更换基线。
当前支持标准静态网格，未提供自定义变形或框选。

171 的[可选 ImGui 适配器](../design/integration/window-platform.md#171-imgui-渲染适配)
将宿主绘制转换为 Canvas 图层，负责内部纹理副本。
[独立消费者](../../tests/packaging/imgui/CMakeLists.txt)验证错误路径、真实字体图集、
业务图片借用、版本替换以及销毁后的图层重放。局部更新目前按整图上传。

172 的[标准 Forward PBR 配方](../design/rendering/render-pipeline.md#172-标准-forward-pbr-配方)
复用管线定义和场景的阴影特性，公开 HDR、深度和后处理输出键。
[安装消费者](../../tests/regression/rendering/unlit_case.h)覆盖两级阴影、IBL、天空和色调映射组合，
另验透明混合、调试叠加、FXAA 与显式编码。

173 的[桌面示例](../../examples/model_viewer/README.md#从根工程运行)通过安装接口加载静态 glTF，
使用 Forward、阴影、环境和 ImGui，验证相机交互后的离屏输出。交互模式可直接呈现，离屏回读保留用于像素测试。
跨平台窗口结果见 [063](#063-跨平台呈现与关闭) 和 [Linux 桌面复验](#linux-桌面复验)。

### 174 标准效果与窗口组合

Windows Clang 共享 Release 根工程 10 项通过。使用该次迁移后的安装前缀离线构建
[ImGui 消费者](../../tests/packaging/imgui/CMakeLists.txt)，契约、离屏和双窗口共 3 项通过。
`imgui.live.surfaces` 在同一进程内完成双窗口生命周期、ImGui 离屏回读、材质发布、
整图比较与 Forward 像素检查，随后完成窗口绘制及关闭。另跑 `imgui_live --live startup`
得到 `startup-drained` 和 `gpu-live-ok`。以上窗口使用基础交换链。

Debug 查看器另跑模型、相机、离屏、取消和双窗呈现，得到 `viewer-pixels-ok`
与 `viewer-dual-present-ok`。各效果的拒绝路径仍按本节分项记录。上述结果没有证明
ImGui 在交换链上的逐像素输出。Linux 后续已复验独立查看器和 ImGui 消费者。

按[组合矩阵](../design/diagnostics-testing.md)补验等待与失败路径。

- Windows Clang Debug 的 [Mock 生命周期测试](../../tests/unit/gpu/mock/lifecycle_test.cpp)
  中，同键双请求只创建一次，撤回一个后另一个仍能交付。单采样基线拒绝四采样请求，
  后端创建次数不变。用 BGRA8 与 RGBA8 验证两个合法键独立延迟和交付，最后排空。
  这覆盖异格式等待，未验证多采样管线创建。
- [标准绘制消费者](../../tests/regression/rendering/unlit_case.h)第 0 轮注入等待中的可选绘制，
  核对跳过索引和原因，主视图继续绘制和回读。第 1 轮使用不兼容格式，可选 Unlit
  被跳过，必需回读因缺少输入拒绝构帧。修正格式后用原帧号重试，未跳过任何特性。
- Windows Debug 单元测试 8 项、Windows Vulkan 共享安装包 ImGui 消费者 3 项通过。
  Chrome WebGPU 另以 Emscripten Release 父工程运行双 Canvas，得到
  `image-regression-ok`、`forward-pixels-ok`、`surface-pair-ok` 和 `gpu-live-ok`。

## M8 独立消费者 · GSI/GSC/GRP

180–183 按[独立构建步骤](../guides/build.md)复验。Windows 宿主使用安装的 ShaderTools
和 Web SDK 的标准 HLSL 生成 `assets/portable.h`，与仓库基准逐字节相同。
显式指定不存在的制品时配置失败。Windows Clang Debug 共享安装消费者 6 项通过，
Web 静态安装消费者在 Node 通过 3 项，Chrome 另跑 6 组 WebGPU 场景。
[图消费者](../../tests/regression/rendering/graph_case.h)核对特性组合、可选跳过、必需输入缺失与回读。
[场景消费者](../../tests/regression/rendering/material_case.h)删除对象并销毁场景后仍从旧版本取得材质，
两端均观察到 `graph-execution-ok`、`material-publication-ok` 和 `forward-pixels-ok`。
此处验证编译期嵌入制品，不涉及 Gneiss 资源包格式。

184 在同一[安装消费者](../../tests/regression/rendering/material_case.h)中检查以下情况。

- 先上传 mip 2、3、0，观察完成后用 2–3 绘制。0–3 缺少第 1 级时提交被拒，
  采样范围覆盖写附件时录制被拒。补齐第 1 级后重提原命令，检查两个重叠只读范围。
  换版后提交旧命令与新命令，分别核对采样结果。这里只验证隐式采样所选基级，
  未直接读取着色器内的视图尺寸。
- 网格只驻留 LOD 1、3。期望 2 时实际选 3。关闭请求 0 的调试视图后拒绝迟到消息，
  游戏视图继续提交期望 2 的局部反馈。场景更新后拒绝旧版本。
- 第二设备资源预算 1 MiB。仅保留旧纹理的单级视图仍占完整分配，再申请同规格纹理被拒。
  改用较小纹理时，Windows Vulkan 的资源计费增量为 614400 + 65536 字节，
  Chrome WebGPU 为 537600 + 65536 字节。释放旧视图后只剩新分配，最后回到基线。
  这些数值来自 `resources.backing`，不代表驱动实际显存占用，也不作为跨设备常量。

185 汇总 180–184，复用 `83e0da68` 的宿主制品生成与缺文件检查。
GPU 改动后重新构建两端 SDK 和独立消费者，正常绘制场景均输出
`streaming-budget-ok` 与 `streaming-mips-lod-ok`。资产选择策略、设备重建后的资产恢复
以及真实 Gneiss 工程接入仍由宿主负责。

## M9 诊断、分发与最终验收 · GDT/GAC

200–201 的[使用契约](../design/diagnostics-testing.md#200201-资源与保活路径)采用调用方数组。
[模拟测试](../../tests/unit/gpu/mock/lifecycle_test.cpp)验证零容量、截断、槽位复用、异设备拒绝、
多个身份共享同一底层记录，以及绑定组到视图和父纹理的保活路径。
提交先成功、后安全退休时仍能查到命令使用的纹理。诊断副本跨设备关闭可读，
持有副本期间资源预算归零。范围限于指定根的依赖，不包含全设备枚举。
Windows Clang Debug 共享和静态构建均通过安装与父工程消费检查。Chrome WebGPU
使用 Emscripten Release 静态安装包。三种配置均在索引上传与回读间检查实际保活记录。

202–203 的分层证据如下。标准效果组合见 [174](#174-标准效果与窗口组合)。

| 层次 | 本次核对 | 证据边界 |
|---|---|---|
| CPU | [资源表](../../tests/unit/gpu/core/resource_test.cpp)与[提交契约](../../tests/unit/gpu/core/submission_test.cpp) | 身份、代次和提交保活，不依赖驱动 |
| 模拟 | [故障注入](../../tests/unit/gpu/mock/fault_test.cpp)、[日志失败](../../tests/unit/gpu/mock/diagnostics_test.cpp)与生命周期测试 | 接纳不明后发生设备丢失，首错不变，另记丢失，安全与回调分别排空 |
| Windows Vulkan | [安装消费者](../../tests/backends/common/lifecycle.cpp)实际上传和回读索引 | 模型释放后公开身份失效，命令和在途提交仍指向同一记录。未强制触发驱动丢失 |
| WebGPU | Chrome 的常规、双 Canvas 和缓冲区拒绝场景均输出 `resource-inspection-ok` | 两种丢失顺序使用注入。Node 只验证非浏览器入口 |

### 203 无日志故障报告

以 `c29e37a4` 加本轮[快照报告](../design/diagnostics-testing.md#203-从关闭快照生成故障报告)
改动，Windows Clang Release 共享配置的故障、诊断及生命周期测试共 84 例、7514 条断言。
[生产状态机与模拟后端](../../tests/unit/gpu/mock/lifecycle_test.cpp)不安装日志接收器。
分别先请求关闭或先报告完成失败，随后丢失设备。空缓冲区、差一个字节、恰好容纳、
旧快照重读均按契约返回。接纳不明分支也保留首错，设备丢失后仍等待安全和回调证据，
仅退休一次，其他设备继续接纳。日志禁用、关闭和满载另由模拟队列验证。

- Windows Vulkan 共享 CTest 10/10。静态 Tracy Detailed 配置首次通过 10 项，
  定向构建漏建 `granit_vulkan_retirement`，补建并重跑该项通过。两者均验证安装消费。
- Emscripten Release CTest 9/9。Chrome WebGPU 在 `close-first` 与 `poll-first` 下
  分别运行安装消费者和在途程序。
  前者输出 `fault-report-ok`，后者等待释放通知后输出 `retired-and-drained`，
  四次均输出 `gpu-live-ok`。注入使用测试页 Promise，未触发真实驱动丢失。

### 204 命令调试标记

[命令标记契约](../design/diagnostics-testing.md#204-命令调试标记)通过
[模拟录制器](../../tests/unit/gpu/mock/lifecycle_test.cpp)检查标签长度、非法 UTF-8、非终止子串、
通道切换、失败和消耗后的拒绝，以及仅含标记不能完成录制。
[安装消费者](../../tests/backends/common/lifecycle.cpp)使用 Caors 0.16.0，在通道外、绘制前、
派发前分别插入 `prepare`、`draw`、`dispatch`。

- Windows Clang Debug 共享与静态安装消费者运行 `lifecycle.exe --live` 均输出
  `gpu-live-ok`。共享配置分别启用 Vulkan API Dump 和验证层。前者在
  `vkCmdInsertDebugUtilsLabelEXT` 中记录到三个标签，后者未报告验证错误。
- Emscripten Release 静态安装消费者在 Chrome 运行。临时包装三种 WebGPU 编码器的
  `insertDebugMarker` 并转调原方法，分别观察到对应标签、`forward-pixels-ok` 和 `gpu-live-ok`。
- 未在缺少调试扩展的 Vulkan 驱动上实测降级，未验证外部工具的帧捕获或显示。

### 205 整幅图像回归

使用 Caors 0.16.0 和 [204 的 SDK](#204-命令调试标记)（`a2595200`）重编
[安装消费者](../../tests/regression/rendering/unlit_case.h)。建立基准时比对直接光、方向光阴影、
环境光、透明混合和色调映射五轮 RGBA8 原始回读，Windows Vulkan 与 Chrome WebGPU
逐字节一致。按三角形轮廓、遮挡关系与 3×3 采样可见数核对阴影边缘，保留原采样点断言。

按[整图比较规则](../guides/ci.md#整幅图像回归)复跑 Windows Clang Debug 共享库和
Emscripten Release 静态库，两端均输出 `image-regression-ok` 和 `gpu-live-ok`。
阴影缓存复用帧再次参与比较。两端 unit 分别通过 8 项与 7 项，
[比较器测试](../../tests/unit/standard/image_regression_test.cpp)覆盖容差边界、单像素超差、
Alpha 偏差、透明背景残色和阴影边缘缺失。

五个固定离屏场景仅覆盖部分标准效果。Linux Vulkan 后续结果见[桌面复验](#linux-桌面复验)。

### 206 离屏压力与满载关闭

使用 Caors 0.16.0 和 `a2595200` 的 SDK 重编[消费者](../../tests/backends/common/lifecycle.cpp)，
按[压力测试规则](../guides/ci.md#离屏压力测试)验证。每批八个提交槽满后第九条可重试，
全量回读检查通过，三类记账均回零后才进入下一批。最后另提交八条，放弃观察者并关闭。

| 配置 | 结果 |
|---|---|
| Windows Clang Debug Vulkan 动态安装与父工程、静态安装 | 每种配置的五项生命周期测试均通过，含 256 批压力、双窗口与启动退出 |
| Windows Clang Debug Vulkan 静态安装，开启验证层 | 4096 批、36864 次回读后满载关闭，无验证错误 |
| Chrome WebGPU，Emscripten Release 静态安装 | 256 批、2304 次回读后满载关闭，另跑常规场景通过 |

各配置输出 `stress-close in-flight=8`、`stress-drained` 和 `gpu-live-ok`。
资源和回读底层字节的采样峰值分别为 4096、73728。测量限于小纹理离屏清屏与回读，
无法推断驱动物理显存、进程内存或完整场景长期驻留。未跑 Linux Vulkan 或浏览器长测。

### 207–210 原生模块基准

基于 `e02c04a9` 的 Windows x64 Clang 23.1.7 Release 共享安装包、Caors 0.16.0、
Vulkan 离屏设备，按[原生模块基准](../guides/ci.md#原生模块基准)运行。
下表为一次独立串行运行的宿主耗时，单位微秒。

| 计时区间 | P50 | P95 |
|---|---:|---:|
| 207 图编译 | 8.3 | 8.5 |
| 图准备与录制 | 236.0 | 284.6 |
| 图提交调用 | 20.4 | 22.5 |
| 图提交到回读可用 | 636.0 | 831.4 |
| 208 材质准备调用 | 47.0 | 56.4 |
| 准备到就绪 | 594.8 | 769.6 |
| 材质发布 | 28.9 | 40.5 |
| 管线请求到就绪 | 75.4 | 79.5 |
| 209 场景更新 | 146.4 | 168.7 |
| 快照发布 | 95.0 | 108.6 |
| 视图消费 | 43.7 | 56.9 |
| 快照持有至释放前 | 43.7 | 56.9 |
| 210 上传 4 KiB | 611.5 | 780.1 |
| 回读 4 KiB | 687.9 | 851.6 |
| 上传 1 MiB | 907.7 | 1328.1 |
| 回读 1 MiB | 1065.9 | 1178.5 |

快照记账峰值为 196608 字节。1 MiB 串行上传和回读分别为 1101.69 和 938.17 MiB/s。
4 KiB 负载的暂存和回读在途采样分别为 65536 和 4096 字节，1 MiB 负载两者均为 1 MiB。
这些数据只反映当前输入和本机条件，未测饱和带宽或 GPU 时间戳。

共享 Release 消费者七项测试通过，另用 Windows Clang Debug 静态安装包验证四项基准均可运行。
关闭开关时基准测试列表为空。本轮未测 Linux 和浏览器性能，未覆盖完整场景绘制或冷管线创建。

### 211–213 安装与部署

在 `8a0b4968` 上应用本次安装和测试改动，使用 Caors 0.16.0，按
[迁移步骤](../guides/ci.md#安装迁移和运行目录)分别验证安装包和父工程。下表按消费者内部
CTest 数量记录。三组外层打包测试均通过，含错误后端、禁用后端和版本拒绝检查。

| 配置 | 安装消费 | 父工程 | 独立运行目录 |
|---|---|---|---|
| Windows Clang Release 共享 | 8/8 | 9/9 | 两个探针程序、生命周期程序、插件、Granit 与 Caors DLL |
| Windows Clang Debug 静态 | 7/7 | 8/8 | 消费探针和生命周期程序，无 Granit 或 Caors DLL |
| Emscripten Release 静态 | 3/3 | 4/4 | 三个 Web 文件。Chrome WebGPU 输出 `image-regression-ok` 和 `gpu-live-ok` |

Windows 共享的导入表中宿主、插件和 Granit 引用同名 Caors DLL，两个消费者的
`gpu.shared_runtime` 均通过。静态父工程双窗口用例在并行构建时超时一次，原 45 秒限制下
串行复跑完整打包测试通过，双窗口耗时 2.66 秒。未确定第一次超时的根因。

另用 Windows 共享 Release 离线构建独立副本，移动联合前缀后移走原生产目录
（含源码、构建树和缓存）。复制出的消费者仅指定新前缀，禁用包注册表，编译与安装成功。
移走新前缀和消费者源码、构建树后，运行目录仅保留六个文件，PATH 仅含系统目录，
消费探针、宿主插件和离屏生命周期通过。独立反例确认检查会拒绝空许可文件和原前缀引用。

本轮未测 Linux，Web 与静态 Windows 未额外移走整个生产目录。SDK 许可检查只覆盖
[列明文件](../guides/third-party-dependencies.md#sdk-许可文件)，尚未完成 216 的逐制品复核。
211 的 202 前置仍有缺口。本次不涉及真实 Gneiss 接入。

### 213 候选 SDK 逐文件复核

以 `3a998660` 加本轮打包修改，Caors 0.17.0、CaorsBuild 0.1.0、Release，
本地生成三个试包。归档前与解包后核对两个前缀，再用
[发布脚本](../../scripts/release_assets.py)只读遍历，以下数量不含 `sdk.json`。

| 试包 | 文件 | 验证范围 |
|---|---:|---|
| Windows MSVC 共享 | 842 | CTest 10/10，含安装迁移、独立消费和父工程 |
| Windows MSVC 静态 | 840 | CTest 10/10，含安装迁移、独立消费和父工程 |
| Emscripten 5.0.6 静态 | 833 | 打包专项，含独立消费和父工程，核对 Port 声明 |

[发布流程测试](../../tests/ci/test_delivery.py)用七种配置的模拟包验证汇总和
[单包离线命令](../guides/release.md#单个-sdk-离线复核)，覆盖文件篡改、多余文件、
缺失库及许可证、链接断开、尝试混用、配置错误和跨平台依赖不一致。
另按[留存摘要](v0.76-audit.md)复核 v0.76.0 公开下载副本的九个附件，旧包仅验证原有字段。

本轮未生成 Linux 四包，未执行同轮七包实物汇总、草稿或公开下载，未重新做浏览器渲染验收。
试包不代表发布候选，仍需在固定提交上核对分发范围和许可义务。

### 213 源码包父工程试验

按[源码优先消费试验](../plans/v0.77.0.md#源码优先消费试验)从 `e1579066` 生成精简归档。
Windows x64 Clang 23.1.7、Ninja、Release 共享配置，父工程使用 CaorsBuild 0.1.0 和
预热缓存，`HOST_CACHE` 模式离线引入 Caors 0.17.0，`GPU_SOURCE` 指向解包目录。
消费者、框架、生命周期及宿主插件共享运行库共 4/4 通过。压缩包解压后的 tar 字节
与构建输入一致。未运行真实 GPU，未改动 Gneiss 或正式发布附件。

### 213 源码发布流程本地复验

从 `42667ba7` 通过候选工作流的归档命令生成 163 个文件的试包，
SHA-256 为 `cf100589a2ee5593e3fcc6b34fd2fadf9373d23b202710fb6dbe99bda267a8ec`。
应用本轮验收脚本，Windows Clang 共享和 Emscripten 静态 Release 打包测试均通过。
父工程使用各自解压出的源码，两个内部 SDK 的 `source_sha256` 均与试包一致。
另从该包关闭测试，利用预置缓存完成 Windows Clang 静态独立构建和安装。

发布脚本使用模拟七组输入核对三附件、源码替换、错误提交和混合尝试等情形。
v0.76.0 历史公开下载副本通过原摘要复核。未运行新流程的远端七组候选、
草稿或公开下载。此处 Windows Clang 不替代正式 MSVC 矩阵。

### 214 旧版隔离核对

`c704f34a` 的 `legacy/` 有 1571 个受控文件。发布标签 `v0.74.1` 保留原始目录结构，
其公共头与该快照一致，但构建路径和归档文档有差异。需要复核隔离后的旧版时，
可用 `git worktree add --detach ../granit-legacy c704f34a`。工作树仅供查阅，
若历史将被压缩合并，退役前应保留可持久访问的归档引用。

查看器改用自身的模型副本后，根 CMake 入口、当前公共头、实现、示例与安装消费者
均未检出 `legacy/` 路径。Quick Check、Linux、Windows、Emscripten、发行和着色器工具链
打包工作流仍引用旧版。退役前需分别安排旧版检查与发行维护，处理资源获取脚本、
发行脚本和历史文档链接，并完成 174 与退役授权核对。本轮保留旧版原件。

#### 独立构建与归档快照

本地 `archive/legacy` 固定到 `5416b6d2`。其旧版目录与 `c704f34a` 的 Git 树对象
均为 `064a43cad13b97bb776876c9060fc3769614b3fa`，含 1571 个受控文件。可用
`git worktree add --detach ../granit-legacy 5416b6d2` 查阅。已核对远端 `archive/legacy` 指向该提交。

按[独立检查](../guides/ci.md)的检出规则在仓库内新建副本，排除整个旧版目录。
以 `5416b6d2` 源码、离线缓存和 Windows Clang 共享 Release 构建，10 项测试通过，
包括安装和父工程消费。仅保留 System32 搜索路径，部署目录的宿主插件检查通过，
`lifecycle --live` 返回 `image-regression-ok`、`forward-pixels-ok` 和 `gpu-live-ok`。
在完整工作树启用隔离检查会在配置前被拒绝。

新版由独立作业检出和验证。旧版仍使用完整工作树，安装、诊断、浏览器产物和发行打包
按旧预设定位到 `build/legacy/<preset>/`。改动涉及的六个工作流通过 actionlint，
未运行远端作业或发行打包。063 与 174 尚未完整验收，旧版维护入口和文档仍保留。

本地另以 `git bundle create build/legacy-5416b6d2.bundle archive/legacy` 导出完整历史。
`git bundle verify` 通过。从该文件克隆空白裸仓库后，`git fsck --full` 通过，
旧版树对象与当前工作分支一致。本地构建目录清理后仍可从远端归档分支恢复。
旧线仍负责原有发行脚本、兼容性检查、着色器工具链打包与版本文档。
退役时需同时迁移这些入口，并复核旧版资产下载脚本和历史链接。

#### 退役结果

174 和 185 完成后，按[归档策略](../design/reconstruction.md)停止旧 SDK 常规发布。
移除前核对远端归档为 `5416b6d2`，与 `e2952056` 的旧目录树和第三方副本一致。
旧版源码、专用依赖、构建脚本和发行工作流随归档保留。30 个历史链接已核对归档文件。
当前工程保留版本文档门禁，新发行自动化待交付前验收。

Windows Clang 共享 Release 在移除后通过 10 项测试，含安装与父工程消费。
Shader Tools 以 Caors 0.16.0 和锁定工具链独立离线重建，宿主与双目标测试均通过。
六个修改后的工作流通过 actionlint。未远端执行新工作流或生成发行制品。

### 215 独立示例

[公共入口清单](../reference/modules.md)已核对四个运行时目标、宿主着色器工具和
由宿主绑定的 ImGui 适配器。[正式桌面示例](../reference/modules.md#正式桌面示例)
使用安装包或源码目标。测试消费者单独列出。

Windows Clang Debug 根工程的模型、相机测试通过。另按[查看器指南](../../examples/model_viewer/README.md)
仅复制示例、公共示例代码和三个依赖模块，使用 211–213 的共享 Release 安装前缀，
指定离线缓存，用 Ninja 构建。通过 `find_package` 取得 standard 组件，
[查看器](../../examples/model_viewer/main.cpp)经公共接口请求设备、准备材质与场景、
提交帧并排空。模型、相机、离屏像素、取消和双窗呈现测试全部通过。

另将 EXE、Caors、Granit GPU 和 SDL3 三个 DLL 复制到新目录，从仓库根目录启动，
PATH 仅含 System32。缺少资产时 `--check` 返回 1，补入 `assets/` 后返回 0，
`--smoke` 输出 `viewer-pixels-ok`。本轮未验证其他桌面平台或真实 Gneiss 进程。
只读核对时，Gneiss 与 Granit 的 Caors 锁定版本均为 0.16.0，源码摘要一致。

使用 `ad6c4a35` 的 Windows Clang Release 产物复验[桌面安装消费者](../guides/ci.md#桌面安装消费者)。
两个消费者都从同一个迁移前缀解析 GranitGPU、caors 和 CaorsBuild。离线构建后查看器
5 项、ImGui 3 项通过。Linux 结果单列如下。

### Linux 桌面复验

[Linux Desktop](https://github.com/synchronized/granit/actions/runs/49838215704) 验证
`c2050c537c94aee776cdb1c4e31893881e601936`。排除旧目录后，Linux Clang 共享 Release
通过核心测试 10 项（含安装与父工程消费）、独立查看器 5 项和 ImGui 消费者 2 项。
Weston 无头桌面使用 Mesa Lavapipe，设备报告 llvmpipe（LLVM 20.1.2）。

- `viewer-dual-present-ok` 覆盖 SDL3 Wayland 双窗直接呈现、暂停、重配和左窗关闭后
  右窗继续呈现。`viewer-pixels-ok` 来自单独的离屏检查。
- `imgui-pixels-ok`、`image-regression-ok`、`forward-pixels-ok` 和 `gpu-live-ok`
  均出现。此前联网配置将离线开关传空，已改为默认 OFF。随后第 26 轮混合在 (7,6)
  读到 Alpha 192，按[量化规则](../guides/ci.md#整幅图像回归)补充逐源量化基准。
  单元测试拒绝同一轮廓内混用 191 与 192，Windows 另复验 ImGui 消费者 3 项。
- 本轮未验证 Linux 静态链接、XCB、硬件呈现 Fence 或真实设备丢失。

[XCB 双窗口复验](https://github.com/synchronized/granit/actions/runs/49841627669) 使用
`0502ac45`，Linux Clang 共享 Release 的核心 10 项、查看器 5 项、ImGui 消费者 3 项通过。
Xvfb 中由原生宿主创建和销毁窗口，验证零窗口编号及空连接拒绝、取消、连续呈现、
左窗排空后销毁、右窗暂停期间调整到 120×90 后重建及末帧关闭。
日志包含 `multi-window-ok`、`swapchain-ok`、`window-draw-ok`、`xcb-borrow-ok`
与 `surface-pair-ok`。Wayland 查看器另有 `viewer-dual-present-ok`。

#### 旧版退役后的完整原生矩阵

[Linux Native](https://github.com/synchronized/granit/actions/runs/49941775904) 验证
`19e1b44dcf3ec5f11cd147c1e640c5161a190a15`。Clang 与 GCC 的共享和静态 Release
各通过 10 项，含安装与父工程消费。GCC 严格构建保留警告即错误。共享配置验证了
两个安装前缀下的 Caors 查找，以及清除 `LD_LIBRARY_PATH` 后同目录部署的程序、宿主与插件。

Clang 共享版另通过查看器 5 项和 ImGui 3 项。Lavapipe 下得到
`viewer-dual-present-ok`、`surface-pair-ok`、`image-regression-ok` 和
`forward-pixels-ok`。其余三个配置只跑核心矩阵。同提交 Windows Clang 共享 Release
通过 10 项，静态 Debug 通过 11 项。未复验浏览器或独立硬件驱动。

### 216 交接预审

#### Caors 0.17.0 与可选 CPU 分析

核对[发布归档](https://github.com/synchronized/caors-core/releases/tag/v0.17.0)
与 `SHA256SUMS`、[锁文件](../../cmake/dependencies/caors_pin.cmake)一致后离线构建。
默认 Windows Clang 共享 Release 10 项、静态 Debug 11 项通过。静态父工程双窗用例
首次超过 45 秒，保留原限时单独复验通过，随后完整复跑通过。独立共享安装包查看器
5 项通过，运行目录无需 Tracy。Emscripten Release 9 项和 Chrome 双 Canvas 通过。

Windows Clang 共享 Release 开启 TRACY、DETAILED 和动态 Client 后通过 15 项，
含安装、插件运行库、查看器离屏像素和双窗。使用 Tracy 0.15.0 本机采集
`granit_model_viewer --smoke`，CSV 导出含 6 个 `viewer.render` 区间。
该结果验证 CPU 区间可见性，不代表性能基准或 GPU 时间戳。

#### 候选流程本地演练

使用[候选打包入口](../../tests/packaging/check_gpu_core.cmake)先打包再解包，
Windows Clang 共享 Release、静态 Debug 的安装及父工程消费通过。增加归档摘要后，
共享 Release 复验通过。Windows 快速过滤选中 8 项单元测试，全部通过。
修复旧版退役后 WebGPU 的 Port 配置引用，Emscripten Release 9 项通过。
Chrome 从解包安装树的独立消费者运行双 Canvas，得到 `surface-pair-ok`、
`forward-pixels-ok`、`image-regression-ok` 和 `gpu-live-ok`。

[交付脚本测试](../../tests/ci/test_delivery.py)使用隔离 Git 仓库和模拟制品，
验证提交变化、混合改动、失败汇总、版本门禁和文件篡改。三个相关工作流通过 actionlint。
未执行远端候选矩阵、真实主线更新、打标、草稿或公开下载。以上演练不作为正式版本验收。

#### Windows 联合 SDK

本轮只审核 `ad6c4a35` 的 Windows x64 Vulkan 共享开发包样本。Clang 23.1.7
使用 MSVC 19.41 ABI，CMake 4.5.1 与 Ninja 构建 Release。联合安装包含
GranitGPU、Caors 和 CaorsBuild，运行目录有两个 DLL，链接目录含导入库和各层静态库。

- 校验锁定源码归档的 SHA256。Caors、CaorsBuild、GLM、Vulkan-Headers、Volk、
  SPIRV-Headers、SPIRV-Reflect 和测试或示例使用的 Catch2、SDL3、ImGui、cgltf 共 11 项匹配。
- 安装目录 9 份许可文件的字节与项目或对应源码归档匹配。CaorsBuild 与 Caors 的
  LICENSE 相同。检查上述归档中的 NOTICE 文件名未发现独立条目。此项不涵盖其他目标
  或单独分发示例时的再分发审查。
- 本地生成外部清单，对 837 个安装文件逐一计算 SHA256，重新打开 ZIP 后逐项比对通过。
  该次本地 ZIP 的 SHA256 为
  `8cae302b2043aebb0362d03791730ad09f13cf671857d10436e1bc493335449b`。
  未验证重复构建的字节一致性。

未签发交接。仍需补齐 202、211–213 的前置证据，固定正式版本和候选提交，
按实际分发范围对静态、共享、Web 和宿主工具分别复核依赖、许可、运行闭包和归档。
未修改 Gneiss，真实宿主集成由消费方验证。
