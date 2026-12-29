<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Granit contributors -->

# 在宿主中推进异步操作

已能[启动和关闭设备](../tutorials/device.md)后，按下表选择每轮需要保留的对象。
先用[无窗口程序](../../examples/headless/README.md)确认设备可用，再接入宿主事件循环。

在 Caors 任务中，链接 `caors::async` 和对应的 Granit 目标，在设备执行器上使用
`auto result = co_await std::move(request);`。以下类型均位于 `granit::rendering`。

| 目标与适配头 | 请求 | 成功值 |
|---|---|---|
| `granit::rendering` · [geometry_async.h](../../include/granit/integrations/caors/geometry_async.h) | `geometry_upload_request` | `geometry` |
| `granit::rendering` · [rendering_async.h](../../include/granit/integrations/caors/rendering_async.h) | `draw_pipeline_request` | `granit::gpu::graphics_pipeline` |
| `granit::rendering` · `rendering_async.h` | `prepared_material` | `prepared_material` |
| `granit::standard` · [standard_async.h](../../include/granit/integrations/caors/standard_async.h) | `post_request` | `post_filter` |
| `granit::standard` · `standard_async.h` | `environment_request` | `environment_map` |
| `granit::standard` · `standard_async.h` | `opaque_request`（含天空） | `forward_opaque` |
| `granit::standard` · `standard_async.h` | `forward_view_state::request` | `forward_recipe` |

先检查创建结果。等待时移交请求，原对象不能再取值。设备可移动，关闭后请求不会迁移到新设备。
几何、环境和其余请求的领域错误分别为 `caors::error`、`environment_issue` 和 `material_issue`，
另有登记失败 `caors::submit_error` 和等待失败 `caors::operation_failure`。通过 `spawn` 启动时先检查外层任务结果。首次执行前取消由
Caors 直接报告，尚无 Granit 返回值。进入等待后取消则由内层结果报告等待失败。
取消只停止等待与后续创建，宿主仍须推进已接纳的工作。

环境贴图须先完成 CPU 烘焙。环境和材质上传遇到可重试的容量拒绝时，等待对应设备
实际推进后重试。已接纳的上传只等完成。材质就绪后由宿主调用
`instance.publish(device, std::move(*ready))`，另查发布结果。期间编辑参数、重新准备或
更换设备仍可能使候选失效。见[查看器](../../examples/model_viewer/viewer.h)。直接轮询仍可用。

### 等待标准 Forward

每个视图保留一份 `forward_view_state`。在设备线程检查 `begin` 的结果后，直接等待本次准备。

```cpp
auto started = renderer.begin(device, state, input);
if (!started) {
  report(started.error());
  co_return;
}
auto recipe = co_await state.wait();
if (!recipe) {
  report(recipe.error());
  co_return;
}
```

`report` 由宿主提供。调用 `wait()` 即取得独占等待权。此时再次等待或调用 `try_take`
返回 `not_ready`。移动视图状态会转移等待和缓存。等待任务取消并退出后，可以重新等待
或轮询同一轮准备。放弃整轮时调用 `invalidate()`，旧等待返回 `stale`，可以立即开始新一轮。
销毁视图也会使等待失效。取得配方后仍由宿主构图和提交。

### 等待队列接纳上传

包含 `gpu_async.h`，在设备执行器上移交命令。仅容量不足且原命令可复用时，
等待原设备实际推进后再试。取消会放弃尚未接纳的命令。需要自己保留命令时使用同步提交。

```cpp
auto sent = co_await gpu::submit_request{device.default_queue(), std::move(commands)};
if (!sent) {
  report(sent.error());
  co_return;
}
if (!sent->accepted()) {
  report(*sent);
  co_return;
}
auto done = co_await std::move(*sent->observer);
if (!done)
  report(done.error());
```

外层错误表示登记或等待失败。成功取到回执后仍须检查接纳状态，接纳不明禁止重放。
如有回读，另行等待 `sent->download` 中的观察者。窗口图像的提交与呈现仍由宿主控制。

## 在事件循环中推进异步操作

在设备线程每轮调用一次 `instance.poll()`，随后检查各个在途操作。等待时保留请求，
返回宿主循环。不要在回调里重入推进，也不要每帧重新发起同一个请求。
[示例推进器](../../examples/common/application.h)在推进实例后执行至多一项协程任务。
[无窗口宿主](../../examples/headless/host.h)用 `co_await` 分别等待提交完成和回读结果。
窗口示例在等待期间继续处理退出事件。浏览器要让出事件循环才能收到后端通知。

