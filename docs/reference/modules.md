<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Granit contributors -->

# 组件与公共入口

根工程通过 `add_subdirectory` 引入时直接提供下列运行时目标。
消费安装包时使用 `find_package(GranitGPU CONFIG REQUIRED)`，按表中要求追加组件。
同一应用中的宿主与插件共用匹配的 Caors 运行库。

| 目标 | 安装包组件 | 公共头示例 | 用途 |
|---|---|---|---|
| `granit::gpu` | 默认 | [device.h](../../include/granit/gpu/device.h) | 初始化、资源、命令、提交、回读与呈现 |
| `granit::render_graph` | 默认 | [graph.h](../../include/granit/render_graph/graph.h) | 资源版本、通道声明、编译和执行 |
| `granit::rendering` | `rendering` | [scene.h](../../include/granit/rendering/scene.h)、[pipeline.h](../../include/granit/rendering/pipeline.h) | 几何、材质、快照、视图与自定义特性 |
| `granit::standard` | `standard` | [forward.h](../../include/granit/standard/forward/forward.h) | 标准材质、Forward、阴影与后处理 |

```cmake
find_package(GranitGPU CONFIG REQUIRED COMPONENTS standard)
target_link_libraries(app PRIVATE granit::standard)
```

标准层传递通用渲染层。公共 C++ 命名空间与安装目录并非一一对应，例如标准绘制沿用
`granit::rendering`。查看[材质消费者](../../tests/packaging/gpu/material_case.h)
和[标准绘制消费者](../../tests/packaging/gpu/unlit_case.h)可对照调用。

对已加载的阶段制品，按当前目标和实际入口查询 `i32` 特化常量。以下用片元入口
`fs` 的声明名 `sample_count` 指定取值。查找失败时拒绝该请求。数组只需保留到请求返回。

```cpp
auto* shader = library.find("fs", granit::gpu::target_shader_format());
if (!shader) return report_missing_target();
auto* entry = shader->reflection.find("fs", granit::gpu::shader_stage::fragment);
if (!entry) return report_missing_entry();
auto samples = entry->specialize("sample_count", 8);
if (!samples) return report_missing_constant();
desc.specialization.fragment = std::span(&*samples, 1);
auto request = device.request_graphics_pipeline(desc);
```

通过材质创建时，将同一份 `desc.specialization` 作为
[draw_pipeline_request::begin](../../include/granit/rendering/material.h) 的末参数。
编号取自目标阶段的实际声明，省略时使用着色器默认值。
[支持范围与缓存规则](../design/gpu/binding-pipeline.md#图形管线特化)。

GPU 关闭时读取 `close_status()`。可选的 [format_fault](../design/diagnostics-testing.md#203-从关闭快照生成故障报告)
将快照写入调用方缓冲区，无需启用日志。

图编译后可通过 `compiled_plan::pass_decisions()` 查看保留与裁剪原因。
构造执行对象时按需开启分配跟踪，见[图诊断](../design/rendering/render-graph.md#115-从调用方解释图执行)。

## 宿主工具与可选集成

- [Shader Tools](../../src/shader_tools/CMakeLists.txt)使用独立的 `GranitShaderTools` 包与
  `granit::shader_tools` 目标。以 Slang 为源码入口，在宿主构建 SPIR-V 与 WGSL 制品。
  [工具链配置](../guides/build.md#宿主着色器工具)说明 Slang、Tint 和目标 SDK 的关系。
- SDL3 和 ImGui 由宿主选择。复用宿主已有目标的步骤见[第三方依赖](../guides/third-party-dependencies.md)。
- [独立消费者工程](../../tests/packaging/gpu/CMakeLists.txt)同时演示安装包和源码接入。
  当前源码处于 0.x 开发期，更新后应使用配套头文件、库和依赖重新构建。

## 正式桌面示例

[模型查看器](../../examples/model_viewer/CMakeLists.txt)是当前独立桌面示例。
按[构建与运行指南](../guides/model-viewer.md)构建 `granit_model_viewer`。
[程序入口](../../examples/model_viewer/main.cpp)与[主循环](../../examples/model_viewer/viewer.h)
展示从设备初始化、场景准备到呈现和关闭的调用顺序。
`examples/common/` 存放示例共享代码。

查看器取得 `standard` 组件后，若尚无适配器，就调用
[`granit_add_imgui_renderer`](../../cmake/granit_imgui.cmake) 绑定宿主 ImGui 目标。
生成的 `granit::imgui` 接口目标传递 `granit::standard` 和同一个 ImGui 目标。
查看器另行链接 SDL3。适配器的公共入口为
[renderer.h](../../include/granit/integrations/imgui/renderer.h)。

[GPU 消费者](../../tests/packaging/gpu/lifecycle.cpp)和
[ImGui 消费者](../../tests/packaging/imgui/CMakeLists.txt)用于验证安装与集成，
不作为独立示例分发。
