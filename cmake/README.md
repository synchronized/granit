# CMake 构建目录

根项目选择运行库、示例和可选宿主 Shader Tools。
[运行库编排](runtime.cmake)在 GPU 目录组织 Render Graph、Rendering、Standard 和安装导出。
[测试注册](../tests/packaging/register.cmake)只在根工程或独立 GPU 入口启用测试时加载。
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
- `granit_version.cmake` 保存最近发布的 SDK 版本。
- `toolchain/` 管理宿主着色器工具链。打包 Tint 时使用
  [许可证收集脚本](assets/collect_license_bundle.cmake)。
