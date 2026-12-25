<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Granit contributors -->

# 复合请求的 Caors 协程适配草案

遵循 [API-07](../public-api.md#api-07-可选协程适配)。前两批已实现，其余按阻塞点分别评估。
当前可用接口见[异步指南](../../guides/async.md)。宿主保留事件循环、执行器、任务作用域和
发布时机。首批适配绘制管线与后处理。

## A1　哪些操作能等通知

下表按实际阻塞点分类。同一请求可能先等待创建，再遇到队列容量不足，最后等待提交完成。
GPU 操作和几何上传已有协程入口。其余操作按下表区分推进条件。

| 操作与源码 | 当前等待条件 | 建议 |
|---|---|---|
| [GPU 请求、提交、回读](../../../include/granit/integrations/caors/gpu_async.h) | 独占创建请求、可复制的提交和回读观察各有终态通知 | 沿用直接等待。包括设备、映射、资源、交换链创建 |
| [几何上传](../../../include/granit/integrations/caors/geometry_async.h) | 已能等待缓冲区与上传提交。未接纳且允许重试时让出执行权 | 复用现有适配，单独验证重试时的推进顺序 |
| [绘制管线](../../../src/rendering/material.cpp) | 布局与顶点、片元模块均就绪后才能请求图形管线 | 首批。保留并发创建与任一分支失败时的清理 |
| [后处理](../../../src/standard/post/post.cpp)、[无光照](../../../src/standard/forward/unlit.cpp) | 前者先等绑定布局，两者都依赖绘制管线 | 后处理验证嵌套等待。无光照沿用同一机制，按调用需求扩展 |
| [环境贴图](../../../src/standard/environment/environment.cpp) | 纹理创建后可并行请求视图和上传。提交可能被要求稍后重试 | 第二批。只覆盖 GPU 准备，CPU 烘焙不在等待范围内 |
| [材质](../../../src/rendering/material.cpp) | 主用途与附加用途各自准备资源和上传。发布另查实例、票据与修订 | 第二批只交还就绪候选。编辑或设备重建后仍可能发布失败 |
| [Forward](../../../src/standard/forward/renderer.cpp)、[阴影](../../../src/standard/shadow/shadow_cache.cpp)、[不透明绘制](../../../src/standard/forward/opaque.cpp) | 视图状态持有待处理任务和缓存，组合阴影、天空、场景管线与上传 | 内部可复用叶子通知。保留视图失效、重新开始和取配方的时机 |
| [Canvas](../../../src/standard/canvas/canvas.cpp)、[调试绘制](../../../src/standard/debug/debug_world.cpp)、[文字](../../../src/standard/text/text.cpp) | 创建资源、准备管线或分批提交上传，可能涉及图集状态 | 分别验证容量重试、部分成功和图集更新，暂保留分步接口 |
| [ImGui](../../../include/granit/integrations/imgui/renderer.h) | 纹理和 Canvas 准备后仍需向当前帧发布 | 保留帧内发布与取消、解绑顺序 |
| [拾取](../../../src/standard/picking/picking.cpp) | 资源、上传、图执行、回读之后还要验证当前场景对象 | 取值时由宿主提供场景，区分等待、背景和对象失效 |
| [图执行](../../../src/render_graph/execution.cpp) | 准备临时资源时复核导入，提交时再次验证，窗口目标还需有效图像 | 保留显式准备和提交。准备完成、命令已接纳和 GPU 完成是三个时点 |
| [交换链、帧和关闭](../../../include/granit/gpu/device.h) | 重配置、取得图像、呈现与排空取决于窗口、租约和实例推进 | 保留宿主循环。最小化、尺寸变化及关闭不能只等一个 GPU 请求 |

## A2　调用契约

沿用 `granit::rendering` 和可选头文件，分别放在
`granit/integrations/caors/rendering_async.h` 与 `standard_async.h`。
调用方按使用层链接现有目标和 `caors::async`。GPU Core 不增加调度器依赖。

```cpp
// rendering_async.h，第一批
caors::task<gpu::await_result<gpu::graphics_pipeline, material_issue>>
await_draw_pipeline(const gpu::device&, draw_pipeline_request);

// standard_async.h，第一批
caors::task<gpu::await_result<post_filter, material_issue>>
await_post(const gpu::device&, post_request);

// standard_async.h，第二批
caors::task<gpu::await_result<environment_map, environment_issue>>
await_environment(const gpu::device&, environment_request);

// rendering_async.h，第二批
caors::task<gpu::await_result<prepared_material, material_issue>>
await_material_ready(const gpu::device&, prepared_material);
```

请求按值移交。四个函数均仿照 [await_geometry](../../../include/granit/integrations/caors/geometry_async.h)
删除接受 `const gpu::device&&` 的重载，拒绝临时设备实参。
宿主在设备执行器上启动任务，保持设备原位至任务结束。
创建阶段的立即失败仍由 `begin` 或 `prepare` 报告。以材质为例，调用方可以选择在哪一帧发布。

```cpp
auto candidate = instance.prepare(device);
if (!candidate) {
  report(candidate.error());
  co_return;
}
auto ready = co_await rd::await_material_ready(device, std::move(*candidate));
if (!ready) {
  report(ready.error());
  co_return;
}
// 可移动到宿主的待发布队列，此处示意立即发布。
auto published = instance.publish(device, std::move(*ready));
if (!published)
  report(published.error());
```

这里 `rd` 指代 `granit::rendering`，`report` 由宿主提供。等待期间适配器不借用
`material_instance`。宿主需要在准备期间尽早拒绝过期候选时，继续调用 `try_publish`。
暂不提供接受可变视图、场景或图执行引用的通用等待函数。

### 推进、错误与取消

1. 同步轮询和协程共用请求原有的状态转换与错误映射。先消费已经就绪的结果。
   第一批只移交外层请求。对每个待定分支登记同一个唤醒节点，恢复或取消时解除全部登记。
   仅由原有 `try_take` 消费结果，通知不取值。
2. 绘制管线已有多个同时在途的子请求。保留并发，先处理已发生的失败，不能因串行等待某个
   未完成分支而延迟另一个分支的失败。同轮通知只恢复一次，后续创建操作在设备执行器上发起。
3. 沿用 `gpu::await_result<T, E>`。子请求的领域失败按原路径映射到 E，登记拒绝保留
   `caors::submit_error`，等待取消等保留 `caors::operation_failure`。
   取消后停止发起后续工作，已接纳提交继续退休，已登记的生产端不得引用退出的协程帧。
4. 只有 `retry_after_poll()` 允许的未接纳操作可以重试。一次 `caors::yield` 不保证
   宿主已经推进过实例。队列容量拒绝时登记在原设备上，实例轮转实际处理该设备后
   才唤醒等待者。接纳后改为订阅提交完成。取消时解除当前登记，不撤回提交。
5. 宿主关闭时停止产生新请求、取消等待并继续推进实例和执行器。作用域与实例均排空、
   检查关闭结果后才能释放执行器和卸载相关模块。浏览器每轮须交还事件循环。

### 分批验收条件

- 用可控完成顺序覆盖立即就绪、延迟、部分失败、登记拒绝、重复取值和跨设备误用。
  挂起期间增加空的宿主轮次，核对登记次数、续体恢复次数和提交次数，不用固定延时推断完成。
- 在登记前、部分完成后及提交接纳后取消。覆盖设备丢失、关闭排空和重建后旧候选拒绝。
  对照原轮询路径检查错误类别和最后成功的材质快照，验证无重复提交与发布。
- 独立安装消费者保持原有直接轮询选项，另用 Native Vulkan 和浏览器 WebGPU 验证协程路径。
  先迁移 Viewer 的后处理创建调用，在相同资源上分开测量就绪时间、恢复次数和画面回归。
  不把减少等待者唤醒次数等同于消除宿主轮询或缩短帧时间。
