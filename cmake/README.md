# CMake 构建目录

根项目编排 GPU Core、Render Graph、Rendering 和可选宿主 Shader Tools。
`src/gpu` 也支持单独配置。CaorsBuild 负责目标平台、编译器、链接模式、警告和源码缓存。
使用方式和独立安装前缀见[构建指南](../docs/guides/build.md#选择源码入口)。

- [dependencies/granit.cmake](dependencies/granit.cmake) 统一解析运行库和源码锁。
  [Caors 发布包](dependencies/caors_pin.cmake)供主工程和父工程测试共用。
  [自举模块](dependencies/caors_build.cmake) 负责加载工具和配置缓存。
- [源码清单](dependencies/catalog.cmake)集中声明第三方源码的版本、地址和摘要。
  [反射对象](dependencies/spirv.cmake)供 GPU 和 Shader Tools 共用。
  [可选集成](dependencies/integrations.cmake)优先复用 SDL3 与 ImGui 宿主目标。
- [dependencies/catch2.cmake](dependencies/catch2.cmake) 仅在新架构测试中加载。
  解析优先级与缓存约定见[第三方依赖与缓存](../docs/guides/third-party-dependencies.md)。
- `granit_web.cmake` 提供 WebGPU Port 配置，`granit_version.cmake` 保存发行线 SDK 版本。
- `assets/` 和 `vulkan/` 保留独立资产脚本和运行时打包工具。

## 发行线 SDK

[旧工程](../legacy/CMakeLists.txt) 单独配置，以下专用模块已移入 `legacy/cmake/`。

| 文件 | 角色 |
| --- | --- |
| `granit_options.cmake` | 构建选项（`BUILD_SHARED_LIBS`、`GRANIT_BUILD_*`、IDE 目标父目录等） |
| `granit_dependency_catalog.cmake` | 下载型第三方源码的锁定版本、URL、SHA-256 和 marker |
| `granit_dependency_cache.cmake` | 下载型第三方源码的共享缓存、校验和解压辅助函数 |
| `granit_platform.cmake` | 平台探测（Emscripten / XCB / Wayland 能力） |
| `granit_features.cmake` | 派生开关（`GRANIT_TESTING_ENABLED`、`GRANIT_NEEDS_*`） |
| `granit_utility.cmake` | 通用函数（输出目录、编译警告、枚举校验） |
| `granit_asset_paths.cmake` | 资产路径 |
| `granit_integration_dependencies.cmake` | SDL3 / ImGui 的集成 target 与获取策略 |
| `granit_shader_assets.cmake` | Shader 资产构建 |
| `granit_build_assets.cmake` | 资产构建入口 |
| `granit_modules.cmake` | 内部模块定义（math / material / pbr / scene / lighting） |
| `granit_render_pipeline_module.cmake` | RenderPipeline 模块 |
| `granit_package.cmake` | 打包 / 安装配置 |
| `granitConfig.cmake.in` | 包配置模板（生成 `granitConfig.cmake`） |

## `toolchain/`：Shader 工具链子系统

| 文件 | 角色 |
| --- | --- |
| `granit_shader_toolchain.cmake` | 工具链主模块（查找 / 下载 / 校验 DXC 与 Tint） |
| `GranitShaderToolchain.cmake` | 安装给下游的大小写稳定入口 |
| `GranitShaderToolchainLock.cmake` | 工具链锁定身份（版本 / 下载地址 / SHA256） |
| `download_shader_toolchain.cmake` | 下载工具链 |
| `generate_shader_toolchain_manifest.cmake` | 生成 manifest |
| `verify_shader_toolchain_manifest.cmake` | 校验 manifest |
| `package_shader_toolchain.cmake` | 打包工具链 |

## `assets/`：独立资产脚本

由 `cmake -P` 独立调用，不在主构建图内。

| 文件 | 角色 |
| --- | --- |
| `fetch_flight_helmet.cmake` | 下载飞行头盔示例模型 |
| `fetch_model_viewer_environment.cmake` | 下载模型查看器环境 |
| `embed_binary.cmake` | 二进制文件嵌入 C 数组 |
| `collect_license_bundle.cmake` | 收集第三方许可证 |

## 安装

`toolchain/` 下由 `granit_package.cmake` 引用的文件会**平铺安装**到
`lib/cmake/granit/`，下游 `find_package(granit COMPONENTS AssetTools)` 后按安装目录
内的相对路径互相引用。
