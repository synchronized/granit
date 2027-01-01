<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Granit contributors -->

# Granit

Granit 是面向桌面 Vulkan 和浏览器 WebGPU 的 C++20 渲染库。引擎可以直接管理设备、
资源和命令，也可以通过渲染图、场景快照和标准渲染组件绘制模型。宿主负责窗口与事件循环。

## 从源码构建

准备 CMake 3.23 以上版本、C++20 编译器和对应的构建工具。首次配置需要获取依赖。
查看器需要 Vulkan 设备和 `spirv-val`，请先检查[构建环境](docs/guides/build.md#环境要求)。
以下命令在仓库根目录运行。

```powershell
cmake --preset windows-clang-debug -DGRANIT_BUILD_EXAMPLES=ON
cmake --build --preset windows-clang-debug
ctest --preset windows-clang-debug --output-on-failure
.\build\windows-clang-debug\bin\granit_model_viewer.exe
```

[桌面查看器](examples/model_viewer/README.md)默认展示 FlightHelmet。按住鼠标左键拖动旋转，
滚轮缩放。其他平台、离线构建和安装步骤见[构建指南](docs/guides/build.md)。

## 接入应用

以下用法适用于当前源码。旧版用户见[构建迁移](docs/guides/migrate-0.80.0.md)。
已安装 Granit 和匹配的 Caors SDK 时，将两个安装前缀加入 `CMAKE_PREFIX_PATH`。
已有 C++20 目标 `app` 可直接使用设备接口。

```cmake
find_package(Granit CONFIG REQUIRED)
target_link_libraries(app PRIVATE granit::gpu)
```

需要标准渲染时，请求 `standard` 组件并链接 `granit::standard`。
[组件与头文件](docs/reference/modules.md)列出了各层的链接目标和示例。

- [文档中心](docs/README.md) · [第一个设备请求](docs/tutorials/device.md) · [开发指南](docs/guides/development.md)
- [架构](docs/concepts/architecture.md) · [路线图](docs/roadmap.md) · [许可证](LICENSE)

## 源码版本与下载

**当前源码版本：0.100.0** · [接入与验收](docs/versions/v0.100.0.md)

[0.100.0 发布页](https://github.com/synchronized/granit/releases/tag/v0.100.0)在发布后提供源码和校验文件。
使用 [0.80.0](https://github.com/synchronized/granit/releases/tag/v0.80.0) 时请配套使用该版头文件与工具。

> **旧版 SDK：0.74.1。** [Granit 0.74.1 Release](https://github.com/synchronized/granit/releases/tag/v0.74.1)
> 使用[独立版本文档](https://github.com/synchronized/granit/blob/5416b6d21e10ec63f9804a3400130942998dc426/legacy/docs/README.md)。本页构建和接入说明适用于当前源码。
