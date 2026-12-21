<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Granit contributors -->

# 单独编译 Slang Program

[宿主示例](main.cpp)内置两个 Slang 入口，无需窗口或 GPU。
先按[宿主工具指南](../../docs/guides/build.md#宿主着色器工具)安装 GranitShaderTools 及匹配的 Caors。
配置时指定 SDK 前缀和锁定的 Slang SDK，运行时传入两个可信验证器的路径。
Windows 构建会将 Slang DLL 和动态链接时使用的 Caors DLL 复制到示例程序目录。

```sh
cmake -S examples/shader_program -B build/shader-example -G Ninja \
  -DCMAKE_BUILD_TYPE=Release "-DCMAKE_PREFIX_PATH=/path/to/host-sdk;/path/to/caors" \
  -DGRANIT_SLANG_ROOT=/path/to/slang-sdk
cmake --build build/shader-example
./build/shader-example/granit_shader_program /path/to/spirv-val /path/to/tint
```

在创建会话的线程同步调用 `compile_program`。reader 返回成功空值表示路径不存在。
任何分析、配对、计划或验证失败都只交付诊断。成功时分别输出 SPIR-V、WGSL 顶点和
片元入口的阶段制品大小。该示例不写入文件。

## 验证两种输出

在仓库根目录用上面的 SDK 配置后，开启测试并指定验证器。成功时
[检查脚本](tests/run.cmake)应在每种格式下找到两个大小非零的阶段。

```sh
cmake -S examples/shader_program -B build/shader-example -DBUILD_TESTING=ON \
  -Dvalidator=/path/to/spirv-val -Dtint=/path/to/tint
cmake --build build/shader-example
ctest --test-dir build/shader-example --no-tests=error --output-on-failure
```
