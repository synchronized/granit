<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Granit contributors -->

# 设计与源码核对

v0.79.0 文档专项以 `3795881c` 为源码基线。按[设计索引](../design/README.md)检查
25 篇领域与总览文档的入口、调用说明和证据链接。抽查以下契约，未逐条重验所有编号。

| 领域 | 核对结果与依据 |
|---|---|
| 分层和重建 | [组件](../reference/modules.md)与[公共目录](../../include/granit)已有宿主工具和可选适配，资产工具仍是预留边界。 |
| 构建与 Caors | [自举](../../cmake/dependencies/caors_build.cmake)与[运行库](../../cmake/dependencies/granit.cmake)分开解析。异步等待范围以[适配头](../../include/granit/integrations/caors/gpu_async.h)为准。 |
| 设备、资源与提交 | [公共声明](../../include/granit/gpu/device.h)和[无窗口调用](../../examples/headless/gpu_minimal.cpp)确认异步取得、借用和提交。关闭阻塞与[操作终态](../../tests/unit/gpu/mock/completion.inc)分别判断。 |
| 录制、内存与传输 | [录制测试](../../tests/backends/common/recording.inc)覆盖反序提交，[映射测试](../../tests/unit/gpu/mock/transfer.inc)覆盖借用和归还。模拟结果不证明 WebGPU 支持直接映射。 |
| 窗口与帧 | [双窗口调用](../../tests/backends/common/windows.inc)与[故障注入](../../tests/unit/gpu/mock/presentation.inc)分列。呈现回执决定图像能否重试。 |
| 着色器、绑定和管线 | [会话](../../include/granit/shader_tools/source.h)与[制品](../../include/granit/shader_tools/artifact.h)各有独立声明。跨阶段输入检查定位到[宿主实现](../../src/shader_tools/artifact.cpp)。 |
| 图、材质与标准前向 | [图复制](../../tests/regression/rendering/graph_case.h)、[材质发布](../../tests/unit/gpu/mock/rendering.inc)与[前向调用](../../examples/headless/forward_rendering.cpp)分别核对。共享渲染器与每视图状态由调用方组织。 |
| 场景与驻留 | [场景接口](../../include/granit/rendering/scene.h)提供基线替换、增量应用、发布与反馈。宿主的资产选择与驱逐策略在 Granit 范围外。 |
| 诊断 | [模拟后端](../../tests/unit/gpu/mock/mock_backend.h)接入诊断日志，不能据此推断生产后端也发送该日志。 |

## 片段编译

在 Windows Clang 23.1.7、Ninja、Release 下使用已有安装 SDK。
提取[图复制](../design/rendering/render-graph.md)首个 C++ 代码块，
将[宿主调用](../design/rendering/shader-tools-api.md#两条使用路径)的两个 C++ 代码块按顺序合并，
分别用 `granit::render_graph` 和 `granit::shader_tools` 编译对象文件，均通过。
仅验证这些片段的类型与调用签名，未链接运行下游应用，也未重跑跨平台后端矩阵。
