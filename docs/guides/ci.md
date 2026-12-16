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

## 原生模块基准

[独立消费者](../../tests/packaging/gpu/benchmarks.cpp)使用安装包的公共接口。仅显式打开
`GPU_TEST_BENCHMARKS` 时构建、注册四项串行测试。以下 PowerShell 命令使用默认源码依赖，
将 Granit、Caors 和 CaorsBuild 安装到同一前缀。使用外部 SDK 时可直接指定其安装前缀。

```powershell
cmake --preset windows-clang-release
cmake --build --preset windows-clang-release --target granit_standard
cmake --install build/windows-clang-release --prefix build/bench-sdk
cmake --install build/windows-clang-release/_deps/caors-build --prefix build/bench-sdk
cmake -S tests/packaging/gpu -B build/bench -G Ninja -DCMAKE_CXX_COMPILER=clang++ `
  -DCMAKE_BUILD_TYPE=Release -DBUILD_SHARED_LIBS=ON -DGPU_TEST_BENCHMARKS=ON `
  "-DCMAKE_PREFIX_PATH=$PWD/build/bench-sdk"
cmake --build build/bench --target granit_benchmarks
ctest --test-dir build/bench -L benchmark -V
```

可用 `-R '^benchmark[.]graph$'` 单测一项。每组预热 8 次，随后采 101 次，按升序报告第 51、
96 个样本（P50、P95），单位微秒。使用宿主单调时钟，等待过程包含宿主推进与让出线程。
不把端到端耗时解释为 GPU 时间。比较时保持构建类型、链接方式、驱动和机器负载一致。

| 模块 | 固定输入及计时范围 |
|---|---|
| graph | 冻结定义后重复编译。16 个 4 KiB 缓冲，清零、15 次复制、回读共 17 个 Pass。热执行检查资源复用，分别测准备与录制、提交调用、提交开始到回读可用。 |
| material | 交替修改标准无光照材质的基色。测准备调用、准备开始到就绪、发布。另测相同材质和着色器的管线请求到就绪，允许缓存命中。 |
| scene | CPU 场景含 1024 个无驻留网格的对象，每轮更新 64 个，发布完整快照，单视图产生 512 条 LOD 需求。记录应用、快照、视图、释放前持有时间和快照字节峰值。 |
| transfer | 4 KiB 和 1 MiB 各做串行上传与回读，逐字节校验。上传从录制到完成，回读从录制到数据可用。MiB/s 用单次有效载荷除以中位耗时。暂存与回读预算各 2 MiB，在末次预热的提交后、推进前分别采样。 |

准备、录制等子区间与端到端区间有重叠，不相加。测试检查工作量、结果和关闭状态，
不设跨机器耗时阈值。原生同步轮询不可用于浏览器。
