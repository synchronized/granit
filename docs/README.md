<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Granit contributors -->

# Granit 文档中心

本目录对应根工程与 [C++20 公共头](../include/granit)。第一次运行可从桌面示例开始。
接入已有引擎时，先选需要的组件，再看设备与资源寿命。

## 第一次运行

- 有桌面和 Vulkan 设备，按[查看器说明](../examples/model_viewer/README.md)加载模型、旋转和缩放。
- 有 Vulkan 设备但没有窗口，按[无窗口示例](../examples/headless/README.md)上传并读回 4 字节。
- 只准备着色器，按[宿主示例](../examples/shader_program/README.md)编译并检查四份阶段制品。

## 教程

前五课沿用无窗口示例。第 4、5 课共用一个前向渲染程序。第 6 课可在纯宿主环境单独学习。
每次修改后重新构建并运行对应目标。使用副本练习时，复制整个示例目录，按示例的独立构建
步骤将 `cmake -S` 指向副本，`-B` 指向新的构建目录。根工程预设仍编译原目录。

| 顺序 | 要完成的任务 | 检查结果 |
|---|---|---|
| 1 | [启动与关闭设备](tutorials/device.md) | 正常退出与提前退出都能排空 |
| 2 | [上传与读回](tutorials/buffer.md) | 改变数值，读回长度不变 |
| 3 | [构建渲染图](tutorials/render-graph.md) | 让清零和回读覆盖 16 字节 |
| 4 | [场景、材质与相机](tutorials/scene.md) | 移动相机改变可见对象数 |
| 5 | [离屏前向渲染](tutorials/forward.md) | 缩小输出并核对字节数 |
| 6 | [编译 Slang](tutorials/slang.md) | 从双目标切换到单目标，再恢复验证 |

## 接入应用

| 目标 | 阅读入口 |
|---|---|
| 编译库、使用预设、安装 SDK | [构建与安装](guides/build.md) |
| 采集通道耗时、接入 Tracy | [GPU 性能分析](guides/gpu-profiling.md) |
| 轮询请求、等待协程、添加第二个视图 | [异步推进指南](guides/async.md) |
| 选择链接目标、头文件与调用示例 | [组件参考](reference/modules.md) |
| 理解设备、图、场景和标准效果的关系 | [架构与资源寿命](concepts/architecture.md) |
| 配置 Caors、缓存及可选依赖 | [第三方依赖](guides/third-party-dependencies.md) |

## 公共 API 参考

按链接目标查[组件与公共入口](reference/modules.md)。按调用阶段查下列契约。

- [GPU 设备、提交与呈现](reference/gpu.md) · [渲染图](reference/render-graph.md)
- [场景、视图与材质](reference/rendering.md) · [标准前向、阴影与拾取](reference/standard.md)
- [Shader Tools 会话与制品](reference/shader-tools.md)

## 开发与验证

- [开发指南](guides/development.md) · [验证与 CI](guides/ci.md) · [文档规范](../DOCUMENTATION_GUIDE.md)
- [设计索引](design/README.md)维护目标契约。[架构决策](decisions/README.md)记录已接受的取舍。
- [路线图](roadmap.md)说明优先级。[实施计划](plans/implementation.md)记录任务与前置条件。
- [v0.79.0 文档整理](plans/v0.79.0.md)列出本轮范围与检查方法。
- [发布流程](guides/release.md) · [版本验收模板](templates/version-acceptance.md) · [变更记录](../CHANGELOG.md)

## 历史方案与验收证据

查找当前用法请先看上面的接入指南。以下材料记录各阶段的目标、环境和验证边界。

- [公共 API 使用侧评审](plans/public-api-review.md)列出各模块的调用任务、设计差异和验收问题。
- [公共 API 易用性实施提案](plans/public_api_implementation.md)列出版本内开发批次与验收条件。
- [v0.78.0 测试与 CI](versions/v0.78.0.md) · [验收记录](versions/v0.78.0-acceptance.md)
- [设计与源码核对](records/design-audit.md)记录 v0.79.0 文档专项的审查范围。
- [测试迁移对照基线](records/testing-baseline.md)
- [v0.78.0 测试体系整理计划](plans/v0.78.0.md)
- [v0.77.1 宿主工具打包修复](versions/v0.77.1.md) · [验收记录](versions/v0.77.1-acceptance.md)
- [v0.77.0 接入说明](versions/v0.77.0.md) · [验收记录](versions/v0.77.0-acceptance.md)
- [v0.77.0 交付计划](plans/v0.77.0.md)汇总公共 API、图诊断和 SDK 验收范围。
- [CI 与发布优化方案](plans/release-ci.md)比较候选快进和合并后验收，列出启用条件。
- [验收记录](records/acceptance.md)列出实际环境、结果和缺口。
- [v0.76.0 交接审计](records/v0.76-audit.md)核对 v0.269 任务、公共入口和发布附件。
- [GPU 性能分析验收](records/gpu-profiling.md)包含跨后端测试、曲线基准和时间线探针。
- [版本与验收](versions/README.md)

使用 0.74.1 及更早版本 SDK 时请查阅[历史版本文档](https://github.com/synchronized/granit/blob/5416b6d21e10ec63f9804a3400130942998dc426/legacy/docs/README.md)。
