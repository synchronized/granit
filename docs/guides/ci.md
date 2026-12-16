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

## 离屏压力测试

按[无窗口设备步骤](build.md#验证无窗口设备)构建安装消费者。原生实机配置注册
`gpu.lifecycle.stress`，可用 `ctest --test-dir <消费工程构建目录> -L stress -V` 单独运行。
长测手动运行。浏览器保持页面在前台，单独指定一种测试模式。

| 批数 | 原生消费者 | 浏览器入口 |
|---|---|---|
| 256 | `lifecycle --live stress` | `lifecycle.html?stress` |
| 4096 | `lifecycle --live stress-long` | `lifecycle.html?stress=long` |

每批交替使用 16×16 或 32×32 RGBA8 纹理，录制九条清屏和回读命令，提交前放弃纹理与视图。
前八条填满队列，第九条须因容量不足被拒绝并保持可重试。宿主推进后重试，核对全部回读
尺寸和透明黑内容。每批须在 30 秒内完成，资源、回读与暂存的逻辑、底层及在途字节均须归零。

每 256 批输出已核对的提交数和资源、回读的底层字节采样峰值，统计范围限于 Granit 记账。
最后另提交八条，放弃回读和未接纳命令，在满载时请求关闭。确认输出依次包含
`stress-close in-flight=8`、`stress-drained` 和 `gpu-live-ok`。退出批次不计入已核对的提交数。