| 操作 | 每轮检查 | 完成、取消与资源寿命 |
|---|---|---|
| [设备和资源请求](../../include/granit/gpu/device.h) | `request.try_take()` 外层空表示等待 | 成功时移动取得对象。结果只能取一次。取消或销毁请求放弃未取结果 |
| [几何上传](../reference/rendering.md#几何与绘制) | `request.try_take(device)` | 上传完成交付几何。取消等待后仍需推进设备 |
| [材质](../../include/granit/rendering/material.h) | `instance.try_publish(device, candidate)` 外层空表示等待 | 可能提交上传。成功即发布全部用途，返回新快照。释放候选放弃发布 |
| [标准前向](../../include/granit/standard/forward/forward.h) | `state.try_take(device)` 外层空表示等待 | 准备可提交上传，成功取得一次配方。失效只清除此视图的等待和缓存 |
| [阴影](../../include/granit/standard/shadow/shadow.h) | `cache.poll(device)` 外层空表示等待 | `begin` 的布尔值表示缓存命中。准备完成后由主图写入阴影，放弃时调用 `invalidate()` |
| [渲染图](../../include/granit/render_graph/graph.h) | `execution.poll(device)` 成功值为 false 时等待 | true 后显式提交。外部资源由宿主保活至接纳，`reset()` 放弃准备和缓存 |
| [拾取](../../include/granit/standard/picking/picking.h) | `request.try_take(device, scene)` 外层空表示等待 | 成功值为空表示背景。宿主保留几何内容，取值时须可安全读取场景 |
| 提交与回读 | 分别检查 `observer->status()` 和 `download->status()` | 提交完成仍可能回读失败。放弃观察不会撤销已接纳工作 |
| [关闭](../tutorials/device.md) | 发出 `request_close()` 后继续推进到 `close_status().drained()` | 停止新工作，排空后另查 `error()`。排空和无故障是两个条件 |

提交后先按[提交回执](../reference/gpu.md#提交回执)判断能否重试。通过图执行时，
先检查[图执行错误](../reference/render-graph.md#执行与恢复)，外层成功后再检查回执。

```cpp
auto receipt = queue.submit(commands);
if (receipt.retry_after_poll())
  return; // 保留命令，下轮推进后再试
if (!receipt.accepted()) {
  char text[256];
  report(receipt.format_fault(text)); // 宿主立即记录，按 status 决定恢复或关闭
  return;
}
observe(std::move(receipt)); // 宿主保存完成和回读观察者，停止提交这批命令
```

即使原命令可复用，未初始化读取也要先补写资源。遇到 `indeterminate` 必须停止新工作并排空。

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
[无窗口前向示例](../../examples/headless/forward_rendering.cpp)使用协程等待候选，
随后显式调用 `mat.publish` 和 `mat.current`。

### 可选的宿主唤醒

创建实例时可用 `gpu::instance_desc::progress` 传入借用的上下文指针和
`void (*wake)(void*) noexcept`。回调和上下文必须活到实例排空。当前单线程 WebGPU
在队列完成和部分错误作用域返回时发出提示，包括失败路径。回调可能在登记期间触发。
只安排稍后的设备线程迭代，允许合并多次提示。不要在回调里调用 Granit、WebGPU、
恢复协程或等待锁。请求结果仍由宿主调用 `instance.poll()` 推进并交付。

`instance.pending_wakeup()` 表示当前有登记了提示的在途操作。可先做有限次快速推进，
仍有提示待返回时设置超时兜底，暂缓下一次轮询。提示和超时只应恢复一次。
等待范围不覆盖所有操作，例如映射、初始化和窗口事件。返回 false 也不表示设备空闲。
退出时停止退避并持续推进，直到实例、执行器和外部任务排空。
未指定回调时保留原轮询行为。Vulkan 当前不发提示，查询返回 false。

[查看器](../../examples/model_viewer/platform.h)通过浏览器事件循环恢复宿主。
Caors 完成源负责向协程交付结果，手动执行器仍须宿主推进。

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
完整流程见[安装消费者](../../tests/backends/common/async.cpp)。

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
