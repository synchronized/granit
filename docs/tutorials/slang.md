<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Granit contributors -->

# 把一个 Slang 程序编译成两种目标格式

本课可独立完成，无需窗口和 GPU。按[宿主示例说明](../../examples/shader_program/README.md)
准备 GranitShaderTools、Slang SDK、`spirv-val` 和 Tint。
构建 `granit_shader_program`，运行时依次传入两个验证器的路径。

## 1. 找到源码和两个入口

打开 [main.cpp](../../examples/shader_program/main.cpp)。`color.slang` 是逻辑路径，
源码嵌在读取器返回的字符串中，无需新建文件。读取器对其他路径返回成功的空值，
表示文件不存在。找到两个带 `shader` 属性的函数。

- `vs` 从顶点编号生成裁剪空间位置。
- `fs` 返回红色。这个程序只编译和编码，不会显示红色三角形。

## 2. 对照请求和输出

`build_session::open` 取得源码快照和验证器路径。`roots` 指向 `color.slang`，
`targets` 同时请求 SPIR-V 和 WGSL。这里能自动配对唯一的顶点与片元入口，
因此直接调用 `compile_program`。

运行原程序，检查四行输出。每种格式应有两个阶段，每行包含实际入口名和正的字节数。
程序打印的是 `encode_stage` 编码后的制品大小。不要依赖固定大小或输出顺序。
失败时先检查诊断中的路径和消息，尤其是验证器路径与源码入口。

## 3. 只请求一种格式

把 `targets` 的声明临时改成下面这一行，重新构建并直接运行程序。

```cpp
target_profile targets[] = {{shader_format::spirv, "portable"}};
```

这次应只有两行 SPIR-V 输出。恢复原声明并重新构建，再运行
[示例的双端测试](../../examples/shader_program/README.md#验证两种输出)。
该测试要求两种格式都存在，单目标练习期间无法满足这个条件。

## 4. 对照运行库的加载入口

回看[前向示例](../../examples/headless/forward_rendering.cpp)里的
`shader_library::load_encoded(standard_shaders::stages)`。它加载的是配套工具生成的标准库。
本课程序没有写出文件，也不会替换 `standard.h`。要交付自己的制品，还需保存编码结果，
指定逻辑名称并由运行库加载。见[缓存与运行库交接](../reference/shader-tools.md#缓存与运行库交接)。
