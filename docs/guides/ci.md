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

## 整幅图像回归

按[实机步骤](build.md#验证无窗口设备)运行安装消费者的 `lifecycle --live` 或浏览器
`lifecycle.html`。常规场景须先看到 `image-regression-ok`，最后看到 `gpu-live-ok`。
单独运行 CTest 的 CPU 用例只验证比较规则。

[参考图](../../tests/packaging/gpu/image_regression.h)用固定轮廓和调色板描述 32×16
RGBA8 离屏图，原点在左上角。两端共用参考值，逐像素比较各通道，允许超差像素数为零。

- 直接光、方向光阴影和透明混合的 RGB 允许相差 1 个量化单位。
- 环境光和色调映射经过多次采样或变换，RGB 允许相差 2 个量化单位。
- Alpha 和全透明背景的全部通道精确匹配。左右轮廓及阴影采样边缘都参与比较。

失败信息给出场景、首个超差像素的坐标、通道、参考值、容差和实际值。
修改基准时先核对几何覆盖、光照和混合预期，再比对两个后端的原始回读并说明变化。
保留独立采样点断言，禁止从本轮输出自动更新基准。
