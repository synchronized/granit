<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Granit contributors -->

# 构建与安装

## 环境要求

- CMake 3.23 或更高版本。
- 支持 C++20 的编译器：MSVC、Clang 或 GCC。
- Ninja 或 Visual Studio 2022。

- 新工程通过 CaorsBuild 缓存 Vulkan-Headers 1.4.350 和 Volk 1.4.350，编译 Granit 不要求安装完整 Vulkan SDK。
- 运行 Vulkan 后端仍需要操作系统中可用的 Vulkan loader 和显卡驱动。

## 选择源码入口

根目录和根 preset 默认构建新 C++ 架构，提供 `granit::gpu`、`granit::render_graph`、
`granit::rendering` 和 `granit::standard`。根 preset 写入 `build/core/<preset>`。父工程引入根目录时不建立测试目标。
[GPU Core](../../src/gpu/CMakeLists.txt) 仍可独立配置。原生平台可加
`-DGRANIT_BUILD_SHADER_TOOLS=ON` 同时构建宿主工具，交叉编译时请单独准备宿主工具。

桌面根工程将可执行程序和 Windows 运行时 DLL 放在构建目录的 `bin/` 下。
多配置生成器使用 `bin/<配置名>/`。显式指定的 `CMAKE_RUNTIME_OUTPUT_DIRECTORY`
和父工程的目录设置优先。此约定不改变安装路径。

