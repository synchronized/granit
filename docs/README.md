<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Granit contributors -->

# Granit 文档中心

本目录对应根工程与 [C++20 公共头](../include/granit)。第一次运行可从桌面示例开始。
接入已有引擎时，先选需要的组件，再看设备与资源寿命。

## 运行与接入

| 目标 | 阅读入口 |
|---|---|
| 编译库、使用预设、安装 SDK | [构建与安装](guides/build.md) |
| 采集通道耗时、接入 Tracy | [GPU 性能分析](guides/gpu-profiling.md) |
| 从上传读回到离屏前向渲染 | [无窗口示例](guides/headless.md) |
| 加载 glTF、操作相机、验证双窗口 | [桌面 Model Viewer](guides/model-viewer.md) |
| 创建第一个设备，处理启动中退出 | [设备教程](tutorials/device.md) |
| 选择链接目标、头文件与调用示例 | [组件参考](reference/modules.md) |
| 理解设备、图、场景和标准效果的关系 | [架构与资源寿命](concepts/architecture.md) |
| 配置 Caors、缓存及可选依赖 | [第三方依赖](guides/third-party-dependencies.md) |

## 开发与验证

- [开发指南](guides/development.md) · [验证与 CI](guides/ci.md) · [文档规范](../DOCUMENTATION_GUIDE.md)
- [设计索引](design/README.md)维护目标契约。[架构决策](decisions/README.md)记录已接受的取舍。
- [路线图](roadmap.md)说明优先级。[实施计划](plans/implementation.md)记录任务与前置条件。
- [公共 API 使用侧评审](plans/public-api-review.md)列出各模块的调用任务、设计差异和验收问题。
- [公共 API 易用性实施提案](plans/public_api_implementation.md)列出版本内开发批次与验收条件。
- [v0.78.0 测试与 CI](versions/v0.78.0.md) · [验收记录](versions/v0.78.0-acceptance.md)
- [测试迁移对照基线](records/testing-baseline.md)
- [v0.78.0 测试体系整理计划](plans/v0.78.0.md)
- [v0.77.1 宿主工具打包修复](versions/v0.77.1.md) · [验收记录](versions/v0.77.1-acceptance.md)
- [v0.77.0 接入说明](versions/v0.77.0.md) · [验收记录](versions/v0.77.0-acceptance.md)
- [v0.77.0 交付计划](plans/v0.77.0.md)汇总公共 API、图诊断和 SDK 验收范围。
- [CI 与发布优化方案](plans/release-ci.md)比较候选快进和合并后验收，列出启用条件。
- [验收记录](records/acceptance.md)列出实际环境、结果和缺口。
- [v0.76.0 交接审计](records/v0.76-audit.md)核对 v0.269 任务、公共入口和发布附件。
- [GPU 性能分析验收](records/gpu-profiling.md)包含跨后端测试、曲线基准和时间线探针。
- [发布流程](guides/release.md) · [版本验收模板](templates/version-acceptance.md) · [变更记录](../CHANGELOG.md)
- [版本与验收](versions/README.md)

使用 0.74.1 及更早版本 SDK 时请查阅[历史版本文档](https://github.com/synchronized/granit/blob/5416b6d21e10ec63f9804a3400130942998dc426/legacy/docs/README.md)。
