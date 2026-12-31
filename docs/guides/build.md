<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Granit contributors -->

# 构建与安装

## 环境要求

- CMake 3.23 或更高版本。
- 支持 C++20 的编译器：MSVC、Clang 或 GCC。
- Ninja 或 Visual Studio 2022。
- 根工程通过 CaorsBuild 缓存 Vulkan-Headers 1.4.350 和 Volk 1.4.350，编译 Granit 不要求安装完整 Vulkan SDK。
- 运行 Vulkan 后端仍需要操作系统中可用的 Vulkan loader 和显卡驱动。

## 从 v0.76.0 迁移到当前开发版

按以下顺序升级，避免将旧头文件、旧静态库或旧着色器制品混入新构建。

1. 开发期使用同一提交的源码。正式发布后按下节接入源码包，内部验收 SDK 不作为下载入口。
   父工程统一选择 Caors 0.24.0 或同一小版本的更新补丁，重编宿主和插件，动态部署时共用一份运行库。
2. 将渲染层的 `float2/3/4` 数组别名改为 `caors::vec2/3/4`，检查数组专属操作。
   顶点格式和着色器字节布局保持原契约。
3. 用配套的[宿主着色器工具](#宿主着色器工具)从 Slang 重建阶段制品和程序库，
   含矩阵的阶段使用 v3，其他阶段使用 v2。同步更新嵌入的头文件、缓存和独立资源。
   不要直接修改旧制品的版本号。
4. 先按[0.81.0 迁移说明](../versions/v0.81.0.md#接入与升级)为旧参数分配稳定 GUID。
   材质模板创建改用 [material_template_desc](../reference/rendering.md#材质发布)。
   保留显式发布时机，或使用 `try_publish` 在候选就绪时发布。
5. 自定义裁剪将原 `view` 改成 `visibility`，调试绘制的同名枚举改成 `debug_visibility`。
   需要[通用视图](../reference/rendering.md#相机与视图)时引入 `<granit/rendering/view.h>`，
   传入快照、相机和输出尺寸。检查 `frame.scene_view` 的类型和尺寸。
6. 在新构建目录验证[独立消费](../../examples/headless/README.md#从安装包构建)。MSVC 配合 Ninja 时，
   配置和构建应使用相同语言与代码页。若链接器仍查找旧签名，用 `ninja -C <目录> -t deps`
   检查相关对象是否记录了公共头依赖。依赖缺失时另选空目录重新配置、构建和安装。

## 使用发布源码包

从采用[源码发布流程](release.md)的版本下载 `granit-X.Y.Z.tar.gz`，按该版本清单
核对摘要后解包。归档根目录 `granit/` 包含 CMake 工程、许可、公共头和源码。
v0.76.0 仍使用[该版本的二进制包](../versions/v0.76.0.md)。

复现 [v0.86.0 预发布](https://github.com/synchronized/granit/releases/tag/v0.86.0)
时，选择发布附件 `granit-0.86.0.tar.gz`，按[交付复核](../records/v0.86-audit.md#固定输入)
核对 SHA256。该包锁定 Caors 0.20.1 和 CaorsBuild 0.2.2，与下文的开发分支版本不同。
GitHub 自动生成的源码快照和验收用 SDK 不能替代这份归档。

父工程可直接消费解包目录，复用[宿主的 CaorsBuild 和 Caors](third-party-dependencies.md)。
宿主与插件应链接同一共享运行库。

```cmake
set(GRANIT_BUILD_RUNTIME ON)
set(GRANIT_BUILD_SHADER_TOOLS OFF)
add_subdirectory(granit)
target_link_libraries(app PRIVATE granit::standard)
```

独立构建需关闭测试。预设、示例、测试与依赖缓存不随精简包分发，
离线时需事先准备 CaorsBuild 和所选平台的依赖缓存。Web 仍需 Emscripten 和 Port。

```sh
cmake -S granit -B out -G Ninja -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=OFF
cmake --build out
cmake --install out --prefix sdk
```

从 0.77.1 起，可在解包目录独立构建宿主编译器。0.77.0 的精简包遗漏了
`tools/shader_compiler`，使用该路径请升级。宿主需准备Slang SDK
或使用支持自动下载的平台。交叉编译时单独使用本机工具链。

```sh
cmake -S granit -B host -G Ninja -DCMAKE_BUILD_TYPE=Release \
  -DGRANIT_BUILD_RUNTIME=OFF -DGRANIT_BUILD_SHADER_TOOLS=ON -DBUILD_TESTING=OFF
cmake --build host --target granit_shader_compiler
```

## 使用预设

```sh
cmake --list-presets
cmake --preset windows-clang-debug
cmake --build --preset windows-clang-debug
ctest --preset windows-clang-debug --output-on-failure
```

Windows 静态库使用 `windows-clang-static-debug`。Linux 可使用 `linux-clang-debug`。
切换时请同时替换配置、构建和测试命令中的名称。

## 选择源码入口

四个运行库目标及安装组件见[组件与公共入口](../reference/modules.md)。
根 preset 写入 `build/<preset>`，配置、构建和测试使用同名 preset。
[构建模块索引](../../cmake/README.md)说明各入口如何复用依赖和安装导出。

库和命令行工具统一从仓库根目录配置。独立构建时至少开启一个库开关。

| 源码入口 | 目标与开关 |
|---|---|
| 根目录独立配置 | 默认构建四个运行库。原生平台可加 `-DGRANIT_BUILD_SHADER_TOOLS=ON` 同时构建宿主工具 |
| 父工程 `add_subdirectory` 引入根目录 | 复用父工程依赖。引入前可用普通变量设置下述两个组件开关，测试和示例保持关闭 |
| [独立宿主工具](#宿主着色器工具) | `-DGRANIT_BUILD_RUNTIME=OFF -DGRANIT_BUILD_SHADER_TOOLS=ON`，构建宿主库和命令行编译器 |

`GRANIT_BUILD_RUNTIME` 默认开启，`GRANIT_BUILD_SHADER_TOOLS` 默认关闭，至少开启一个。示例依赖运行库。只构建宿主工具时不解析图形后端，
也不注册运行库测试。交叉编译使用两个构建目录，宿主目录用本机编译器，目标目录关闭宿主工具。

桌面根工程将可执行程序和 Windows 运行时 DLL 放在构建目录的 `bin/` 下。
多配置生成器使用 `bin/<配置名>/`。显式指定的 `CMAKE_RUNTIME_OUTPUT_DIRECTORY`
和父工程的目录设置优先。此约定不改变安装路径。

桌面根工程可用 `-DGRANIT_BUILD_EXAMPLES=ON` 构建
[无窗口示例](../../examples/headless/README.md)和 [Model Viewer](../../examples/model_viewer/README.md#从根工程运行)。默认关闭，作为子工程时不自动构建示例。
Web 仅构建[浏览器查看器](../../examples/model_viewer/README.md#浏览器-webgpu)，
根工程在单独的宿主构建目录生成 WebGPU 着色器，也可用 `GRANIT_STANDARD_SHADER_HEADER`
直接提供预生成头。交叉编译保持 `GRANIT_BUILD_SHADER_TOOLS=OFF`。

## 构建 GPU Core

只编译 GPU 时，从根目录配置后运行 `cmake --build build/gpu --target granit_gpu`。
安装整个 SDK 前仍需构建全部运行库。旧入口见[0.80.0 迁移指南](migrate-0.80.0.md)。

根目录按所选目标初始化[依赖入口](../../cmake/dependencies/granit.cmake)。
最外层加载 CaorsBuild 0.3.0，配置缓存并锁定源码。可用 `CaorsBuild_DIR` 指定已安装的工具；
未提供时按 SHA256 校验并解包。下面用空缓存联网配置，再用同一缓存离线独立构建。

```sh
cmake -S . -B build/gpu -G Ninja -DCMAKE_BUILD_TYPE=Release \
  "-DCAORS_BUILD_CACHE_DIR=$PWD/build/cache" -DBUILD_SHARED_LIBS=ON
cmake --build build/gpu
ctest --test-dir build/gpu --output-on-failure
cmake -S . -B build/offline -G Ninja -DCMAKE_BUILD_TYPE=Release \
  "-DCAORS_BUILD_CACHE_DIR=$PWD/build/cache" -DCAORS_BUILD_OFFLINE=ON
cmake --build build/offline
cmake --install build/gpu --prefix build/gpu-sdk
# 仅当使用自动构建的 Caors 时，另行安装其 SDK
cmake --install build/gpu/_deps/caors-build --prefix build/caors-sdk
```

缓存根必须为绝对路径，默认 `vendor/cache`。锁超时由 `CAORS_BUILD_LOCK_TIMEOUT` 指定，
默认 300 秒。兼容 `GRANIT_DEPENDENCY_SOURCE_CACHE_DIR` 和 `GRANIT_DEPENDENCY_OFFLINE`。
离线需保留工具归档及实际启用依赖的缓存，缺失时配置失败。
桌面构建还需要 Vulkan 和 SPIR-V 的四个[源码归档](third-party-dependencies.md#依赖来源)。
独立 Shader Tools 只需要其中两个 SPIR-V 归档。切换来源或链接方式请使用新构建目录。

GPU Core 私有使用 Platform 和 Containers，Diagnostics 仅用于契约测试。
详见[安装边界](../design/caors-integration.md#设备接口的安装边界)。
以下命令运行 CPU 提交契约、模拟队列、故障注入、诊断、资源与设备寿命测试。

```sh
ctest --test-dir build/gpu -R "^granit\.gpu\.(submission|mock|fault|diagnostics|resource|lifecycle)$" --output-on-failure
```

仅构建库时加 `-DBUILD_TESTING=OFF` 即可跳过测试依赖。作为子项目接入时不加载这些测试。

父工程先加载 CaorsBuild、调用 `caors_configure_dependencies` 配置缓存，
用 `caors_declare_dependency` 锁定源码并提供 `caors::caors`，再调用
`add_subdirectory(path/to/granit gpu)`。Granit 复用已有工具和组件，只提供目录默认值。
宿主和插件应共用一个共享 Caors，Windows 应将同一份 DLL 部署到宿主程序目录。
Linux 共享版安装的 Granit GPU 使用 `$ORIGIN` 查找同目录的 Caors。
宿主和插件也需配置各自的运行库搜索路径。若两个 SDK 分开安装，启动时可仅为该进程
将 Caors 的共享库目录加入 `LD_LIBRARY_PATH`。同目录部署示例见
[独立消费者](../../tests/packaging/gpu/CMakeLists.txt)。

独立构建精确使用 Caors 0.24.0。可通过 `caors_DIR` 指定安装包目录。
未找到 SDK 时从[锁定的发布附件](../../cmake/dependencies/caors_pin.cmake)构建。
作为子工程时，父工程可直接提供目标，或只锁定 `caors` 让 Granit 引入。
后者不会自动搜索系统 SDK。子工程接受 `0.24.0 <= 版本 < 0.25.0`。
安装包要求与构建时的版本和链接模式一致。
`GRANIT_CAORS_SOURCE_DIR` 可显式指定该运行库源码，优先于自动查包。
安装 Granit 不会安装 Caors。根 CI 的 `scripts/check_core.cmake` 使用相同入口。

使用前面联网构建产生的缓存和工具，可单独验证宿主从源码提供运行库的路径。
该测试关闭 Caors 查包，比较宿主与插件的错误域地址。
换用新构建目录并加 `-DHOST_LOCK_ONLY=ON` 可验证宿主只声明源码的路径。

```sh
cmake -S tests/packaging/gpu -B build/host-source -G Ninja -DCMAKE_BUILD_TYPE=Release \
  "-DGPU_SOURCE=$PWD" "-DMODULES=$PWD/build/caors-sdk/lib/cmake/CaorsBuild" \
  "-DHOST_CACHE=$PWD/build/cache" -DBUILD_SHARED_LIBS=ON -DCHECK_MATH=ON
cmake --build build/host-source
ctest --test-dir build/host-source --output-on-failure
```

以下是平台和链接选项。

- Windows、Linux 选 Vulkan，从统一缓存获取 Vulkan-Headers 和 Volk。默认共享，显式
  `-DBUILD_SHARED_LIBS=OFF` 选择静态库。
- 浏览器用 `emcmake cmake` 替换配置命令中的 `cmake`，指定新的构建目录。
  两个工程使用同一目标工具链。Web 仅允许静态库，Caors 选择 `STATIC`，使用 Emscripten 的 emdawnwebgpu Port，离线构建前须预置该 Port。
- `GRANIT_GPU_BACKEND` 默认按目标平台选择。可显式指定 `AUTO`、`VULKAN` 或 `WEBGPU`。
  选错平台或指定 `OFF` 时配置失败。无须 SDL3 或 Shader Tools。

共享 Core 要求共享 Caors。静态单宿主可使用静态 Caors。Windows 运行程序时需确保
所用 DLL 在程序目录或明确配置的加载路径中。安装消费者把两个安装前缀加入 `CMAKE_PREFIX_PATH`，然后使用下列入口。父工程直接链接相同目标。

```cmake
find_package(Granit CONFIG REQUIRED)
target_link_libraries(app PRIVATE granit::gpu)
```

C++20 调用方包含 `<granit/gpu/backend.h>`，通过 `granit::gpu::compiled_backend()`
查询库的编译选择。`runtime_version_matches()` 只比较 Caors 运行库与头文件版本。结果为 `backend::vulkan` 或 `backend::webgpu`，不表明驱动或适配器可用。
[独立消费者](../../tests/packaging/gpu/main.cpp)演示了如何检查结果。

渲染图直接链接 `granit::render_graph`。几何、材质与场景由可选安装组件提供，
`granit::rendering` 传递 Caors Math 的 GLM 配置。仅请求该组件不会加载标准效果。

```cmake
find_package(Granit CONFIG REQUIRED COMPONENTS rendering)
target_link_libraries(app PRIVATE granit::rendering)
```

使用标准材质、Forward、Canvas 或 ImGui 适配器时，请求 `standard` 组件。
它传递通用框架依赖。两层都是静态库，GPU 继续按所选模式链接。

```cmake
find_package(Granit CONFIG REQUIRED COMPONENTS standard)
target_link_libraries(app PRIVATE granit::standard)
```

请使用干净的安装前缀。标准材质包含
`<granit/standard/material/surface.h>`，Forward 配方包含
`<granit/standard/forward/forward.h>`，着色器包含路径为 `granit/standard/slang/`。
通用头路径和 C++ 命名空间保持不变。具体目录见[目标布局](../design/architecture.md#目标目录与实际依赖)。

### 验证无窗口设备

包含 `<granit/gpu/device.h>`，仅链接 `granit::gpu` 即可使用公开的 Caors 结果类型。
[调用流程](../design/gpu/device-api.md)说明事件推进和退出责任。
[消费者源码](../../tests/backends/common/lifecycle.cpp)同时用于父工程和迁移安装检查。
正常的真实设备路径需要动态渲染（Vulkan）和计算支持，覆盖[离屏绘制与计算](../records/device.md#048-无窗口验收)。
启动退出和丢失注入路径单独检查清理，不执行完整的内容比较。

- Vulkan 构建可用 `ctest --test-dir build/gpu -R "granit.gpu.(vulkan.retirement|lifecycle)$" --output-on-failure`
  检查交换链退休与故障传播。前者通过[可控函数表](../../tests/backends/vulkan/retirement.cpp)
  运行实际取得、呈现和退休代码，后者检查设备与实例的关闭状态。两者均不需要窗口或驱动。
  实机结果须另列驱动支持的路径，基础交换链通过不能证明增强路径可用。
- 普通 `granit.gpu.packaging` 执行不依赖 GPU 的取消与关闭。Node 只验证这部分生命周期。
- 原生使用已有 Vulkan 1.3 基线和支持图形、计算的通用队列。配置 GPU Core 时加
  `-DGRANIT_GPU_TEST_LIVE=ON` 后构建，再运行
  `ctest --test-dir build/gpu -R granit.gpu.packaging -V`。检查父工程和安装包的 `gpu.lifecycle.live` 与
  `gpu.lifecycle.startup`，另用 `ctest --test-dir build/gpu -L stress -V` 运行[压力测试](ci.md#离屏压力测试)。静态配置另跑 `granit.gpu.progress`。可在当前终端为进程设置
  `VK_INSTANCE_LAYERS=VK_LAYER_KHRONOS_validation` 和 `VK_LOADER_DEBUG=layer,error`，
  从 Loader 输出确认验证层实际加载并检查错误。
- [着色器故障注入](../../tests/backends/internal/shader_fault.cpp)在仓库内独立运行。
  桌面启用 `GRANIT_GPU_TEST_LIVE` 后执行
  `ctest --test-dir build/gpu -R granit.gpu.shader_fault --output-on-failure`。
  Web 构建从 `tests/` 构建目录提供 HTTP 服务，打开 `shader_fault.html`，
  应看到 `gpu-live-ok`。同时检查错误模块、相邻有效模块与关闭排空。
- Windows 实机模式还运行 `gpu.lifecycle.surfaces`。额外指定
  `-DGRANIT_GPU_TEST_SDL3_DIR=<包含 SDL3Config.cmake 的目录>` 可同时验证
  [SDL3 宿主](../design/gpu/presentation-api.md#060-可选-sdl3-适配)（测试使用 SDL 3.4）。
  `consumer-check/sdl-installed` 和 `consumer-check/sdl-parent` 各自构建，保留原有
  Win32 消费者。清空该缓存变量即可关闭附加测试。
- Web 构建完成并运行打包测试后，在日志所示的 `consumer-check/deploy-<标识>` 目录执行
  `python -m http.server 8000 --bind 127.0.0.1`。使用支持 WebGPU 的浏览器打开
  `http://127.0.0.1:8000/lifecycle.html`。只有 `gpu-live-ok` 表示真实设备用例通过。
  在 `lifecycle.html` 或静态测试目录 `tests/progress.html` 的地址后追加
  `?loss=close-first` 或 `?loss=poll-first`，分别复核注入后先关闭或先推进。
  测试页用 Promise 模拟丢失通知，未触发硬件故障。安装消费者应依次输出
  `inject-loss`、`fault-report-ok` 和 `gpu-live-ok`，核对[关闭报告](../design/diagnostics-testing.md#203-从关闭快照生成故障报告)。
  在途程序还会延迟交付队列完成通知，
  输出 `inject-loss`、`release-progress`、`retired-and-drained` 和 `gpu-live-ok` 才算通过。
  正常 `progress.html` 的前两项为 `hold-progress`、`host-event`。
  `lifecycle.html?startup` 测首次启动后立即退出，依次输出 `host-event`、
  `startup-drained`、`gpu-live-ok`。浏览器使用定时器推进，无需绘制帧。
  `lifecycle.html?buffer-error` 仅在浏览器后端将首个缓冲区用途改成零，需看到
  `buffer-rejected` 后再看到 `gpu-live-ok`，验证相邻有效请求仍成功。
  `lifecycle.html?surfaces` 检查双 Canvas 共享设备、跨事件过期和局部退出，依次看到
  `multi-window-ok`、`swapchain-ok`。最后一次提交前输出 `hold-window-progress`，
  随后依次为 `window-draw-ok`、`window-host-event`、`release-window-progress`、
  `surface-pair-ok` 和 `gpu-live-ok`。测试页延迟交付末帧队列通知，检查暂停与恢复期间
  未向同一队列追加提交。
  用 `consumer-check/parent` 可复查父工程。页面中止或一直等待都不算通过。

设备消费者验证多设备隔离。静态提交程序通过内部入口生成最小工作。

## 宿主着色器工具

[Shader Tools](../../src/shader_tools/CMakeLists.txt) 是独立宿主静态库。
宿主使用 Caors 的 `base`、`identity` 组件与 CaorsBuild。Slang SDK 锁定为
2026.24.1，Windows 和 Linux x86_64 可按[锁定摘要](../../cmake/dependencies/slang.cmake)
下载到 CaorsBuild 缓存。离线升级见[宿主工具缓存](third-party-dependencies.md#宿主工具缓存)。
SDK 采用 Apache-2.0 WITH LLVM-exception 许可。
构建测试还需要 Python 3、`spirv-val` 和 Tint。
`GRANIT_SHADER_TOOLCHAIN_MODE=download` 从 `GRANIT_SHADER_TOOLCHAIN_CACHE_DIR`
（默认构建目录下的 `toolchains`）取得锁定的 Tint。设置 `CAORS_BUILD_OFFLINE=ON` 时，
可复用已校验目录或从 `archives/shader-toolchain/` 中匹配摘要的归档恢复。
`download` 和 `auto` 复用自动下载的目录时，每次配置均复核包内清单。
显式指定的其他工具目录由宿主管理。锁等待秒数使用 `CAORS_BUILD_LOCK_TIMEOUT`，
默认 300。损坏的缓存会报错并保留。

下例的 `package` 为 Tint 工具包根目录。

```sh
cmake -S . -B build/host -G Ninja -DCMAKE_BUILD_TYPE=Release \
  -DGRANIT_BUILD_RUNTIME=OFF -DGRANIT_BUILD_SHADER_TOOLS=ON \
  "-DCMAKE_PREFIX_PATH=$PWD/build/caors-sdk" "-DGRANIT_SHADER_TOOLCHAIN_ROOT=$package" \
  -DGRANIT_SHADER_TOOLCHAIN_POLICY=locked \
  "-DGRANIT_TINT_REVISION=$(python -c 'import json,sys;print(json.load(open(sys.argv[1]))["tint_revision"])' "$package/shader-toolchain.json")"
cmake --build build/host
ctest --test-dir build/host --output-on-failure
cmake --install build/host --prefix build/host-sdk
```

安装消费者用 `find_package(GranitShaderTools CONFIG REQUIRED)` 和 `granit::shader_tools`。
消费者通过 `GRANIT_SLANG_ROOT` 或 CMake 包路径提供相同版本的宿主 Slang SDK，并确保
运行时能找到 Slang 动态库。目标 GPU 库和浏览器无需安装编译器。
用 `python src/shader_tools/validate.py input.spv input.wgsl --tint <路径> --validator <路径>`
独立验证两个目标。安装后脚本位置由 `GRANIT_VALIDATE_SCRIPT` 给出。

### 着色器编译命令

[granit_shader_compiler](../../tools/shader_compiler/main.cpp) 随宿主工程构建，
宿主静态库的安装导出不包含该可执行文件。下例从仓库根目录运行，验证工具使用绝对路径。

```sh
granit_shader_compiler standard --target vulkan include out/standard.grshlib /path/to/spirv-val
granit_shader_compiler standard --target webgpu include web/standard.grshlib /path/to/spirv-val /path/to/tint
granit_shader_compiler standard --target both include dual/standard.grshlib /path/to/spirv-val /path/to/tint
granit_shader_compiler inspect out/standard.grshlib
granit_shader_compiler inspect --stats out/standard.grshlib
granit_shader_compiler embed out/standard.grshlib out/standard.h
```

从旧命令迁移时，将 `build-library` 改为 `standard`，目标 `all` 改为 `both`，
输出目录改为完整的 `.grshlib` 路径。原来的无子命令调用改用 `standard`，
需要嵌入头时再运行 `embed`，见[查看器](../../examples/model_viewer/README.md)。
默认嵌入头提供 `standard_shaders::archive()`。同一程序嵌入多个库时，为每份不同的归档
指定唯一命名空间，例如 `granit_shader_compiler embed terrain.grshlib terrain.h --namespace app::shaders::terrain`。
用 `gpu::shader_library::load_archive(app::shaders::terrain::archive())` 加载。
每段名称以 ASCII 字母开头，只用字母、数字或下划线，禁止双下划线、C++20 关键字和顶层 `std`。
`embed` 拒绝用输出头覆盖输入归档。
`compile`、`standard` 和 `embed` 在目标目录内完成临时写入，关闭文件成功后再替换输出。

通过 `find_package(Granit CONFIG REQUIRED)` 或源码子工程引入运行库后，可按需嵌入已有归档。

```cmake
target_link_libraries(my_application PRIVATE granit::gpu)
granit_embed_shader_library(
  TARGET my_application
  INPUT "${CMAKE_CURRENT_BINARY_DIR}/terrain.grshlib"
  OUTPUT generated/terrain.h
  NAMESPACE app::shaders::terrain)
```

调用方先创建目标并提供归档文件或生成它的构建规则。相对输入从当前源码目录解析，
相对输出从当前构建目录解析。生成头的父目录只对该目标可见，源码中用 `#include <terrain.h>`。
省略 `NAMESPACE` 沿用默认名称。函数优先使用本机构建或导入的 `granit_shader_compiler`
目标，找不到时搜索宿主程序。交叉编译可传 `COMPILER` 指定宿主可执行文件的绝对路径。
未调用该函数时无须提供宿主工具。

用 `granit_shader_compiler --help` 列出子命令，子命令后加 `--help` 查看参数。
帮助和正常执行返回 0，参数或编译错误返回 1。`standard` 和 `compile` 的源码根目录、
归档路径、验证器也可分别用 `--input`、`--output`、`--spirv-val` 指定。
`--input` 接受目录，阶段文件相对此目录解析。WebGPU 和双目标仍需在程序描述前传入 Tint。

自定义 Shader 用 `compile`。在工具路径后依次传 Shader 名、Program 名和阶段描述。
图形程序按顶点、片元顺序指定两个入口，计算程序只指定一个。以下示例使用仓库样本。

```sh
granit_shader_compiler compile --target both tests/shader_tools out/draw.grshlib \
  /path/to/spirv-val /path/to/tint demo draw \
  --vertex triangle.slang main --fragment sample.slang main
granit_shader_compiler compile --target vulkan tests/shader_tools out/task.grshlib \
  /path/to/spirv-val demo task --compute empty.slang main
```

`compile` 递归读取指定源码根目录下的 `.slang` 和 `.slangh` 常规文件，跳过符号链接。
使用独立源码目录，模块路径相对该目录，以正斜杠分隔。每次构建一个无变体程序；
多程序打包、Feature 和泛型参数请用[宿主 API](../reference/shader-tools.md)。
两条构建命令均只写入指定归档。在 `--target` 前加 `--dependencies`，成功后向标准输出
逐行打印带引号的 Program 名和实际依赖路径。
`vulkan` 只传 spirv-val，`webgpu` 和 `both` 还需 Tint。

`inspect --stats` 按目标列出程序数、去重后的物理阶段数和代码字节数。末行给出文件总字节数、
代码字节数与其余开销（目录、反射、摘要等）。统计基于未压缩归档。

需要进一步减小 Vulkan 代码时，可在 `--dependencies` 之后、`--target` 之前传入
`--spirv-opt` 和可信 SPIRV-Tools 的绝对路径。默认不调用优化器，仅 WebGPU 输出拒绝该选项。

```sh
granit_shader_compiler standard --spirv-opt /path/to/spirv-opt --target vulkan include out/standard.grshlib /path/to/spirv-val
```

优化仅处理最终输出的 SPIR-V。优化前后均验证模块并比较入口与资源反射。
工具失败或接口发生变化时构建失败，原有输出保留。

### 按功能裁剪标准着色器

`standard` 默认构建全量库。可在 `--target` 前加 `--features`，使用逗号分隔的功能名，
不加空格。列表顺序和重复项不影响选择。空项、未知名称和重复传入选项会报错。
`compile` 自定义程序不接受此选项。

```sh
granit_shader_compiler standard --features forward,base-color --target vulkan include out/lit.grshlib /path/to/spirv-val
granit_shader_compiler standard --features canvas --target webgpu include out/ui.grshlib /path/to/spirv-val /path/to/tint
```

| 功能 | 选中的标准程序和依赖 |
|---|---|
| `unlit` | 无光照和纯色材质模板 |
| `forward` | 直接光照及 `unlit` |
| `base-color`、`pbr` | 分别为所选光照路径增加仅基色贴图、两种 PBR 程序（有或无切线）。两者独立，单独选时默认带直接光 |
| `shadow` | 直接光、阴影生成及阴影接收 |
| `ibl` | 直接光和环境光照。与 `shadow` 同选时还生成组合程序 |
| `sky` | 天空背景 |
| `forward-renderer` | 高层 Forward 所需的纯色模板、阴影生成、阴影与环境光组合、天空和色调映射 |
| `canvas` | 二维纯色与图像绘制，含 ImGui 使用的程序 |
| `debug` | 屏幕和世界调试绘制，包含 Canvas |
| `picking` | 拾取程序，可独立使用 |
| `skinning` | 为选中的前向、投影和拾取路径增加 [GPU 蒙皮](../reference/standard.md#gpu-蒙皮)程序 |
| `vertex-animation` | 为前向、投影和拾取增加[预烘焙顶点动画](../reference/standard.md#预烘焙顶点动画)程序 |
| `post` | 色调映射、FXAA 和 sRGB 编码 |

使用 `forward_renderer` 时先选 `forward-renderer`，再按材质和输出需要添加贴图与后处理。
它只打包协调器实际使用的组合光照路径。若还要独立调用直接光、阴影或 IBL Pass，
显式追加对应功能。静态光照路径保留透明与不透明程序，蒙皮使用片元专用常量切换。只选择 `pbr` 不包含
仅基色贴图的无切线路径，混合场景还需选择 `base-color`。
含投影的配置自动包含 `textured_mesh_masked_cast`，`picking` 自动包含
`masked_pick_vertex_masked_pick`。主路径的贴图遮罩沿用对应贴图程序。

仅使用高层 Forward 且混用四种模板时，可直接按部署目标打包。下面的工具路径须使用
本机可执行文件的绝对路径。需要 FXAA、sRGB 编码或 ImGui 时另选 `post` 或 `canvas`。

```sh
granit_shader_compiler standard --features forward-renderer,base-color,pbr \
  --target vulkan include out/standard.grshlib /path/to/spirv-val
granit_shader_compiler standard --features forward-renderer,base-color,pbr \
  --target webgpu include web/standard.grshlib /path/to/spirv-val /path/to/tint
granit_shader_compiler inspect --stats out/standard.grshlib
```

用 `inspect` 核对程序列表，`inspect --stats` 核对去重后的体积。
裁剪发生在编译前，归档格式与程序名保持不变。运行时缺少请求的程序会失败。
[标准材质](../reference/standard.md#标准贴图材质)说明如何按输入选择模板。

### 双目标回归制品

[双端检查](../../tests/shader_tools/portable.py)默认逐字节核对
`tests/assets/shaders/` 下的 `standard.grshlib` 和 `test.grshlib`，各含 SPIR-V 和 WGSL。
桌面测试从构建目录的 `shaders/` 读取副本。Emscripten 将归档嵌入虚拟文件系统的
`/shaders/`，浏览器和 Node 共用同一加载路径。
新增回归程序时维护 Slang 源码与[程序组合](../../tests/shader_tools/generation.inc)，统一重新生成。
该基准让交叉编译和独立安装测试无需运行宿主编译器。需要更新时按
`ctest --test-dir build/host -N -V` 列出的 portable 命令追加 `--write`，
核对生成差异，再运行两个后端的独立消费者。

复验安装交付时，宿主工具使用宿主版 Caors，标准 Slang 从待验收的目标 SDK 读取。
以下示例假设目标 SDK 已安装到 `build/gpu-sdk`，宿主工具已安装到 `build/host-sdk`。
将 `slang_sdk` 设为 Slang SDK 根目录。保持宿主工具的构建类型和链接方式与安装的宿主库匹配。

```sh
cmake -S tests/shader_tools -B build/shader-consumer -G Ninja -DCMAKE_BUILD_TYPE=Release \
  "-DCMAKE_PREFIX_PATH=$PWD/build/host-sdk;$PWD/build/caors-sdk" \
  "-DGRANIT_SHADER_TOOLCHAIN_ROOT=$package" \
  "-DGRANIT_SLANG_ROOT=$slang_sdk" \
  "-DGRANIT_TEST_STANDARD_INCLUDE_DIR=$PWD/build/gpu-sdk/include"
cmake --build build/shader-consumer
ctest --test-dir build/shader-consumer --output-on-failure
```

未指定 `GRANIT_TEST_STANDARD_INCLUDE_DIR` 时使用当前源码的 `include`。
显式指定后缺少标准着色器即失败。测试输入样例和比对基准仍来自本仓库，
宿主工具不链接目标 GPU 库。

`granit_test_assets` 按[标准程序清单](../../src/standard/shader_programs.h)调用
[Program 联合编译](../design/rendering/shader.md#program-联合编译)。标准源码中未标注阶段的
`main` 由宿主显式指定阶段。多个组合共享同一入口时，只有代码和布局一致才打包一份。
[测试程序](../../tests/shader_tools/generation.inc)通过离线读取器从标准归档提取阶段代码，
在临时目录中回译并核对反射与槽位。测试用程序库、重载样本和单目标采样样本由测试侧生成。

独立资源构建目标在 `assets/` 下写出两份双目标归档与[嵌入程序库](../reference/shader-tools.md#程序库交付)
`standard.h`。指定后者时，`lifecycle` 整批解码并逐字节比对当前平台代码，使用解码结果绘制。
以下以桌面共享库为例，
把生成文件显式传给安装消费者。切换到 Web 时沿用同一份文件，改用目标工具链、
静态 SDK 与浏览器运行入口。

```sh
cmake --build build/shader-consumer --target granit_test_assets
cmake -S tests/packaging/gpu -B build/asset-client -G Ninja -DCMAKE_BUILD_TYPE=Release \
  -DBUILD_SHARED_LIBS=ON -DGPU_TEST_LIVE=ON \
  "-DCMAKE_PREFIX_PATH=$PWD/build/gpu-sdk;$PWD/build/caors-sdk" \
  "-DGRANIT_TEST_SHADER_DIR=$PWD/build/shader-consumer/assets" \
  "-DGRANIT_TEST_ENCODED_HEADER=$PWD/build/shader-consumer/assets/standard.h"
cmake --build build/asset-client
ctest --test-dir build/asset-client --output-on-failure
```

激活 Emscripten SDK，确认 `EMSDK` 指向其根目录。Web 构建使用新的构建目录。
用以下参数替换桌面示例中的共享开关与安装前缀，
保留两项测试资源路径。将 `web_gpu` 和 `web_caors` 设为对应的 Web SDK 前缀。
当前源码安装的 `rendering` 和 `standard` 从 Granit 同一前缀加载材质布局包。
Web 布局签名包含目标平台和指针宽度。升级时一起重装运行库和布局包，
换前缀时使用新消费构建目录，避免复用旧包路径。

使用已发布的 [v0.85.0](../records/v0.85-audit.md) 时，以上两个组件还需在下列命令中追加
`"-DGranitMaterialLayout_DIR=$web_gpu/lib/cmake/GranitMaterialLayout"`。
只使用 `gpu` 或直接以源码子工程构建时无需此参数。

```sh
cmake -S tests/packaging/gpu -B build/web-asset-client -G Ninja \
  "-DCMAKE_TOOLCHAIN_FILE=$EMSDK/upstream/emscripten/cmake/Modules/Platform/Emscripten.cmake" \
  -DCMAKE_BUILD_TYPE=Release -DBUILD_SHARED_LIBS=OFF \
  "-DGranit_DIR=$web_gpu/lib/cmake/Granit" "-Dcaors_DIR=$web_caors/lib/cmake/caors" \
  "-DGRANIT_TEST_SHADER_DIR=$PWD/build/shader-consumer/assets" \
  "-DGRANIT_TEST_ENCODED_HEADER=$PWD/build/shader-consumer/assets/standard.h"
cmake --build build/web-asset-client
```

用本机 HTTP 服务打开输出目录的 `lifecycle.html?surfaces`。
`standard.h` 必须来自测试目标，单独嵌入标准库的生产头缺少重载样本。
常规真实设备测试还应依次输出
`pipeline-specialization-ok`、`scene-reload-ok`、
`shader-update-ok`、`material-rebind-ok`、`device-rebuild-ok` 和 `gpu-live-ok`。
见[双视图验收](../records/slang.md#着色器更新和设备重建)。

未指定制品时沿用仓库样例。指定文件不存在时配置失败。修改 Slang 或升级制品格式时，
使用匹配版本的宿主工具重新执行资源构建目标并重新构建消费者。
