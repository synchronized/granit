<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Granit contributors -->

# 验证与 CI

在仓库根目录运行。先检查修改直接影响的目标，交付前再按平台、链接方式和使用场景核对。

| 改动 | 本地入口 | 关注点 |
|---|---|---|
| 文档、索引和归档 | 下列 CMake 脚本 | 文件链接、分类索引、新旧入口和版本标签 |
| 资源与生命周期 | `ctest --preset windows-clang-debug -R "granit.gpu.(resource|lifecycle|diagnostics)"` | 身份、保活、失败与关闭 |
| 图与场景 | `ctest --preset windows-clang-debug -R "render_graph|lifecycle"` | 依赖、录制、快照与历史 |
| 公共头、链接和安装 | `ctest --preset windows-clang-debug -R granit.gpu.packaging -V` | 安装包和父工程消费，另跑静态预设 |
| 真实后端 | [实机步骤](build.md#验证无窗口设备) | 分列 Vulkan、浏览器 WebGPU 和注入故障 |
| 桌面查看器 | [示例验证](model-viewer.md) | 启用示例和实机开关，检查离屏像素与窗口呈现 |

```sh
git diff --check
cmake -DGRANIT_SOURCE_DIR=. -P tests/cmake/check_documentation.cmake
```

[Quick Check](../../.github/workflows/quick-check.yml)在 PR 和手动运行时按改动范围选择检查。
[核心构建脚本](../../scripts/check_core.cmake)用于按预设复验。运行远端检查前核对已有结果和授权。
安装消费成功不代表驱动可用。Node、模拟后端及桌面离屏回读不能代替浏览器或真实窗口测试。
交付矩阵见[验收记录](../records/acceptance.md)。
