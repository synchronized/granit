<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Granit contributors -->

# 组件与公共入口

根工程通过 `add_subdirectory` 引入时直接提供下列运行时目标。
消费安装包时使用 `find_package(Granit CONFIG REQUIRED)`，按表中要求追加组件。
同一应用中的宿主与插件共用匹配的 Caors 运行库。

| 目标 | 安装包组件 | 公共头示例 | 用途 |
|---|---|---|---|
| `granit::gpu` | 默认 | [device.h](../../include/granit/gpu/device.h) | 初始化、资源、命令、提交、回读与呈现 |
| `granit::render_graph` | 默认 | [graph.h](../../include/granit/render_graph/graph.h) | 资源版本、通道声明、编译和执行 |
| `granit::rendering` | `rendering` | [scene.h](../../include/granit/rendering/scene.h)、[pipeline.h](../../include/granit/rendering/pipeline.h) | 几何、材质、快照、视图与自定义特性 |
| `granit::standard` | `standard` | [forward.h](../../include/granit/standard/forward/forward.h) | 标准材质、Forward、阴影与后处理 |

```cmake
find_package(Granit CONFIG REQUIRED COMPONENTS standard)
target_link_libraries(app PRIVATE granit::standard)
```

需要[协程等待](../guides/async.md#在-caors-协程中等待-gpu)时，额外链接
`caors::async` 并包含 `granit/integrations/caors/gpu_async.h`。适配器仅由调用方编译。

默认组件也可显式写成 `COMPONENTS gpu render_graph`。`standard` 同时加载 `rendering`。
未知必需组件使查找失败，错误信息包含组件名。未知 `OPTIONAL_COMPONENTS` 的
`Granit_<组件>_FOUND` 为假，不影响其他组件。Shader Tools 使用独立包。
两者共享[离线材质布局](rendering.md#离线材质布局)，也可只查找 `GranitMaterialLayout`。
该包还提供[标准表面与 Forward 几何预检](standard.md#无设备预检)，无需加载设备目标。

标准层传递通用渲染层。公共 C++ 命名空间与安装目录并非一一对应，例如标准绘制沿用
`granit::rendering`。查看[材质消费者](../../tests/regression/rendering/material_case.h)
和[标准绘制消费者](../../tests/regression/rendering/unlit_case.h)可对照调用。

## 模块契约

| 需要判断的问题 | 参考 |
|---|---|
| 请求和借用何时失效，提交或呈现能否重试 | [GPU](gpu.md) |
| 通道为何被裁剪，何时可提交，导入资源保留多久 | [渲染图](render-graph.md) |
| 场景何时发布，视图和材质持有什么，何时能更新历史 | [通用渲染](rendering.md) |
| 如何区分视图状态、阴影缓存和拾取结果 | [标准效果](standard.md) |
| 哪些对象可跨会话保存，如何向运行库交付制品 | [Shader Tools](shader-tools.md) |

## 相机与视图

[通用视图](rendering.md#相机与视图)保存一次场景观察。
[前向准备](standard.md#前向准备)另为每个视图保存异步状态。

## 材质与前向渲染

从[材质发布](rendering.md#材质发布)取得快照，再用于[标准前向](standard.md)。
管线特化值的传入方式见[阶段特化](gpu.md#阶段特化)。

## 宿主工具与可选集成

- [Shader Tools](shader-tools.md) 是独立的宿主构建组件，运行库无需携带编译器。
- SDL3 和 ImGui 由宿主选择。复用宿主已有目标的步骤见[第三方依赖](../guides/third-party-dependencies.md)。
- [独立消费者工程](../../tests/packaging/gpu/CMakeLists.txt)同时演示安装包和源码接入。
  当前源码处于 0.x 开发期，更新后应使用配套头文件、库和依赖重新构建。

## 正式桌面示例

[三个无窗口程序](../../examples/headless/README.md)分别展示设备、图和标准渲染。
[模型查看器](../../examples/model_viewer/CMakeLists.txt)补充窗口呈现和交互。
按[构建与运行指南](../../examples/model_viewer/README.md)构建 `granit_model_viewer`。
[程序入口](../../examples/model_viewer/main.cpp)与[主循环](../../examples/model_viewer/viewer.h)
展示从设备初始化、场景准备到呈现和关闭的调用顺序。
`examples/common/` 存放示例共享代码。

查看器取得 `standard` 组件后，若尚无适配器，就调用
[`granit_add_imgui_renderer`](../../cmake/granit_imgui.cmake) 绑定宿主 ImGui 目标。
生成的 `granit::imgui` 接口目标传递 `granit::standard` 和同一个 ImGui 目标。
查看器另行链接 SDL3。适配器的公共入口为
[renderer.h](../../include/granit/integrations/imgui/renderer.h)。

[GPU 消费者](../../tests/backends/common/lifecycle.cpp)和
[ImGui 消费者](../../tests/packaging/imgui/CMakeLists.txt)用于验证安装与集成，
不作为独立示例分发。
