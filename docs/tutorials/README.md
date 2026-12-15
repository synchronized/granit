<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Granit contributors -->

# Granit 特性教程

教程通过八个可运行程序介绍 Granit 的主要渲染路径、单项图形特性和第三方宿主集成。v0.45.0 将
继续增加三个能力探针；每个程序都能独立阅读，不要求按多个近似项目逐章复制代码。完整应用和
集成展示位于 [Samples 指南](../guides/examples.md)，接口细节以 [Reference](../README.md#api-与行为参考)
为准。当前覆盖与缺口分类见[能力矩阵](capability-matrix.md)。

| 教程 | 主要内容 | 运行结果 | 源码 |
|---|---|---|---|
| [01：纹理立方体](01-cube.md) | Window、低层 Renderer、Shader、Texture、Mesh、深度、Canvas | 可交互的旋转纹理立方体 | [01_cube](../../legacy/examples/tutorials/01_cube) |
| [02：PBR 资产](02-pbr-assets.md) | HLSL-first、Material、Scene、阴影、HDR、后处理 | 带控制面板的 PBR 场景 | [02_pbr_assets](../../legacy/examples/tutorials/02_pbr_assets) |
| [03：实例绘制](03-instancing.md) | 每实例 Vertex Buffer、动态 Uniform、单次实例 Draw | 45 个动画彩色立方体 | [03_instancing](../../legacy/examples/tutorials/03_instancing) |
| [04：Raymarch](04-raymarch.md) | 全屏三角形、SDF、法线估计、Resize | 程序化球体、方块和地面 | [04_raymarch](../../legacy/examples/tutorials/04_raymarch) |
| [05：Metaballs](05-metaballs.md) | 平滑 SDF 并集、动画参数、隐式曲面光照 | 五个融合的动画球体 | [05_metaballs](../../legacy/examples/tutorials/05_metaballs) |
| [06：GPU Marching Cubes](06-marching-cubes.md) | Compute、Transient Buffer、Atomic、Indirect Draw | GPU 生成的动态 Metaballs 网格 | [06_marching_cubes](../../legacy/examples/tutorials/06_marching_cubes) |
| [07：Deferred Rendering](07-deferred.md) | MRT、G-buffer、中间纹理采样、多 Pass、Resize | 多点光源照亮的实例场景与 G-buffer 调试视图 | [07_deferred](../../legacy/examples/tutorials/07_deferred) |
| [08：SDL3 + ImGui](08-sdl-imgui.md) | 外部 SDL Window、ImGui Platform Backend、Surface、Canvas | SDL3 宿主中的跨后端 ImGui 面板 | [08_sdl_imgui](../../legacy/examples/tutorials/08_sdl_imgui) |
| 09：Particle Generator | 粒子形状、Storage Buffer、实例化、运动和生命周期 | v0.62.0 已实现；Windows/WebGPU 已验证 | [09_particles](../../legacy/examples/tutorials/09_particles) |
| 10：Transparency Gallery | Opaque、Mask、Blend、模型、轨道相机和对象级排序 | v0.62.0 已实现；Windows/WebGPU 已验证 | [10_transparency](../../legacy/examples/tutorials/10_transparency) |
| 11：Capabilities Inspector | Format、Mip、Sampler、Indirect 和 Renderer limits 的实际探测 | v0.62.0 已实现；Windows/WebGPU 已验证 | [11_capabilities](../../legacy/examples/tutorials/11_capabilities) |
| [12：Resource Table 场景](12-resource-table.md) | Resource Table 能力查询、显式选择、传统 Bind Group 回退 | v0.60.0 单一场景与压力验证入口 | [12_resource_table_scene](../../legacy/examples/tutorials/12_resource_table_scene) |
| [13：Vertex Streams](13-vertex-streams.md) | 多 Vertex Buffer、交错/拆分布局、共享 Index Buffer | 同一立方体在两种顶点布局间切换 | [13_vertex_streams](../../legacy/examples/tutorials/13_vertex_streams) |
| [14：PBR 顶点属性](14-pbr-attributes.md) | POSITION、NORMAL、TANGENT、UV0/UV1 与 PBR 纹理通道 | Suzanne 顶点属性探针与 PBR 参数面板 | [14_pbr_attributes](../../legacy/examples/tutorials/14_pbr_attributes) |

前七个渲染教程复用仓库私有的 `legacy/examples/common/application`。它只处理 Window、Renderer 异步初始化、
Surface、Swapchain、事件循环、Resize、Acquire 与 Present；Shader、资源、命令录制和场景仍留在
教程中，便于直接观察 Granit 公共 C++ 接口。`08_sdl_imgui` 刻意不使用该 Application：它演示
调用方拥有 SDL Window 和事件循环时，如何只把 Surface 与 ImGui Draw Data 交给 Granit。

桌面使用 Vulkan，浏览器使用 Emscripten WebGPU。两端编译同一教程主体，平台差异由 Window Loop
与 Renderer Backend 处理。构建环境和 Shader Toolchain 配置见[构建指南](../guides/build.md)。
