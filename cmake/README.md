# CMake 构建目录

[根工程](../CMakeLists.txt)负责依赖、开关和安装包。CaorsBuild 提供平台、编译器、
链接模式、警告和源码缓存。命令见[构建指南](../docs/guides/build.md#选择源码入口)。

- [库目录](../src/CMakeLists.txt)按依赖顺序加入各模块。模块声明各自的目标、头文件和安装集。
- [安装导出](packaging/install.cmake)生成 [Granit 包](packaging/GranitConfig.cmake.in)。
  [宿主库](../src/shader_tools/CMakeLists.txt)也从根工程配置，使用
  [单独的包](packaging/GranitShaderToolsConfig.cmake.in)。
- [工具](../tools/CMakeLists.txt)、[示例](../examples/CMakeLists.txt)和
  [测试](../tests/CMakeLists.txt)分别组织。安装消费检查见[测试注册](../tests/packaging/register.cmake)。
- [dependencies/granit.cmake](dependencies/granit.cmake) 统一解析运行库和源码锁。
  [Caors 版本锁](dependencies/caors_pin.cmake)统一维护运行库与 CaorsBuild 的版本和归档摘要。
  [自举模块](dependencies/caors_build.cmake) 负责加载工具和配置缓存。
- [源码清单](dependencies/catalog.cmake)集中声明第三方源码的版本、地址和摘要。
  [反射对象](dependencies/spirv.cmake)供 GPU 和 Shader Tools 共用。
  [可选集成](dependencies/integrations.cmake)优先复用 SDL3 与 ImGui 宿主目标。
- [dependencies/catch2.cmake](dependencies/catch2.cmake) 仅在新架构测试中加载。
  解析优先级与缓存约定见[第三方依赖与缓存](../docs/guides/third-party-dependencies.md)。
- `granit_version.cmake` 保存当前源码版本，发布门禁用它核对版本页和变更记录。
- `toolchain/` 管理宿主着色器工具链。打包 Tint 时使用
  [许可证收集脚本](assets/collect_license_bundle.cmake)。
