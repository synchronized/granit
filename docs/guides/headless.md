<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Granit contributors -->

# 从无窗口上传到标准前向渲染

三个桌面运行库示例均无需窗口、SDL3、ImGui 或外部模型。选择最接近目标的程序开始。
[宿主循环](../../examples/headless/host.h)负责请求设备、等待结果和排空，等待时主动推进实例。
浏览器应用须跨事件循环推进，不能照搬桌面等待循环。

| 示例及链接目标 | 运行结果 | 重点 |
|---|---|---|
| [gpu_minimal](../../examples/headless/gpu_minimal.cpp) · `granit::gpu` | 读回 4 字节，小端设备首字节 42 | 同一编码器中先上传后回读 |
| [graph_minimal](../../examples/headless/graph_minimal.cpp) · `granit::render_graph` | 读回 4 字节零值 | 显式声明清零与下载依赖，下载是副作用 |
| [forward_rendering](../../examples/headless/forward_rendering.cpp) · `granit::standard` | 读回 128×128 RGBA8，共 65536 字节 | 创建三角形、批量编辑材质、发布场景并追加回读 Pass |

## 从根工程运行

按[桌面构建条件](model-viewer.md#新架构桌面示例)准备着色器工具。Windows 示例命令如下。

```powershell
cmake --preset windows-clang-debug -DGRANIT_BUILD_EXAMPLES=ON
cmake --build --preset windows-clang-debug --target granit_gpu_minimal granit_graph_minimal granit_forward_rendering
./build/windows-clang-debug/bin/granit_gpu_minimal.exe
./build/windows-clang-debug/bin/granit_graph_minimal.exe
./build/windows-clang-debug/bin/granit_forward_rendering.exe
```

## 从安装包构建

仅需前两个程序时省略 `GRANIT_STANDARD_SHADER_HEADER`。前向程序需要 standard 组件和
[配套宿主工具生成的标准头](build.md#宿主着色器工具)，运行时无需加载编译器。
将路径替换为本机 SDK 前缀及生成文件路径，Windows 共享构建运行前将安装包 bin
目录加入当前进程的 PATH，保持 Caors 与 Granit 版本、配置和链接类型匹配。

```sh
cmake -S examples/headless -B build/headless -G Ninja -DCMAKE_BUILD_TYPE=Release   -DCMAKE_PREFIX_PATH=/path/to/sdk -DGRANIT_STANDARD_SHADER_HEADER=/path/to/standard.h
cmake --build build/headless
```

## 单独编译 Slang Program

[宿主示例](../../examples/shader_program/main.cpp)内置两个 Slang 入口，无需窗口或 GPU。
先按[宿主工具指南](build.md#宿主着色器工具)安装 GranitShaderTools 及匹配的 Caors。
配置时指定 SDK 前缀和锁定的 Slang SDK，运行时传入两个可信验证器的路径。
Windows 共享构建需保证匹配的 Caors DLL 可加载。

```sh
cmake -S examples/shader_program -B build/shader-example -G Ninja   -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH=/path/to/host-sdk   -DGRANIT_SLANG_ROOT=/path/to/slang-sdk
cmake --build build/shader-example
./build/shader-example/granit_shader_program /path/to/spirv-val /path/to/tint
```

在创建会话的线程同步调用 `compile_program`。reader 返回成功空值表示路径不存在。
任何分析、配对、计划或验证失败都只交付诊断。成功时分别输出 SPIR-V、WGSL 顶点和
片元入口的阶段制品大小。该示例不写入文件。

## 添加第二个视图

1. 两个 `view` 消费同一场景快照，各自传入 `camera` 和输出像素尺寸。共用一次创建的
   `forward_renderer`，为每个视图保留一个 `forward_view_state`。
2. 将成功更新的视图传给 `forward_input.scene_view`，在同一设备线程分别调用
   `renderer.begin(device, state, input)`。begin 返回后可释放输入。等待期间交替推进两个状态，宿主调用 `instance.poll()`，再检查
   `state.try_take(device)`。空值表示等待，失败时不要继续使用该轮结果。
3. 若等待期间输出尺寸或格式已改变，丢弃旧结果并重新准备。否则从 `recipe.color`
   接入自定义通道，完成实例化、构图、执行准备后提交。
   窗口呈现可参考[查看器](../../examples/model_viewer/viewer.h)追加界面和编码通道的方式。
4. 停止一个视图时释放它的状态或调用 `invalidate()`。另一个视图可继续推进。
   状态移动会转移缓存和准备中的工作。在途 GPU 提交仍须按[关闭约定](../tutorials/device.md)排空。
