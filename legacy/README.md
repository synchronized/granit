<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Granit contributors -->

# Granit 发布线归档

> 本页保留 v0.74.1 的用法。命令从仓库根目录运行。[当前源码入口](../README.md)。

[![Windows](https://github.com/synchronized/granit/actions/workflows/windows.yml/badge.svg)](https://github.com/synchronized/granit/actions/workflows/windows.yml) [![Linux](https://github.com/synchronized/granit/actions/workflows/linux.yml/badge.svg)](https://github.com/synchronized/granit/actions/workflows/linux.yml) [![Release](https://img.shields.io/github/v/release/synchronized/granit)](https://github.com/synchronized/granit/releases/latest) [![License: MIT](https://img.shields.io/badge/License-MIT-yellow.svg)](../LICENSE)<br>
Granit 是面向桌面 Vulkan 与浏览器 WebGPU 的 C++20 渲染库，服务游戏引擎与图形工具开发。
项目通过 C ABI 隔离动态库边界，并在其上提供现代 C++20 RAII 包装；普通用户无需接触后端原生
类型、句柄和生命周期管理。

> **最新发布版本：0.74.1。** 0.x 不保证 API/ABI 稳定；升级前请阅读
> [变更记录](../CHANGELOG.md)和[兼容策略](docs/reference/compatibility.md)。

根目录默认构建新架构，可复用宿主 Caors 或按锁定版本自动构建，见[构建入口](docs/guides/build.md#选择源码入口)。
本页发布包、示例和 C ABI 对应 [legacy/](CMakeLists.txt)，使用其独立预设。

## 项目定位

Granit 不是 Vulkan API 的逐项重命名，而是围绕实际渲染任务提供分层能力：

```text
Scene / View / Material
          -> Render Pipeline（默认整帧策略）
          -> Render Graph（公共或参考管线内部，Pass 与资源依赖）
          -> Renderer / Command Recorder（GPU 执行）
          -> 私有 HAL -> Vulkan / WebGPU（内部后端）
```

使用者可以按需要选择层级：

- 使用完整 Render Pipeline，快速获得默认 Forward PBR 渲染路径。
- 扩展默认 Pipeline 和 Material，插入自定义效果。
- 直接使用核心 Renderer 和实验性的公共 Render Graph 自行组织渲染流程。

Granit 采用“Bring Your Own Engine”边界，不接管使用者的 ECS、Scene Graph、资产数据库或完整
应用生命周期。

## 核心特点

- **统一多后端接口**：同一套公共 API 驱动桌面 Vulkan 与浏览器 WebGPU，不暴露后端原生类型。
- **C ABI 边界**：`.h` 提供 C11 可表达接口，适合动态库和其他语言绑定。
- **现代 C++20 包装**：`.hpp` 提供强类型、移动语义和 RAII。
- **安全资源句柄**：64 位整数句柄带有类型、所属 Renderer 和 generation 校验。

当前实现状态与后续顺序见[路线图](docs/roadmap.md)。

## 当前可用模块

| 模块 | CMake 目标 | 稳定性 | 当前范围 |
|---|---|---|---|
| [核心 Renderer](docs/reference/renderer.md) | `granit::granit` | 0.x，未冻结 | GPU 资源、命令、Pipeline、同步与提交 |
| [参考渲染管线](docs/reference/render-pipeline.md) | `granit::render_pipeline` | 0.x，未冻结 | Forward PBR、Lighting、Canvas、Debug Draw 与 Text |
| [Window](docs/reference/window.md) | `granit::window` | 0.x，未冻结 | Win32、XCB、Wayland、浏览器窗口、输入与 Surface 接入 |
| [AssetTools](docs/reference/asset-tools.md) | `granit::asset_tools` | 实验性 | Shader、Material、Texture 与 Environment 离线构建和检查 |
| [第三方集成](docs/reference/third-party-integrations.md) | `granit::integration_sdl3`、`granit::integration_imgui`、`granit::integration_imgui_window` | 实验性 | SDL3 Surface、ImGui Draw Data 与可选 Window 输入适配 |

## 使用发布包

[Granit 0.74.1 Release](https://github.com/synchronized/granit/releases/tag/v0.74.1) 含 Windows/Linux x64 SDK、可选 Vulkan Runtime Bundle 及 `SHA256SUMS`；
普通使用者应选择 `-shared` 包，0.30.0 起只发布共享库 SDK。验证校验和并解压后，压缩包
内的顶层目录就是 CMake package 前缀：

```sh
cmake -S <your-source> -B <your-build> -DCMAKE_PREFIX_PATH=<granit-package>
cmake --build <your-build>
```

发布包只包含可分发 SDK；仓库示例及其资源需要从源码构建。
共享库还需位于运行时搜索路径：Windows 将包内 `bin` 加入 `PATH`，Linux 将包内 `lib` 加入
`LD_LIBRARY_PATH` 或按应用部署规则安装。源码构建、依赖要求和静态链接说明见
[构建与安装](docs/guides/build.md)；需要静态库时请从源码构建。

## 快速开始

构建需要 CMake 3.23+、支持 C++20 的 MSVC/Clang/GCC，以及 Ninja 或 Visual Studio 2022。
仓库已内置匹配版本的 Vulkan-Headers 与 Volk；默认 Vulkan 构建不要求完整 Vulkan SDK，运行时
仍需可用的 Vulkan loader 和显卡驱动。Emscripten WebGPU 的依赖和构建方式见
[构建与安装](docs/guides/build.md)。

查看当前平台可用的 CMake preset：

```sh
cmake -E chdir legacy cmake --list-presets
```

选择与平台匹配的 preset 进行配置、构建和测试，例如：

```sh
cmake -E chdir legacy cmake --preset windows-vs2022-debug
cmake -E chdir legacy cmake --build --preset windows-vs2022-debug
cmake -E chdir legacy ctest --preset windows-vs2022-debug
```

构建完成后可按需安装库、公共头文件和 CMake package：

```sh
cmake --install build/<preset-name> --prefix build/install
```

顶层构建默认同时生成示例和测试。Windows Clang 配置完成后可运行内部离屏 GPU Smoke：

```powershell
build/windows-clang-debug/bin/granit_gpu_offscreen_smoke.exe
```

完整构建说明见[构建与安装](docs/guides/build.md)，其他程序见[示例程序](docs/guides/examples.md)，
跨后端模型查看器见[Model Viewer 指南](docs/guides/model-viewer.md)，浏览器自动验证入口见
[WebGPU 平台 Smoke 指南](docs/guides/webgpu-browser-example.md)。

最小 C++20 程序只需包含聚合头并初始化 Renderer：

```cpp
#include <granit/granit.hpp>

#include <iostream>

int main() {
  granit::renderer renderer;
  const auto result = renderer.initialize({.application_name = "My Granit App"});
  if (!result) {
    std::cerr << "创建 Renderer 失败: " << result.message() << '\n';
    return 1;
  }

  // renderer 离开作用域时自动释放。
  return 0;
}
```

## CMake 集成

安装后通过 Config 模式链接核心 Renderer：

```cmake
find_package(granit CONFIG REQUIRED)
target_link_libraries(your_target PRIVATE granit::granit)
```

使用可选参考渲染管线：

```cmake
find_package(granit CONFIG REQUIRED COMPONENTS RenderPipeline)
target_link_libraries(your_target PRIVATE granit::render_pipeline)
```

使用可选 Window component：

```cmake
find_package(granit CONFIG REQUIRED COMPONENTS Window)
target_link_libraries(your_target PRIVATE granit::granit granit::window)
```

Window 不是核心 Renderer 的强制依赖，并直接提供窗口及输入事件；源码构建还可启用由 Window
System 管理生命周期的 SDL3 Backend。已经自行拥有 SDL3 或 GLFW 窗口的应用继续使用外部窗口
接入路径，具体边界见[窗口库接入](docs/guides/window-library-integration.md)；输入行为见
[Window 输入](docs/reference/input.md)。

```cmake
find_package(granit CONFIG REQUIRED COMPONENTS IntegrationSDL3 IntegrationImGui)
target_link_libraries(
  your_target PRIVATE granit::integration_sdl3 granit::integration_imgui
)
```

如果使用 `granit::window` 的输入事件，可改为请求 `IntegrationImGuiWindow` 并链接
`granit::integration_imgui_window`；不使用 Granit Window 的应用不需要该组件。完整依赖和所有权
边界见[SDL3 与 ImGui Integration](docs/reference/third-party-integrations.md)。

## 文档

使用指南、API 参考、架构说明、路线图和开发计划统一收录在
[Granit 文档中心](docs/README.md)。

项目文档的职责、模板和维护规则见[项目文档规范](../DOCUMENTATION_GUIDE.md)。

## 许可证

Granit 使用 MIT License 发布，详见 [LICENSE](../LICENSE)。
