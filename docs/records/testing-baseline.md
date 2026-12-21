<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Granit contributors -->

# 测试迁移对照基线

[v0.78.0 计划](../plans/archive/v0.78.0.md)的对照版本为 v0.77.1（`1d59e956`）。
下表的名称和路径描述迁移前的入口。具体用例名与断言以该提交为准。

| 原入口 | 保护范围与依赖 | 触发和缺口 |
|---|---|---|
| granit_gpu_contract | 提交 4、图 15、Mock 2、故障 3、诊断 5、资源 12、生命周期 92 | Catch2 共 132 个不同用例，故障与诊断重叠 1 例，单元标签可选，生命周期含多个上层模块 |
| granit_vulkan_retirement | 替换 Vulkan 函数表的 9 例 | 原生单元，真实窗口另验 |
| granit_gpu_progress、caors_async | 静态生产者、异步交付与排空 | 静态实机或浏览器、独立消费，默认共享作业不覆盖 |
| dependencies.host、gpu.packaging | 依赖、拒绝配置、安装迁移、父工程、部署 | 完整预设，内层消费者不能只看外层通过数 |
| isolated 和 parent | consumer、framework、lifecycle、共享 runtime，父工程另验 math | Windows 共享实机开关下分别 8、9 项，均含 surfaces、live、stress、startup |
| shader_tools | host、program、cache、portable，依赖 Slang、Tint、spirv-val | 独立宿主；session_probe 和 slang 绘制另行配置 |
| 桌面 | viewer、ImGui 离屏与窗口、可选 UI 依赖探针 | Weston 或本机；headless 和 shader_program 未由旧桌面脚本构建 |
| Web | 部署后的 lifecycle 页面，真实浏览器和注入故障 | Node 单元不覆盖设备，需 Chrome 复验 |
| profiling、benchmarks | Tracy 会话实验、GPU 基准、图、材质、场景和传输 | 专用采集端或显式开关，普通 PR 不提供采集证据 |
| tests/ci、tests/cmake | 任务选择、清单、来源、发布门禁与文档链接 | PR 文档作业和候选入口 |

## 耗时口径

Windows Clang Release 共享、实机开启。整理前增量执行三次
`ctest --test-dir build/windows-clang-release -L unit --no-tests=error`，
分别为 0.13、0.12、0.12 秒，中位 0.12 秒。以 Catch2 的
`--list-tests --reporter xml` 保存用例名用于迁移比对。

发布日志中的单次 Windows CTest 总计 88.21 秒，packaging 87.91 秒。
其中独立和父工程内层 CTest 各 15.98、16.29 秒，压力各 8.46、8.31 秒。
剩余时间混合了安装、配置、编译与部署，无法从该日志分别归因。
Emscripten packaging 单次 189.64 秒。这些观察值不作为性能阈值或冷构建数据。