桌面根工程可用 `-DGRANIT_BUILD_EXAMPLES=ON` 构建
[Model Viewer](model-viewer.md#新架构桌面示例)。默认关闭，作为子工程时不自动构建示例。

现行 C ABI、旧版示例和发行 SDK 使用 [legacy](../../legacy/CMakeLists.txt)。直接配置
`cmake -S legacy -B build/legacy`，或在仓库根执行以下命令。旧 preset 写入
`build/<preset>`。切换源码目录时请使用新的构建目录，不复用指向旧根入口的 CMakeCache。
两套 SDK 应安装到不同前缀。

```sh
cmake -E chdir legacy cmake --preset windows-clang-debug
cmake -E chdir legacy cmake --build --preset windows-clang-debug
cmake -E chdir legacy ctest --preset windows-clang-debug
```

## 单独构建重建中的 GPU Core

根目录、`src/gpu` 和 `src/shader_tools` 共用[依赖入口](../../cmake/dependencies/granit.cmake)。
最外层加载 CaorsBuild 0.1.0，配置缓存并锁定源码。可用 `CaorsBuild_DIR` 指定已安装的工具；
未提供时按 SHA256 校验并解包。下面用空缓存联网配置，再用同一缓存离线独立构建。

```sh
cmake -S . -B build/gpu -G Ninja -DCMAKE_BUILD_TYPE=Release \
  "-DCAORS_BUILD_CACHE_DIR=$PWD/build/cache" -DBUILD_SHARED_LIBS=ON
cmake --build build/gpu
ctest --test-dir build/gpu --output-on-failure
cmake -S src/gpu -B build/offline -G Ninja -DCMAKE_BUILD_TYPE=Release \
  "-DCAORS_BUILD_CACHE_DIR=$PWD/build/cache" -DCAORS_BUILD_OFFLINE=ON
cmake --build build/offline
cmake --install build/gpu --prefix build/gpu-sdk
# 仅当使用自动构建的 Caors 时，另行安装其 SDK
cmake --install build/gpu/_deps/caors-build --prefix build/caors-sdk
```

缓存根必须为绝对路径，默认 `vendor/cache`。锁超时由 `CAORS_BUILD_LOCK_TIMEOUT` 指定，
默认 300 秒。兼容 `GRANIT_DEPENDENCY_SOURCE_CACHE_DIR` 和 `GRANIT_DEPENDENCY_OFFLINE`。
离线需保留工具归档及实际启用依赖的缓存，缺失时配置失败。
桌面构建还需要 Vulkan 和 SPIR-V 的四个[源码归档](third-party-dependencies.md#新架构)。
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

独立构建精确使用 Caors 0.15.0。可通过 `caors_DIR` 指定安装包目录。
未找到 SDK 时从[锁定的发布附件](../../cmake/dependencies/caors_pin.cmake)构建。
旧的提交归档与发布附件摘要不同，离线升级前须预填新归档。
作为子工程时，父工程可直接提供目标，或只锁定 `caors` 让 Granit 引入。
后者不会自动搜索系统 SDK。子工程接受 0.15.x，安装包要求与构建时的版本和链接模式一致。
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
find_package(GranitGPU CONFIG REQUIRED)
target_link_libraries(app PRIVATE granit::gpu)
```

C++20 调用方包含 `<granit/gpu/backend.h>`，通过 `granit::gpu::compiled_backend()`
查询库的编译选择。`runtime_version_matches()` 只比较 Caors 运行库与头文件版本。结果为 `backend::vulkan` 或 `backend::webgpu`，不表明驱动或适配器可用。
[独立消费者](../../tests/packaging/gpu/main.cpp)演示了如何检查结果。

重建的渲染图直接链接 `granit::render_graph`。几何、材质与场景由可选安装组件提供，
`granit::rendering` 传递 Caors Math 的 GLM 配置。仅请求该组件不会加载标准效果。

```cmake
find_package(GranitGPU CONFIG REQUIRED COMPONENTS rendering)
target_link_libraries(app PRIVATE granit::rendering)
```

使用标准材质、Forward、Canvas 或 ImGui 适配器时，请求 `standard` 组件。
它传递通用框架依赖。两层都是静态库，GPU 继续按所选模式链接。

```cmake
find_package(GranitGPU CONFIG REQUIRED COMPONENTS standard)
target_link_libraries(app PRIVATE granit::standard)
```

从旧布局迁移时，请使用干净的安装前缀。标准材质改为包含
`<granit/standard/material/surface.h>`，Forward 配方改为
`<granit/standard/forward/forward.h>`，着色器包含路径改用 `granit/standard/hlsl/`。
通用头路径和 C++ 命名空间保持不变。具体目录见[目标布局](../design/architecture.md#目标目录与实际依赖)。

### 验证无窗口设备

包含 `<granit/gpu/device.h>`，仅链接 `granit::gpu` 即可使用公开的 Caors 结果类型。
[调用流程](../design/gpu/device-api.md)说明事件推进和退出责任。
[消费者源码](../../tests/packaging/gpu/lifecycle.cpp)同时用于父工程和迁移安装检查。
正常的真实设备路径需要动态渲染（Vulkan）和计算支持，覆盖[离屏绘制与计算](../implementation.md#048-无窗口验收)。
启动退出和丢失注入路径单独检查清理，不执行完整的内容比较。

- Vulkan 构建可用 `ctest --test-dir build/gpu -R "granit.gpu.(vulkan.retirement|lifecycle)$" --output-on-failure`
  检查交换链退休与故障传播。前者通过[可控函数表](../../tests/gpu/backends/vulkan_retirement.cpp)
  运行实际取得、呈现和退休代码，后者检查设备与实例的关闭状态。两者均不需要窗口或驱动。
  实机结果须另列驱动支持的路径，基础交换链通过不能证明增强路径可用。
- 普通 `granit.gpu.packaging` 执行不依赖 GPU 的取消与关闭。Node 只验证这部分生命周期。
- 原生使用已有 Vulkan 1.3 基线和支持图形、计算的通用队列。配置 GPU Core 时加
  `-DGRANIT_GPU_TEST_LIVE=ON` 后构建，再运行
  `ctest --test-dir build/gpu -R granit.gpu.packaging -V`。检查父工程和安装包的 `gpu.lifecycle.live` 与
  `gpu.lifecycle.startup`。静态配置另跑 `granit.gpu.progress`。可在当前终端为进程设置
  `VK_INSTANCE_LAYERS=VK_LAYER_KHRONOS_validation` 和 `VK_LOADER_DEBUG=layer,error`，
  从 Loader 输出确认验证层实际加载并检查错误。
- Windows 实机模式还运行 `gpu.lifecycle.surfaces`。额外指定
  `-DGRANIT_GPU_TEST_SDL3_DIR=<包含 SDL3Config.cmake 的目录>` 可同时验证
  [SDL3 宿主](../design/gpu/presentation-api.md#060-可选-sdl3-适配)（测试使用 SDL 3.4）。
  `consumer-check/sdl-installed` 和 `consumer-check/sdl-parent` 各自构建，保留原有
  Win32 消费者。清空该缓存变量即可关闭附加测试。
- Web 构建完成并运行打包测试后，在对应的 `consumer-check/installed` 目录执行
  `python -m http.server 8000 --bind 127.0.0.1`。使用支持 WebGPU 的浏览器打开
  `http://127.0.0.1:8000/lifecycle.html`。只有 `gpu-live-ok` 表示真实设备用例通过。
  在 `lifecycle.html` 或静态测试目录 `contract-tests/progress.html` 的地址后追加
  `?loss=close-first` 或 `?loss=poll-first`，分别复核注入后先关闭或先推进。
  测试页用 Promise 模拟丢失通知，未触发硬件故障。在途程序还会延迟交付队列完成通知，
  输出 `inject-loss`、`release-progress`、`retired-and-drained` 和 `gpu-live-ok` 才算通过。
  正常 `progress.html` 的前两项为 `hold-progress`、`host-event`。
  `lifecycle.html?startup` 测首次启动后立即退出，依次输出 `host-event`、
  `startup-drained`、`gpu-live-ok`。浏览器使用定时器推进，无需绘制帧。
  `lifecycle.html?buffer-error` 仅在浏览器后端将首个缓冲区用途改成零，需看到
  `buffer-rejected` 后再看到 `gpu-live-ok`，验证相邻有效请求仍成功。
  `lifecycle.html?surfaces` 检查双 Canvas 共享设备、跨事件过期和局部退出，依次看到
  `multi-window-ok`、`swapchain-ok`、`window-draw-ok`、`surface-pair-ok` 和 `gpu-live-ok`。
  用 `consumer-check/parent` 可复查父工程。页面中止或一直等待都不算通过。

设备消费者验证多设备隔离。静态提交程序通过内部入口生成最小工作。

## 宿主着色器工具

[Shader Tools](../../src/shader_tools/CMakeLists.txt) 是独立宿主静态库。
准备宿主版 Caors 及 CaorsBuild、[锁定的 DXC/Tint 工具包](../reference/shader-toolchain-package.md)
和与宿主匹配的 DXC 开发文件（`dxcapi.h` 与 `dxcompiler` 链接库）。
Windows 可通过 `VULKAN_SDK` 指定开发文件，运行时使用工具包的 `dxcompiler.dll`。
测试还需要 Python 3 和 `spirv-val`。下例的 `package` 为解包根目录。

```sh
cmake -S src/shader_tools -B build/host -G Ninja -DCMAKE_BUILD_TYPE=Release \
  "-DCMAKE_PREFIX_PATH=$PWD/build/caors-sdk" "-DGRANIT_SHADER_TOOLCHAIN_ROOT=$package" \
  -DGRANIT_SHADER_TOOLCHAIN_POLICY=locked \
  "-DGRANIT_TINT_REVISION=$(python -c 'import json,sys;print(json.load(open(sys.argv[1]))["tint_revision"])' "$package/shader-toolchain.json")"
cmake --build build/host
ctest --test-dir build/host --output-on-failure
cmake --install build/host --prefix build/host-sdk
```

安装消费者用 `find_package(GranitShaderTools CONFIG REQUIRED)` 和 `granit::shader_tools`。
需要自行提供 DXC 库和运行时。工具包不复制到 GPU Core 或浏览器。
用 `python src/shader_tools/translate.py input.spv output.wgsl --tint <路径> --validator <路径>`
执行翻译和验证，安装后脚本位置由 `GRANIT_TRANSLATE_SCRIPT` 给出。
[样例检查](../../tests/shader_tools/portable.py)默认不写源码树。需要更新时按
`ctest --test-dir build/host -N -V` 列出的 portable 命令追加 `--write`，
核对生成差异，再运行两个后端的独立消费者。

复验安装交付时，宿主工具使用宿主版 Caors，标准 HLSL 从待验收的目标 SDK 读取。
以下示例假设目标 SDK 已安装到 `build/gpu-sdk`，宿主工具已安装到 `build/host-sdk`。
保持宿主工具的构建类型和链接方式与安装的宿主库匹配。

```sh
cmake -S tests/shader_tools -B build/shader-consumer -G Ninja -DCMAKE_BUILD_TYPE=Release \
  "-DCMAKE_PREFIX_PATH=$PWD/build/host-sdk;$PWD/build/caors-sdk" \
  "-DGRANIT_SHADER_TOOLCHAIN_ROOT=$package" \
  "-DGRANIT_TEST_STANDARD_INCLUDE_DIR=$PWD/build/gpu-sdk/include"
cmake --build build/shader-consumer
ctest --test-dir build/shader-consumer --output-on-failure
```

未指定 `GRANIT_TEST_STANDARD_INCLUDE_DIR` 时使用当前源码的 `include`。
显式指定后缺少标准着色器即失败。测试输入样例和比对基准仍来自本仓库，
宿主工具不链接目标 GPU 库。

独立资源构建目标把 SPIR-V 与 WGSL 一起写入构建目录。以下以桌面共享库为例，
把生成文件显式传给安装消费者。切换到 Web 时沿用同一份文件，改用目标工具链、
静态 SDK 与浏览器运行入口。

```sh
cmake --build build/shader-consumer --target granit_test_assets
cmake -S tests/packaging/gpu -B build/asset-client -G Ninja -DCMAKE_BUILD_TYPE=Release \
  -DBUILD_SHARED_LIBS=ON -DGPU_TEST_LIVE=ON \
  "-DCMAKE_PREFIX_PATH=$PWD/build/gpu-sdk;$PWD/build/caors-sdk" \
  "-DGRANIT_TEST_PORTABLE_HEADER=$PWD/build/shader-consumer/assets/portable.h"
cmake --build build/asset-client
ctest --test-dir build/asset-client --output-on-failure
```

未指定制品时沿用仓库样例。指定文件不存在时配置失败。修改 HLSL 后需要重新执行
资源构建目标并重新构建消费者。

## CMake 选项

以下章节针对现行 SDK，从仓库根目录显式配置 `legacy`。

| 选项 | 默认值 | 说明 |
| --- | --- | --- |
| `BUILD_SHARED_LIBS` | `ON` | 构建共享库；设为 `OFF` 时构建静态库 |
| `GRANIT_BUILD_TESTING` | `ON` | 构建测试 |
| `GRANIT_BUILD_EXAMPLES` | 顶层项目为 `ON` | 构建示例 |
| `GRANIT_BUILD_WEB_IMGUI_EXAMPLE` | `ON` | 构建浏览器 SDL3 + ImGui 示例 |
| `GRANIT_BUILD_BENCHMARKS` | `OFF` | 构建独立性能基准程序 |
| `GRANIT_BUILD_TOOLS` | `OFF` | 单独构建离线工具；示例或 benchmark 会自动构建所需工具 |
| `GRANIT_BUILD_ASSET_TOOLS` | `OFF` | 构建并安装可供编辑器链接的 AssetTools SDK |
| `GRANIT_BUILD_INTEGRATION_SDL3` | `OFF` | 构建 SDL3 Surface 集成组件 |
| `GRANIT_ENABLE_WINDOW_SDL3` | 跟随 `GRANIT_BUILD_EXAMPLES` | 在 Window component 中启用 SDL3 后端 |
| `GRANIT_BUILD_INTEGRATION_IMGUI` | `OFF` | 构建 ImGui Draw Data 集成组件 |
| `GRANIT_DEPENDENCY_POLICY` | `auto` | 第三方依赖默认获取策略：`system`（只用系统包）/ `auto`（先系统后下载）/ `download`（强制下载锁定版） |
| `GRANIT_DEPENDENCY_SOURCE_CACHE_DIR` | `vendor/cache` | 下载型 SDL3/ImGui/cgltf/stb 的共享源码缓存；各 preset 的编译产物仍在自己的 `build/<preset>` 目录 |
| `GRANIT_SHADER_TOOLCHAIN_MODE` | 开发 preset 为 `auto`；手动配置为 `system` | 先使用系统工具，缺失或不完整时从共享缓存获取锁定工具链；可设为 `off`、`system`、`auto` 或 `download` |
| `GRANIT_SHADER_TOOLCHAIN_CACHE_DIR` | 开发 preset 为 `vendor/cache`；手动配置为 `build/toolchains` | 锁定 Shader Toolchain 的归档和已校验工具链缓存；编译产物仍在自己的 `build/<preset>` 目录 |
| `GRANIT_ENABLE_XCB` | Linux 上 `ON` | 找到 XCB 开发头时启用私有 XCB Surface 后端 |
| `GRANIT_ENABLE_WAYLAND` | Linux 上 `ON` | 找到 Wayland 协议工具时启用 Wayland 后端 |
| `GRANIT_ENABLE_WARNINGS` | `ON` | 为 Granit 自有目标启用编译警告 |
| `GRANIT_ENABLE_PEDANTIC_WARNINGS` | `OFF` | 启用 `-Wpedantic` 等严格标准扩展警告 |
| `GRANIT_WARNINGS_AS_ERRORS` | `OFF` | 将 Granit 自有源码警告视为错误 |
| `GRANIT_CMAKE_TARGET_FOLDER` | 空 | 为 IDE 中的 Granit 自有目标添加统一父目录；已有 `FOLDER` 分类会保留为子路径 |

第三方依赖的查找优先级、获取策略、父项目 target 复用和缓存布局见[第三方依赖与缓存](third-party-dependencies.md)。
仓库提供的开发 presets 会将第三方依赖获取策略 `GRANIT_DEPENDENCY_POLICY` 和 Shader 工具链模式
设为 `auto`（缺失时下载锁定版本），并将 `GRANIT_WARNINGS_AS_ERRORS` 设为 `ON`，以便尽早发现问题。
这样全新 Debug/Release preset 会共享同一套已校验工具链，不会因为本机没有系统 Tint 而跳过示例目标。
作为子项目手动
引入时，依赖策略与警告选项默认保持 `auto` / `OFF`；所有警告选项均为目标私有属性，不会传递给使用者。

如果希望 IDE 将 Granit 目标集中到一个父文件夹，可以在配置时指定：

```sh
cmake -S legacy -B build -DGRANIT_CMAKE_TARGET_FOLDER=Granit
```

例如现有的 `Tests/Smoke` 会显示为 `Granit/Tests/Smoke`；未设置 `FOLDER` 的目标会直接显示在
`Granit` 下。变量为空时保持现有目标文件夹布局。

Shader Toolchain 使用同一个缓存根目录，但归档和已校验工具链分别位于
`vendor/cache/archives/shader-toolchain` 与 `vendor/cache/toolchains/shader-toolchain`；其锁定信息见
[`GranitShaderToolchainLock.cmake`](../../cmake/toolchain/GranitShaderToolchainLock.cmake)。所有目标文件、库文件
和 CMake 生成文件仍位于当前 `build/<preset>`，缓存目录已加入 `.gitignore`。

Model Viewer 和 SDL3/ImGui 集成的组合配置见[模型查看器指南](model-viewer.md)；浏览器构建和
平台验证见[浏览器 WebGPU 指南](webgpu-browser-example.md)。

Wayland Window 需要 `wayland-client`、`wayland-scanner` 和 `wayland-protocols`，其输入支持额外
查找 `libxkbcommon`。缺少 `libxkbcommon` 时禁用 Wayland 输入，XCB 输入和 Wayland 窗口仍可
构建。上述库均不进入 Granit 公共头文件；静态链接 Window 且启用 Wayland 输入时，最终应用仍需
链接系统 `libxkbcommon`。

SDL3 Window Backend 与 `IntegrationSDL3` 是独立选项。前者让 `granit::window` 创建窗口并统一
事件、输入和 Surface；后者只把应用拥有的 `SDL_Window` 接到 Renderer Surface。启用 SDL3 Window
Backend 时，SDL3 仍是 Window 的私有编译依赖，不进入公共头文件。共享安装需要随应用部署 SDL3
运行库；静态安装的 `granitConfig.cmake` 会通过 `find_dependency(SDL3 3.2 CONFIG)` 解析最终链接
依赖。使用下载策略时，安装步骤会同时安装锁定版本的 SDL3 运行库、头文件和 CMake 包配置。

桌面平台只构建 Vulkan 后端，不需要 Dawn SDK。浏览器 WebGPU 由 Emscripten 构建静态接入，
其环境和运行方法见[浏览器 WebGPU 示例](webgpu-browser-example.md)。

## 测试依赖

公开 C API 测试使用 Unity 2.6，C++20 包装层和内部实现测试使用 Catch2 3。配置时优先复用
父项目已有目标，其次通过 `find_package` 查找安装包，最后回退到 `vendor/cache` 中锁定的
源码。两套框架只在同时启用 `GRANIT_BUILD_TESTING` 和 CMake `BUILD_TESTING` 时引入，不会
成为 Granit 安装包或使用者的传递依赖。

Vulkan-Headers 与 Volk 始终作为 Granit 内部构建依赖。Volk 对象直接并入库目标，不出现在
安装后的 CMake package 中；Vulkan include 目录、`VK_NO_PROTOTYPES` 和 `VOLK_NAMESPACE`
也不会传播给使用者。

## 手动配置

```sh
cmake -S legacy -B build -DBUILD_SHARED_LIBS=ON
cmake --build build
ctest --test-dir build --output-on-failure
```

## 安装与使用

```sh
cmake --install build --prefix build/install
```

安装内容包括动态库或静态库、公共头文件、许可证及 CMake package 文件。外部工程使用：

```cmake
find_package(granit CONFIG REQUIRED)
target_link_libraries(your_target PRIVATE granit::granit)
```

使用可选参考渲染管线：

```cmake
find_package(granit CONFIG REQUIRED COMPONENTS RenderPipeline)
target_link_libraries(your_target PRIVATE granit::render_pipeline)
```

使用 `find_package`、指定 `SOURCE_SUBDIR legacy` 的 FetchContent 或 `add_subdirectory(granit/legacy)` 后，均可通过
`${granit_RENDER_PIPELINE_ASSET_DIR}` 定位同一结构的 `shaders/`、`materials/` 和
`environments/` 公共资产目录。

`RenderPipeline` component 同时安装 C API 与 C++20 包装，支持共享库和静态库。静态内部依赖由
CMake 导出自动闭包；使用者不应直接依赖 `granit::detail_*` 目标。

外部配置时将安装前缀加入 `CMAKE_PREFIX_PATH`：

```sh
cmake -S consumer -B consumer/build -DCMAKE_PREFIX_PATH=/path/to/granit/install
```

仓库提供独立的 C11/C++20 Consumer 验证工程，可用于检查安装包而不访问源码目标：

```sh
cmake -S legacy/tests/packaging/consumer -B build/consumer -DCMAKE_PREFIX_PATH=/path/to/granit/install
cmake --build build/consumer
ctest --test-dir build/consumer --output-on-failure
```

Consumer CTest 会运行 Core C/C++、RenderPipeline C/C++，以及覆盖窗口和输入入口的三条 Window
路径，共七条路径。测试从安装目标自动补充共享库搜索路径；不需要把 DLL 或 SO 复制进 Consumer
构建目录。

维护安装规则时还可运行包选择测试，确认兼容与精确版本能够找到包，而错误主版本和未知必需
component 会被拒绝：

```sh
cmake -DGRANIT_SOURCE_DIR=/path/to/granit \
  -DGRANIT_INSTALL_PREFIX=/path/to/granit/install \
  -DGRANIT_TEST_BINARY_DIR=/path/to/granit/build/package-check \
  -P /path/to/granit/legacy/tests/packaging/check_installed_package.cmake
```

安装导出审计用于检查必要文件，并防止源码路径、构建路径、测试库和 Vulkan 私有依赖泄漏：

```sh
cmake -DGRANIT_SOURCE_DIR=/path/to/granit \
  -DGRANIT_BUILD_DIR=/path/to/granit/build \
  -DGRANIT_INSTALL_PREFIX=/path/to/granit/install \
  -P /path/to/granit/legacy/tests/cmake/check_install_exports.cmake
```

共享库使用者还需要按照目标平台的部署规则，让运行进程能够找到 DLL、SO 或 dylib。
仓库 CI 当前覆盖 Linux Clang/GCC × 共享/静态，以及 Windows MSVC × 共享/静态安装 Consumer。
Windows 共享验证不会把 DLL 复制到 Consumer 目录，而是从安装前缀的 `bin` 目录加载。

## 安装支持与验证矩阵

| 平台 | 编译器 | 链接模式 | 安装 Consumer | 当前验证状态 |
| --- | --- | --- | --- | --- |
| Windows x64 | MSVC | 共享、静态 | C11、C++20、RenderPipeline、Window（含输入） | Release CI 已通过 |
| Linux x64 | Clang | 共享、静态 | C11、C++20、RenderPipeline、Window（含输入） | Release CI 已通过 |
| Linux x64 | GCC | 共享、静态 | C11、C++20、RenderPipeline、Window（含输入） | Release CI 已通过 |

该矩阵描述当前持续验证范围，不等同于 API 或 ABI 稳定承诺。Windows Clang/clang-cl preset 可用于
开发，但尚未进入安装 Consumer 的必过矩阵。工作流职责和当前必过矩阵见
[CI 与验证](ci.md)。

## 安装故障排查

- `find_package` 找不到 Granit：将具体安装前缀加入 `CMAKE_PREFIX_PATH`，不要指向源码或构建目录。
- 找不到 `RenderPipeline`：确认执行了完整安装，并使用大小写准确的 `COMPONENTS RenderPipeline`。
- Windows 报 DLL 缺失：将安装前缀的 `bin` 加入进程 `PATH`，或把所需 DLL 随应用一起部署。
- 静态链接出现未解析符号：确认 Consumer 没有混用共享与静态安装前缀；静态宏由导入目标传播，
  不应由使用者手工猜测定义。
- 包版本或运行库版本不一致：删除 Consumer 的 CMake 缓存，重新安装并配置，避免命中旧前缀。
- 多配置生成器安装了错误配置：使用 `cmake --install <build> --config Debug|Release` 明确选择。
- Renderer 返回后端不可用：检查 Vulkan loader 和驱动；这与 CMake 包能否被找到是两个独立问题。

## 运行示例

示例的用途、稳定层级和运行命令见[示例程序](examples.md)。

## 构建产物目录

Granit 只为自己的目标设置输出目录，不修改父项目的全局 CMake 输出变量：

- 单配置生成器：可执行文件和 Windows DLL 位于 `bin`，静态库、导入库及其他库位于 `lib`。
- Visual Studio 等多配置生成器：使用 `bin/<配置>` 和 `lib/<配置>`。

因此 Windows 共享库构建中的程序与 `granit.dll` 位于同一目录，无需修改 `PATH` 即可直接运行。
例如可执行离屏 GPU Smoke：

```powershell
build/windows-clang-debug/bin/granit_gpu_offscreen_smoke.exe
build/windows-vs2022-debug/bin/Debug/granit_gpu_offscreen_smoke.exe
```
