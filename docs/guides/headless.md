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

## 在事件循环中推进异步操作

在设备线程每轮调用一次 `instance.poll()`，随后检查各个在途操作。等待时保留请求，
返回宿主循环。不要在回调里重入推进，也不要每帧重新发起同一个请求。桌面示例中的
`host.wait` 和 `host.finish` 仅供命令行使用。浏览器要让出事件循环才能收到后端通知。

| 操作 | 每轮检查 | 完成、取消与资源寿命 |
|---|---|---|
| [设备和资源请求](../../include/granit/gpu/device.h) | `request.try_take()` 外层空表示等待 | 成功时移动取得对象。结果只能取一次。取消或销毁请求放弃未取结果 |
| [材质](../../include/granit/rendering/material.h) | `instance.try_publish(device, candidate)` 外层空表示等待 | 可能提交上传。成功即发布全部用途，返回新快照。释放候选放弃发布 |
| [标准前向](../../include/granit/standard/forward/forward.h) | `state.try_take(device)` 外层空表示等待 | 准备可提交上传，成功取得一次配方。失效只清除此视图的等待和缓存 |
| [阴影](../../include/granit/standard/shadow/shadow.h) | `cache.poll(device)` 外层空表示等待 | `begin` 的布尔值表示缓存命中。准备完成后由主图写入阴影，放弃时调用 `invalidate()` |
| [渲染图](../../include/granit/render_graph/graph.h) | `execution.poll(device)` 成功值为 false 时等待 | true 后显式提交。外部资源由宿主保活至接纳，`reset()` 放弃准备和缓存 |
| [拾取](../../include/granit/standard/picking/picking.h) | `request.try_take(device, scene)` 外层空表示等待 | 成功值为空表示背景。宿主保留几何内容，取值时须可安全读取场景 |
| 提交与回读 | 分别检查 `observer->status()` 和 `download->status()` | 提交完成仍可能回读失败。放弃观察不会撤销已接纳工作 |
| [关闭](../tutorials/device.md) | 发出 `request_close()` 后继续推进到 `close_status().drained()` | 停止新工作，排空后另查 `error()`。排空和无故障是两个条件 |

先检查提交回执。仅 `accepted` 提供完成观察者，按需读取可选的下载结果。
仅在 `rejected_reusable` 且命令仍有效时考虑重试，先解决拒绝原因。
`rejected_consumed` 已消耗命令，`indeterminate` 接纳不明，均不得原样重放。

例如，首次调用 `auto candidate = mat.prepare(device);`，准备失败时保留旧快照。
成功后将候选保存在宿主状态中。每轮推进后只做以下检查，终态后停止轮询该候选。

```cpp
auto published = mat.try_publish(device, candidate.value());
if (!published)
  return; // 下一轮继续
if (published->failed()) {
  report(published->error()); // 由宿主记录错误
  return;
}
auto snapshot = std::move(*published).value();
```

临时资源仍由宿主保活至发布。需要自行选择发布帧时，沿用
[分步准备与发布](../design/rendering/material.md#127129-准备发布与迁移)。
实际调用见[无窗口前向示例](../../examples/headless/forward_rendering.cpp)。

## 在 Caors 协程中等待 GPU

链接 `granit::gpu` 和 `caors::async`，包含
[granit/integrations/caors/gpu_async.h](../../include/granit/integrations/caors/gpu_async.h)。
在设备线程的渲染执行器上启动 Caors 任务。以下片段省略宿主错误报告。

```cpp
auto opened = co_await instance.request_device();
if (!opened)
  co_return;
auto device = std::move(opened).value();
auto request = device.request_buffer(desc);
auto buffer = co_await std::move(request);
if (!buffer)
  co_return;
```

独占请求交给协程后不可再用。先检查回执为 `accepted` 及相应观察者存在，
然后分别用 `co_await std::move(*receipt.observer)` 和
`co_await std::move(*receipt.download)` 等待提交与回读。两者均可复制，
可将副本交给不同任务。按[接口契约](../design/public-api.md#api-07-可选协程适配)
区分 GPU 失败、登记拒绝和等待取消。

宿主每轮调用 `instance.poll()` 和执行器的 `render.poll_n(8)`，浏览器每轮返回
事件循环。取消等待不撤销已接纳的工作。关闭时停止发起新工作，请求实例关闭，
继续推进到相关作用域与实例均已排空，检查关闭错误，再释放执行器及插件。
完整流程见[安装消费者](../../tests/packaging/caors_async/main.cpp)。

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
