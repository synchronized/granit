<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Granit contributors -->

# 验证与 CI

在仓库根目录运行。先检查修改直接影响的目标，交付前再按平台、链接方式和使用场景核对。

| 改动 | 本地入口 | 关注点 |
|---|---|---|
| 文档、索引和归档 | 下列两项检查 | 文件链接、标题锚点、预设、分类索引、新旧入口和版本标签 |
| 资源与生命周期 | `ctest --preset windows-clang-debug -R "granit.gpu.(resource|lifecycle|diagnostics)"` | 身份、保活、失败与关闭 |
| 图与场景 | `ctest --preset windows-clang-debug -L "^(render_graph|rendering)$"` | 依赖、录制、快照与历史 |
| 公共头、链接和安装 | `ctest --preset windows-clang-debug -R granit.gpu.packaging -V` | 安装包和父工程消费，另跑静态预设 |
| 真实后端 | [实机步骤](build.md#验证无窗口设备) | 分列 Vulkan、浏览器 WebGPU 和注入故障 |
| Web 查看器 | [浏览器回归](../../examples/model_viewer/README.md#查看器回归) | 用真实 Chrome 检查头盔像素、缩放、加载中取消和退出排空 |
| 桌面查看器 | [示例验证](../../examples/model_viewer/README.md) | 启用示例和实机开关，检查离屏像素与窗口呈现 |

```sh
git diff --check
cmake -DGRANIT_SOURCE_DIR=. -P tests/cmake/check_documentation.cmake
python -m unittest discover -s tests/ci -p test_documentation.py
```

### 按职责选择

- `ctest --preset windows-clang-debug -L unit --no-tests=error` 运行所有单元。
  同时加 `-L gpu`、`-L render_graph`、`-L rendering` 或 `-L standard` 中的一项缩小范围。
  例如 `-L unit -L shadow` 只验证标准阴影。图像比较器测试用 `-L image_regression`。
- 启用示例后使用 `-L examples`，宿主工具独立构建目录使用 `-L shader_tools`。
  `-L packaging` 验证安装和父工程，`-L stress` 自动准备安装树且只跑一次压力。
  压力要求启用原生实机选项。子工程的标签只对该子工程的 CTest 有效。
- 桌面作业核对每个 Catch2 契约恰好归入一组，执行宿主工具、会话、Shader Program、
  三个无窗口示例、Viewer 和 ImGui。独立编译性能基准和 Tracy 时间线探针。
  采集端、浏览器和外部 Slang 交接样本仍按专项验证，不能由编译结果推断。
- 后端共用场景见 `tests/backends/common/`，图像预期值见 `tests/regression/rendering/`。
  手动推进使用可控事件，原生实机轮询设截止时间，浏览器把控制交还事件循环。

Windows 和 Web 作业复用 [caors-ci v0.1.1](https://github.com/synchronized/caors-ci/tree/v0.1.1)
的工具链 Action，按完整提交固定。升级时同步核对 [Core](../../.github/workflows/core.yml)
与 [Shader 工具链](../../.github/workflows/package-shader-toolchain.yml) 的引用。

- Windows SDK 使用 MSVC 14.41，运行器缺少时允许安装。Shader 工具链选用已安装的
  最新 x64 工具集，按实际版本隔离 Tint 缓存。
- Web 使用 Emscripten 5.0.6，Action 校验 SDK 后仅在默认分支写入缓存。
  PR 未命中时仍可安装，升级后可先在主线手动运行 Web 预热。预设读取导出的 `EMSDK`。
- Linux SDK 保留包含 Vulkan、Mesa、Wayland 和 Xvfb 的固定镜像。

Core 通过[归档准备步骤](../../.github/actions/core-archives/action.yml)按运行器系统和
[源码清单标识](third-party-dependencies.md#core-归档缓存)精确恢复依赖。
命中时逐项核验，缺失或损坏会中止。未命中时准备并核验归档，仅默认分支可保存。
同一矩阵只允许 Linux Clang 共享、Windows MSVC 共享和 Web 各写入对应缓存。
PR、其他分支和标签不写入，SDK Candidate 的安装与独立消费检查照常执行。

[Quick Check](../../.github/workflows/quick-check.yml)在 PR 和手动运行时按改动范围选择检查。
同一 PR 更新时取消过时的快速检查。所有 PR 运行差异、文档、规范锁文件和交付脚本测试。
[分类脚本](../../scripts/ci_scope.py)按目标与来源提交的共同祖先计算累计差异，
重命名检查新旧路径，混合变更取并集。固定汇总作业 `required` 核对所选作业的结果。
配置分支保护前应先核实该汇总检查实际运行和失败传播。

| 改动 | 自动增加的检查 |
|---|---|
| 仅更新工程版本号，可同时更新发布文档 | 文档作业追加版本与发布门禁 |
| 普通实现和测试 | Linux Clang 共享构建与单元测试，GPU 共用代码追加 Web |
| WebGPU 后端 | Emscripten 完整单配置 |
| 公共头、依赖、安装和主要 CI 脚本 | Linux Clang 动静态、Windows MSVC 共享和 Emscripten 安装消费 |
| 示例源码与测试、Shader Tools、ImGui、性能探针 | Linux 共享完整测试及桌面检查 |
| 后端共用场景、图像回归、压力 | 跨平台消费及桌面检查 |
| 未归类路径 | Linux 共享和 Emscripten 完整单配置 |

自动检查比较共同祖先和来源提交的 `cmake/granit_version.cmake`。仅当唯一的
`GRANIT_PROJECT_VERSION` 赋值只改动三段版本数字，且其他变更仅限根 README、
CHANGELOG 和 `docs/` 下的 Markdown 时，才跳过平台构建。文档作业用新版本执行
[发布门禁](../../scripts/check_release_docs.cmake)，核对 CMake 工程版本、版本页和变更记录。
修改版本脚本逻辑、增删文件本身或混入源码时仍按完整构建输入处理。
手动指定的检查范围和冻结提交的 [SDK Candidate](release.md) 验收保持不变。

示例 README、`cmake/README.md`、`tests/cmake/check_documentation.cmake` 和
`tests/ci/test_documentation.py` 单独变更只运行文档检查。混合改动仍合并源码检查范围。
根工程、库和测试的 CMake 入口、宿主包安装配置、Shader Tools 公共头、
Caors 版本锁、自举和消费校验、Slang 与 SPIR-V 依赖脚本、Tint 工具链和 ImGui 构建模块
在跨平台消费之外追加 Linux 桌面专项，覆盖实际宿主工具和示例。
手动 `headers` 走跨平台消费，`core` 走 Linux 共享完整配置。纯文档无需另外派发
Documentation。含 Shader Tools 的变更还需按[宿主工具指南](build.md#宿主着色器工具)
独立验收，普通运行库构建不启用该目标。PR 作业默认检出临时合并提交。
发布验收按[候选流程](release.md)单独核实 SHA。

[Granit Core](../../.github/workflows/core.yml)可手动选择单个 Release 预设，也由快速检查和
平台工作流复用。各平台在独立作业中运行
[核心构建脚本](../../scripts/check_core.cmake)。本地可用以下命令复验。

```sh
cmake -Dpreset=windows-clang-release -P scripts/check_core.cmake
```

运行远端检查前核对已有结果和授权。
安装消费者与父工程的 lifecycle 同时编译直接等待路径。桌面普通实机用例和浏览器的
普通、双窗口用例须先完成协程读回，输出 `async-gpu-ok` 后才报告 `gpu-live-ok`。
安装消费成功不代表驱动可用。Node、模拟后端及桌面离屏回读不能代替浏览器或真实窗口测试。
交付矩阵见[验收记录](../records/acceptance.md)。

## 桌面安装消费者

[Linux](../../.github/workflows/linux.yml) 的 `validation=desktop` 单独运行 Clang 共享 Release
与桌面消费者，`native` 也覆盖该项。PR 快速检查不启动 Weston。作业使用
[独立检出](../../.github/workflows/core.yml)，无需旧版着色器工具链。

在仓库的 Linux CI 镜像中可以按以下步骤复验。使用镜像内的 Weston 和 Mesa 软件驱动，
需要 Vulkan 1.3 及可用的 Wayland WSI。脚本创建单独的运行目录并在退出时停止 Weston。

```sh
cmake -Dpreset=linux-clang-release -P scripts/check_core.cmake
bash scripts/check_wayland.sh
```

[桌面脚本](../../scripts/check_desktop.cmake)要求根工程通过源码依赖构建 Caors。
它合并安装并迁移 Granit 和 Caors，检查两个消费工程实际解析的三个包路径。
[查看器](../../examples/model_viewer/README.md)只复制示例及四个依赖模块。ImGui 独立消费者检查绘制转换、
错误处理和真实离屏像素。Windows Clang 共享 Release 构建完成后使用
`cmake -Dpreset=windows-clang-release -P scripts/check_desktop.cmake`。缓存完整时
可在 `-P` 前加 `-Doffline=ON`。

Linux 的 `viewer.present` 必须单独运行并输出 `viewer-dual-present-ok`。
`imgui.live` 检查 `imgui-pixels-ok`、`forward-pixels-ok` 与 `gpu-live-ok`。
脚本另在 Xvfb 中单独运行 `imgui.live.surfaces`，由宿主通过 `surface_source::xcb` 提供窗口。
检查 `multi-window-ok`、`swapchain-ok`、`window-draw-ok`、`xcb-borrow-ok` 和
`surface-pair-ok`。软件驱动上的窗口测试不能证明硬件设备丢失或硬件驱动的行为。

Linux 桌面作业在构建测试库时启用 `GRANIT_GPU_TEST_RETIREMENT_TRACE`。
本地在 Vulkan 构建中设置 `-DBUILD_TESTING=ON -DGRANIT_GPU_TEST_RETIREMENT_TRACE=ON`，
重建后运行 `granit_viewer_tests` 的 `--present-smoke`。只依据实际成功的后端调用区分两条路径。

- `retire-queue-idle-ok` 表示基础路径等待呈现队列空闲成功。
- `retire-release-ok` 表示取消的图像已显式归还，`retire-present-fence-ok` 表示
  旧代待处理图像的呈现 Fence 已就绪。两者均注明 KHR 或 EXT 和图像索引。

还须检查双窗测试通过及进程正常结束。日志不表示用户看到了某帧。此开关默认关闭，
只用于验收构建，不能把开启日志的库当作正式发行候选。

## 整幅图像回归

按[实机步骤](build.md#验证无窗口设备)运行安装消费者的 `lifecycle --live` 或浏览器
`lifecycle.html`。常规场景应依次输出 `alpha-transition-ok`、`image-regression-ok`
和 `gpu-live-ok`。
单独运行 CTest 的 CPU 用例只验证比较规则。

[参考图](../../tests/regression/rendering/image_regression.h)用固定轮廓和调色板描述 32×16
RGBA8 离屏图，原点在左上角。两端共用参考值，逐像素比较各通道，允许超差像素数为零。

- 直接光、方向光阴影和透明混合的 RGB 允许相差 1 个量化单位。
- 环境光和色调映射经过多次采样或变换，RGB 允许相差 2 个量化单位。
- Alpha 和全透明背景的全部通道精确匹配。仅透明混合场景的左侧轮廓有两份整图基准。
  两层 0.5 最终量化为 191，若源先量化到 128 则合成为 192。同一轮廓必须全部一致。
  右侧遮挡、背景和浮点附件的后处理用例仍各用单一基准。左右轮廓及阴影采样边缘都参与比较。

失败信息给出场景、首个超差像素的坐标、通道、参考值、容差和实际值。
修改基准时先核对几何覆盖、光照和混合预期，再比对两个后端的原始回读并说明变化。
保留独立采样点断言，禁止从本轮输出自动更新基准。

## 离屏压力测试

按[无窗口设备步骤](build.md#验证无窗口设备)构建安装消费者。
根工程 `granit.gpu.stress` 只运行本轮安装消费者的压力用例。内层原生实机配置注册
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

[独立消费者](../../benchmarks/rendering.cpp)使用安装包的公共接口。仅显式打开
`GPU_TEST_BENCHMARKS` 时在原生平台构建、注册七项串行测试。以下 PowerShell 命令使用默认源码依赖，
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
96、100 个样本（P50、P95、P99），单位微秒。使用宿主单调时钟，等待过程包含宿主推进与让出线程。
不把端到端耗时解释为 GPU 时间。比较时保持构建类型、链接方式、驱动和机器负载一致。

| 模块 | 固定输入及计时范围 |
|---|---|
| graph | 冻结定义后重复编译。16 个 4 KiB 缓冲，清零、15 次复制、回读共 17 个 Pass。热执行检查资源复用，分别测准备与录制、提交调用、提交开始到回读可用。 |
| material | 交替修改标准无光照材质的基色。测准备调用、准备开始到就绪、发布。另测相同材质和着色器的管线请求到就绪，允许缓存命中。 |
| batch | 64 个已发布的五贴图实例。按批计准备调用与准备至全部发布，验证旧快照和未更新实例的绑定。 |
| forward | 同一几何的 32 个不透明对象，分别测按材质分组、交替材质、单材质交替镜像。记录请求调用和请求至就绪。 |
| skin | 1000 和 10000 个全可见蒙皮实例，测快照、可见性、绘制列表、请求构造和 Forward 准备。 |
| scene | CPU 场景含 1024 个无驻留网格的对象，每轮更新 64 个，发布完整快照，单视图产生 512 条 LOD 需求。记录应用、快照、视图、释放前持有时间和快照字节峰值。 |
| transfer | 4 KiB 和 1 MiB 各做串行上传与回读，逐字节校验。上传从录制到完成，回读从录制到数据可用。MiB/s 用单次有效载荷除以中位耗时。暂存与回读预算各 2 MiB，在末次预热的提交后、推进前分别采样。 |

skin 共享单三角形网格、材质和两个 41 关节姿态，逐实例插值。姿态上传在计时区间外。
`snapshot` 测独立快照创建。另用持久场景逐帧更新全部变换、包围体和姿态，
分别测 `apply` 和 `publish`，保留上一版至新快照发布成功。输入填充与旧版释放不计时。
`forward` 从收集绘制列表到同队列提前交付，包含 `collect` 和 `begin`，不计绘制、阴影和呈现。
`caors_allocations_p50` 是各区间内 Caors 默认堆分配次数的中位数，含同一 Runtime
其他线程的默认堆分配，不含独立的标准库和驱动分配。

forward 使用[共享场景](../../tests/support/forward_scene.h)。对象列表与材质发布在计时区间外。
`begin` 包含连续分批和实例数据准备。`to_ready` 从同一起点计至全部管线就绪，
不执行绘制。每次保留上一帧结果直到新请求完成。每组的 `first_ready_ns` 取第一次请求，
三个场景共享设备，不能视作三个冷启动。模拟设备单独统计后端创建次数。

material 还测量五贴图槽全部绑定的标准材质。首次贴图准备到发布单列，设备已经打开。
`mapped.current` 只读取已发布快照。`repeat` 重复准备同一实例，`shared` 在 16 个共享贴图的
实例间轮转，每个样本只准备一个实例。`replace` 每次替换基色纹理，编辑在计时区间外。
`prepare` 只计调用，`to_publish` 从同一起点计到发布结束，包含轮询、提交和等待。
每个样本都保留上一快照至比较结束，`changed_groups` 和 `changed_layouts` 分别统计
新旧公开句柄不同的次数，不能推断驱动创建对象的次数。

[batch](../../benchmarks/material_batch.cpp) 单列首批 64 个实例从准备至发布的耗时。
`shared` 测一次准备一个共享实例的成本，`distinct` 对共享相同视图和采样器的 64 个实例
全部重新准备。两组都不修改参数。`rebuild` 和 `partial` 每次只交换前 4 个实例的基色视图，
分别准备全部 64 个和变更的 4 个。编辑、旧快照核对与释放在计时区间外。每轮推进所有
未发布的候选，不逐个阻塞。只验证绑定，不上传纹素或绘制。报告中的绑定变化总数不含预热。

Emscripten 消费工程开启同一选项后，基准只构建 `material_batch` 目标。
交叉编译时可用 `-DCaorsBuild_DIR=<SDK>/lib/cmake/CaorsBuild` 指定宿主配置。
在输出目录提供只含 `<script src="material_batch.js"></script>` 的 HTML 页面，
用 `python -m http.server 8000 --bind 127.0.0.1` 从该目录提供页面和 Wasm。
在支持 WebGPU 的浏览器从 localhost 打开，保持前台，保存控制台日志，确认末尾出现
`material-batch-ok`。事件循环请求间隔为 1 毫秒，实际间隔受浏览器调度影响。
原生采集脚本的 `verify_batch` 和 `verify` 可分别核对日志及每行原始样本。

transfer 还用 4 KiB 缓冲测量请求至就绪、一次公开检查、清零命令提交、释放所有者和
释放后至退休。最后一个区间包括宿主推进、等待完成及确认在途字节归零、底层字节回到初值。
这些是宿主可观察的耗时，无法单独推断驱动释放时间、物理分配次数或显存峰值。

[多轮采集](../../benchmarks/collect.py)每轮为每个模块启动一个进程。使用新的结果目录，
传入实际 SDK 提交与配置、设备和驱动信息。未知条件明确填 unknown。下面的环境变量由调用方设置。

```powershell
python benchmarks/collect.py build/bench/granit_benchmarks.exe build/results/run01 `
  --rounds 3 --sdk "$env:SDK_ID" --driver "$env:GPU_DRIVER"
```

每个日志记录编译器、配置、链接类型和后端。`samples_ns` 按采样顺序保存整数纳秒。
采集器从副本按最近秩重算分位数，校验样本数量和每个模块的区间数。
`environment.json` 记录系统、架构、程序摘要及传入条件。失败轮次保留日志，
禁止覆盖已有目录。保留整个目录并关联该次提交，不能只保存分位数。

准备、录制等子区间与端到端区间有重叠，不相加。测试检查工作量、结果和关闭状态，
不设跨机器耗时阈值。原生同步轮询不可用于浏览器。

## 安装迁移和运行目录

按[实机步骤](build.md#验证无窗口设备)运行 `granit.gpu.packaging`，加 `-V` 查看本次
`consumer-check/deploy-<标识>` 的准确路径。原生共享、静态与浏览器构建分开运行。

- [打包检查](../../tests/packaging/check_gpu_core.cmake)安装 Granit 后迁移前缀。
  由本次构建提供 Caors 时也迁移它。外部预装的 Caors 保持调用方路径。
  独立消费工程复制到 `fixture`，在 `isolated` 构建，禁用 CMake 用户和系统包注册表。
  `parent` 另测源码子工程。共享 Caors 配置由宿主和插件比较同进程错误域地址。
- [部署检查](../../tests/packaging/deployment.cmake)检查导出路径和非空许可文件。
  桌面部署探针、生命周期程序、`shaders/` 下两份归档及配置需要的宿主、插件和运行库。
  在部署目录内启动程序。Windows 子进程的 PATH 只含系统目录，Linux 清除
  LD_LIBRARY_PATH，依靠程序相对路径加载。仍需系统运行环境和显卡驱动。
- Web 运行目录只含 `lifecycle.html`、`lifecycle.js` 和 `lifecycle.wasm`。
  CTest 核对文件集合，浏览器实测需另行记录。运行目录用于验证加载，不能直接作为发行包。

### 独立复核候选 SDK

常规脚本检查导出文件中的原路径。完全隔离复验需在生产源码、缓存和构建目录不可见的
另一台机器或干净作业执行。在验证端使用同提交的测试夹具，准备 Ninja、匹配的本机工具链和
[同轮 SDK、外置清单与可信清单摘要](release.md#单个-sdk-离线复核)。
在仓库根目录运行[隔离脚本](../../tests/packaging/isolated.cmake)，指定全新工作目录。

```powershell
$preset = "windows-msvc-release"
cmake "-Darchive=inputs/granit-$preset.tar.gz" -Dmanifest=inputs/release-manifest.json `
  "-Ddigest=$env:MANIFEST_SHA256" "-Dpreset=$preset" "-Dwork=build/verify/$preset" `
  -Dcompiler=clang++ -P tests/packaging/isolated.cmake
```

Linux 选择同 ABI 的编译器和对应预设。Web 使用 `emscripten-release`，
将 compiler 参数换为指向 Emscripten.cmake 的 `-Dtoolchain=...`，预置匹配的 Port。
脚本校验归档后解包到 A，改名为 B，核对 Granit 与 Caors 都从 B 解析。
运行 CTest 并安装后，移走 B、测试夹具和消费构建树，再从 deploy 运行原生程序。
Web 仅检查部署文件集，还需[用浏览器运行](build.md#验证无窗口设备)并记录实际输出。
工作目录保留各阶段结果，复验请另选新目录。
