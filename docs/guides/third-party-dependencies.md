<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Granit contributors -->

# 第三方依赖与缓存

## 依赖来源

[CaorsBuild v0.3.0](https://github.com/synchronized/caors-build/tree/v0.3.0)
为 MIT 许可的 CMake 工具，独立于 Caors 运行库版本，不增加链接依赖。
使用方式见[构建指南](build.md#选择源码入口)。
[Caors 0.20.2](https://github.com/synchronized/caors-core/releases/tag/v0.20.2)
使用 MIT 许可的 `caors-0.20.2.tar.gz` 发布附件，摘要来自同一发布的 `SHA256SUMS`。
该版本在上游标记为预发布。默认关闭分析。原生构建显式开启时由
[Caors 的依赖清单](https://github.com/synchronized/caors-core/blob/v0.20.2/cmake/caors_dependency_catalog.cmake)
锁定 Tracy 0.15.0（BSD-3-Clause），复用同一源码缓存或匹配的宿主包。
使用方式见[查看器 CPU 分析](../../examples/model_viewer/README.md#cpu-分析)。
最外层通过 `caors_configure_dependencies` 统一设置缓存、离线策略和锁超时，
通过 `caors_declare_dependency` 锁定源码，子工程用 `DEFAULTS` 提供默认值。
`caors_add_dependency` 只构建运行库，测试、示例和基准均关闭。
[源码清单](../../cmake/dependencies/catalog.cmake)按需声明下列依赖。源码回退使用
`caors_cache_source`，通过同一缓存和 SHA256 校验，只把私有编译要求传给实际使用方。

| 依赖键 | 锁定版本 | 使用方 |
| --- | --- | --- |
| `Vulkan-Headers`、`volk` | 1.4.350 | 桌面 GPU，保持配对及编译期检查 |
| `SPIRV-Headers`、`SPIRV-Reflect` | 1.4.350.0 | Vulkan 和 Shader Tools 共用反射对象 |
| `CLI11` | 2.7.2 | 宿主着色器编译器、桌面模型查看器私有使用，BSD-3-Clause |
| `SDL3` | 3.4.10 | 可选窗口宿主，源码回退使用 `caors_add_dependency` |
| `imgui` | 1.92.9 | 可选 UI 依赖，仅提供库目标，不创建 Context |
| `stb` | stb_image 2.30 | 模型查看器私有图像解码，MIT 许可，不进入 SDK |
| `cgltf` | 1.15 | 仅供模型查看器读取 glTF，MIT 许可，私有编译 |

父工程在 `add_subdirectory(granit)` 前可提供 `CLI11::CLI11`，或者用
`caors_declare_dependency(CLI11 ...)` 统一指定版本、归档地址和摘要。
已有目标优先，其余情况使用 [CLI11 源码声明](../../cmake/dependencies/catalog.cmake)
与 CaorsBuild 缓存。独立构建首次需要联网或预先缓存源码。离线构建宿主工具前，
请额外准备 CLI11 归档，Core 运行库的缓存清单不包含它。
源码回退会将上游许可复制到可执行文件旁的 `CLI11-LICENSE.txt`，分发时请一并携带。
父工程提供目标时由父工程随程序分发对应版本的许可。运行库、Shader Tools 库和
Web 查看器均不链接 CLI11，消费已安装的库不需要解析器。

根工程默认不查找或获取 SDL3 和 ImGui。
WebGPU 使用 Emscripten Port。预编译宿主工具包保留独立验证流程。

仅测试开启时加载 [Catch2 解析](../../cmake/dependencies/catch2.cmake)。
优先使用父目标或系统包，回退到 Caors 同一份 Catch2 3.15.0 提交归档。
`CAORS_BUILD_CACHE_DIR` 默认为 `vendor/cache`，可显式指向 Caors 的源码缓存根。
`CAORS_BUILD_OFFLINE=ON` 禁止下载源码，`GRANIT_DEPENDENCY_POLICY` 和
`GRANIT_DEPENDENCY_CATCH2` 支持 auto、system、download。旧 SDK 的 commit 目录不能当作
Caors 的 SHA256 完成凭证。只共享校验后的源码，各项目独立编译。

### Core 归档缓存

[清单脚本](../../scripts/core_archives.cmake)从现有依赖声明生成 Web 或原生 Core
测试所用的源码回退清单。Web 包含 Caors、GLM 和 Catch2，原生另含 Vulkan-Headers、
Volk、SPIRV-Headers 和 SPIRV-Reflect。逻辑包名 `Catch2` 在声明处指定缓存名
`catch2`，消费时自动继承。父工程若锁定 Catch2，也需在声明中指定 `CACHE_NAME catch2`。
SDK 实际依赖仍以安装验收记录为准。

从仓库根目录执行下列命令生成 `native.json` 与 `native.key`，Web 改用 `web`。

```sh
cmake -E make_directory build/archives
cd build/archives
cmake -Dprofile=native -Dmode=plan -P ../../scripts/core_archives.cmake
cmake -Dprofile=native -Dmode=prepare -P ../../scripts/core_archives.cmake
cmake -Dprofile=native -Dmode=verify -DCAORS_BUILD_OFFLINE=ON -P ../../scripts/core_archives.cmake
```

`plan` 加载构建工具并导出清单，`prepare` 补齐归档并核验 SHA-256，`verify` 只核验归档。
三者均从当前锁定声明重新生成清单。离线使用时提前准备[自举工具](#宿主工具缓存)，
指定同一绝对路径 `CAORS_BUILD_CACHE_DIR` 和 `CAORS_BUILD_OFFLINE=ON`。
CI 只缓存 Core 源码归档，排除自举工具、解包树、锁和临时文件。
桌面示例和 Shader 工具链的额外依赖需另行准备。

### 平台选择

源码配置加载 CaorsBuild 后，使用 `caors_detect_platform` 的 `SYSTEM` 和 `ARCH`
选择 GPU 后端和 SDK 目标，使用 `HOST_SYSTEM` 和 `HOST_ARCH` 选择宿主工具。
例如 Windows 构建 WebGPU 时，目标为 Emscripten，宿主工具仍使用 Windows 包。
SDL 通过 `caors_detect_compiler` 同时检查编译器标识、前端风格和模拟 ABI。
只有使用 GNU 命令行且模拟 MSVC ABI 的 Clang 才启用对应的兼容处理。
工具加载前、独立脚本和未加载 CaorsBuild 的安装包消费者
可直接读取 CMake 平台变量，无需额外引入构建依赖。

### 宿主工具缓存

父工程须在引入 Granit 前加载 CaorsBuild 0.3.0。已加载其他版本时配置会失败，
请更新宿主工具或 `CaorsBuild_DIR`，用新构建目录重配。离线自举需要缓存根下的
`archives/caors-build-<摘要>.tar.gz`，两个归档的版本和摘要见
[Caors 版本锁](../../cmake/dependencies/caors_pin.cmake)。
独立基准和宿主工具测试从安装包的 `Granit_CAORS_BUILD_VERSION` 或
`GranitShaderTools_CAORS_BUILD_VERSION` 读取工具版本并精确查找。普通消费无需加载工具。

[Slang SDK](../../cmake/dependencies/slang.cmake) 使用 `caors_cache_source(LAYOUT AS_IS)`
保留 ZIP 顶层布局。已有 `archives/slang-sdk-<摘要>.zip` 可直接离线复用，
解包到 `unpacked/slang-sdk/<摘要>`。若仅保留旧解包目录，可将 `GRANIT_SLANG_ROOT`
指向该目录。宿主已有 `slang::slang` 时直接复用。运行库构建不引入 Slang。
Tint 使用独立的[工具包清单校验](build.md#宿主着色器工具)。

### 可选宿主目标

源码集成时，宿主配置 CaorsBuild 并通过 `add_subdirectory` 引入 Granit 后，可调用
[目标解析函数](../../cmake/dependencies/integrations.cmake)。它们不属于安装包 API。

```cmake
granit_resolve_sdl3(window_lib ALLOW_SOURCE)
granit_resolve_imgui(ui_lib TARGET editor_imgui)
target_link_libraries(editor PRIVATE ${window_lib} ${ui_lib})
```

显式 `TARGET` 必须存在。未指定时 SDL3 优先使用 `SDL3::SDL3`，其次查找 SDL3 3.4 包。
ImGui 依次检查 `imgui::imgui`、`ImGui::ImGui`、`imgui`。docking 或自定义配置应传入
宿主实际使用的目标，保持头文件、编译定义和库一致。只有传入 `ALLOW_SOURCE` 且未找到目标
时才允许使用锁定源码。应用负责部署 SDL3 动态库，Granit 不安装这两个可选依赖。

验证源码回退时，使用具备 C 和 C++ 编译器的原生环境，执行以下命令。
测试工程禁用 SDL3 系统包查找，强制覆盖源码路径。

```sh
cmake -S tests/packaging/ui_dependencies -B build/ui-deps -G Ninja \
  -DTEST_UI_SOURCE=ON -DSDL_STATIC=ON -DSDL_SHARED=OFF
cmake --build build/ui-deps
ctest --test-dir build/ui-deps --output-on-failure
```

### ImGui 渲染适配验收

[宿主调用与关闭顺序](../design/integration/window-platform.md#171-imgui-渲染适配)
使用与宿主一致的 ImGui 目标。根工程可加 `-DGRANIT_GPU_TEST_IMGUI=ON`。
默认关闭。自定义目标可通过 `GRANIT_IMGUI_TARGET` 指定。
下面的独立消费者显式启用源码回退，使用已安装的
Granit、Caors 和 CaorsBuild。在有 Vulkan 设备的原生环境加
`-DGRANIT_GPU_TEST_LIVE=ON` 验证实际像素。Windows 还会运行 `imgui.live.surfaces`，
需要可创建窗口的桌面环境。Linux 可额外指定 `-DGRANIT_GPU_TEST_XCB=ON`，
通过 pkg-config 找到系统 xcb 并只链接到测试程序，在 X11 桌面或 Xvfb 下运行。
该用例在同一进程中验证双窗生命周期、ImGui 离屏像素和标准效果。

```sh
cmake -S tests/packaging/imgui -B build/imgui-test -G Ninja -DCMAKE_BUILD_TYPE=Release \
  "-DCMAKE_PREFIX_PATH=$PWD/build/gpu-sdk;$PWD/build/caors-sdk"
cmake --build build/imgui-test
ctest --test-dir build/imgui-test --output-on-failure
```

## SDK 许可文件

Granit 在安装数据目录的 `licenses/Granit` 提供项目 LICENSE。Vulkan 配置还安装
Volk、Vulkan-Headers、SPIRV-Headers 和 SPIRV-Reflect 的许可文件。随源码构建的 Caors
在自己的前缀提供 `doc/caors/LICENSE` 和 `licenses/caors/glm/copying.txt`。
[部署检查](ci.md#安装迁移和运行目录)检查这些文件。发布时另按实际制品核对引入的工具链、
Web Port、可选组件、NOTICE 和许可证清单。

[候选 SDK](release.md#单个-sdk-离线复核)额外随 Caors 前缀提供
`share/licenses/caors-build/LICENSE`，Vulkan 包在 SPIRV-Reflect 许可旁提供
`COPYRIGHT`。候选打包对照固定源码中的许可原文，遇到新增根目录 NOTICE 需先复核。

| 清单依赖 | 交付方式与范围 |
|---|---|
| caors | 与 GPU 同为静态或共享，使用同一运行库 |
| caors-build、glm | 随 Caors 分发 CMake 模块和头文件 |
| volk、SPIRV-Reflect | 编入 Vulkan 后端 |
| Vulkan-Headers、SPIRV-Headers | 编译时使用，保留许可材料 |
| emdawnwebgpu | Web 应用最终链接时由工具链提供，按 Port 声明记录版本与 SHA-512 |

测试框架、桌面示例依赖和宿主着色器工具不随这七个运行库 SDK 分发。
离线构建 Web 应用仍需预置匹配的 Emscripten 和 Port。
