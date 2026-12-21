<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Granit contributors -->

# 迁移到 Granit 0.80.0

## 使用安装包

在新的安装前缀中安装运行库，避免旧目录残留。将调用方的 `find_package(GranitGPU ...)`
改为以下形式，原有组件和链接目标保持不变。

```cmake
find_package(Granit CONFIG REQUIRED COMPONENTS standard)
target_link_libraries(app PRIVATE granit::standard)
```

使用 `CMAKE_PREFIX_PATH` 时提供 Granit 和匹配的 Caors 前缀。直接指定包目录时将
`GranitGPU_DIR` 换为 `Granit_DIR`，默认指向 `<prefix>/lib/cmake/Granit`。
检查组件的脚本改读 `Granit_<组件>_FOUND`。许可证目录改为 `share/licenses/Granit`。
独立的 `GranitShaderTools` 包名不变。

## 使用源码

- 将 `cmake -S src/gpu` 改为在仓库根目录执行 `cmake -S .`，使用新的构建目录。
  父工程将 `add_subdirectory` 指向 Granit 根目录。仅需 GPU 时构建 `granit_gpu` 目标。
- 父工程同步升级 [CaorsBuild 与离线缓存](third-party-dependencies.md#宿主工具缓存)。
  固定源码包的工程还需更新版本和摘要。
- 将 `cmake -S src/shader_tools` 改为
  `cmake -S . -B build/host -DGRANIT_BUILD_RUNTIME=OFF -DGRANIT_BUILD_SHADER_TOOLS=ON`。
  请创建新目录，旧缓存记录的源码入口不同。交叉编译仍需单独的本机工具链。
  桌面单配置生成器默认把命令行工具从 `compiler/` 移到 `bin/`。
  在 CMake 中可直接使用 `$<TARGET_FILE:granit_shader_compiler>`。

参照[构建指南](build.md#选择源码入口)完成配置、编译和安装验证。
