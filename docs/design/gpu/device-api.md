<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Granit contributors -->

# 设备启动与退出的候选 API

[使用与验收](../public-api.md) · [GAF15–29](../architecture.md) · [宿主推进](../integration/window-platform.md)

以下为使用侧评审后的 C++ 候选调用。`gpu` 是 `granit::gpu` 的别名。`app`、`report`、
`start_work` 和宿主事件调度属于应用。示例尚未进入公共头。

## 返回值约定

公共接口直接使用 Caors 类型，见[已确认的消费边界](../caors-integration.md)。
以下签名仍是建议。普通同步创建返回 `caors::result<T>`。需要报告能力差异的请求可用
`caors::result<T, gpu::request_error>`，错误至少含 `caors::error` 和失败阶段。
后端确知缺失项时附所需值和可用值。无法区分无设备与能力不符时报告未匹配，
不得编造差异。`report` 在结果离开作用域前复制或移动所需信息。

## 默认路径 · 无窗口启动

宿主在启动时只发起一次请求，把请求保存在应用状态中。每次启动事件调用一次 `tick_start`。
`start_work` 接管设备，切换到工作阶段。`report` 保存错误并退出启动阶段。

```cpp
struct app {
  gpu::device_request opening = gpu::request_device();

  void tick_start() {
    auto ready = opening.poll();
    if (!ready) return;  // 尚未交付结果，交还控制权
    if (!ready->ok()) {
      report(ready->error());
      return;
    }
    auto device = std::move(*ready).value();
    start_work(std::move(device));
  }
};
```

设备与适配器请求的 `poll()` 建议返回 `std::optional<caors::result<T, gpu::request_error>>`。
外层空仅表示等待，内层失败保存领域错误。
启动阶段可立即失败，统一由第一次轮询交付。即使立即成功也不返回半初始化 Device。
请求只移动，首次取得终态后停止轮询，重复提取应得到明确的已取走错误。请求必须拥有或复制
异步使用的输入。放弃请求撤销用户观察，后端保留迟到回调和已取得对象所需的清理责任。

默认路径建议同时支持 `request_device(desc)`。仅提出限制的调用者无需拆开 Instance 和 Adapter。
`start_work` 在接管 Device 后按需调用 `device.default_queue()`，避免在初始化阶段就保存借用。
轮询只在宿主指定的线程执行，不允许多个观察者争抢结果。等待时不反复创建请求。
与先查询 `ready()` 再取值相比，一次轮询少一次状态查询，但调用方必须先分辨等待，再判断成败。
应验证等待、首轮即失败、延迟成功和重复提取，尤其不能把外层有值当成设备创建成功。

## 高级路径 · 按能力选择

工具需要先向用户展示候选设备能力，再创建逻辑设备。要求至少能创建 `bytes_needed` 字节的缓冲区。宿主只发起一次选择请求，
后续事件按当前阶段推进。`pending_adapter`、`pending_device`、`desc` 和 `instance` 是应用的持久成员。
`desc` 是默认初始化的 `gpu::device_desc`，选择和启用共用一份要求。
`open_instance` 是宿主自定义的启动步骤。每一步失败都终止当前路径并释放已取得的对象。

```cpp
// open_instance
auto created = gpu::create_instance({});
if (!created.ok()) return report(created.error());
instance = std::move(created).value();
desc.required_limits.max_buffer_size = bytes_needed;
pending_adapter = instance.request_adapter(desc);
```

适配器阶段每次事件执行以下片段。成功后切换到设备阶段。

```cpp
auto selected = pending_adapter.poll();
if (!selected) return;
if (!selected->ok()) return report(selected->error());
auto adapter = std::move(*selected).value();
show_capabilities(adapter.limits());
pending_device = adapter.request_device(desc);
```

设备阶段每次事件执行以下片段。

```cpp
auto opened = pending_device.poll();
if (!opened) return;
if (!opened->ok()) return report(opened->error());
auto device = std::move(*opened).value();
if (device.limits().max_buffer_size < bytes_needed) {
  return report_and_close(std::move(device));
}
start_compute(std::move(device));
```

三段分别位于不同宿主函数，`bytes_needed`、`show_capabilities`、`report_and_close` 和 `start_compute` 由宿主提供。
`report_and_close` 报告实际限制不符，接管设备并走下文的关闭流程。
候选 `create_instance` 只建立本地入口，可能等待的探测交给请求。若实现需要等待才能建立实例，
应把该步骤也纳入请求，不能在浏览器主线程忙等。适配器选择与设备启用分别验证硬性要求，
偏好可降级。首版高级路径按条件请求一个匹配项，不要求所有后端都能枚举完整设备列表。
需要呈现时另按[平台约束](../integration/window-platform.md)提前声明需求。

| 对象 | 使用范围与错误反馈 |
|---|---|
| Instance | 应用持有入口。请求接管后续操作必需的状态，销毁局部描述不会使回调悬空。 |
| Adapter | 表示候选能力。没有匹配项或缺少某项限制时报告选择阶段和可获得的差异。发起设备请求后允许释放局部 Adapter。 |
| Device | 成功后查询实际启用的功能和限制。移动保留设备身份，重建取得新身份。部分创建失败不交付 Device。 |
| Queue | `default_queue()` 借用设备的单一通用队列。移动设备不改变队列归属。关闭后拒绝普通提交，失效、跨设备或不支持的操作返回错误。 |

[现有 Vulkan 路径](../../../src/backend/vulkan/physical_device.cpp)按设备列表筛选，
[现有 WebGPU 路径](../../../src/backend/webgpu/device.cpp)通过请求回调取得适配器和设备。
这解释了推荐的按条件选择和统一轮询方式。后端实现细节仍由各自适配层处理。

## 停止工作后

建议宿主在同一推进线程操作请求、设备和队列，示例不承诺并发调用。
建议明确区分业务错误与排空证据。宿主停止普通工作，执行一次
`closing = device.request_close()`，保留 Device 和宿主设施。后续即使不绘制也推进关闭。
原草案在收到一次性失败后无法继续轮询同一请求。建议关闭使用可持续推进的操作，
`poll()` 返回含 `drained()` 和 `error()` 的进度快照，错误用 `caors::error` 表达。

```cpp
auto progress = closing.poll();
if (progress.error().failed()) report_once(progress.error());
if (!progress.drained()) return;
finish_close();  // 宿主停止推进并按顺序释放对象
```

`report_once` 由宿主去重。已报告丢失仍可等待，排空后错误仍保留。`finish_close` 先销毁
关闭操作、设备及其余依赖，再释放宿主设施。若无法证明安全，保持未排空并报告阻塞，
不得因超时、取消观察或设备丢失直接释放。浏览器每次有限推进后返回事件循环。

## 启动中退出

默认路径没有显式 Instance。建议宿主在退出事件中对未取走的请求调用一次 `opening.cancel()`，
保留请求并在后续事件继续 `poll()`。取消不保证底层创建立即终止。

| 取消与完成的顺序 | 宿主的下一步 |
|---|---|
| 仍在等待 | 每次事件有限推进，不能销毁回调依赖的设施 |
| 已交付成功或成功先于取消生效 | 接管设备并走关闭流程，不启动普通工作 |
| 取消生效或初始化失败 | 报告一次结果。只有请求承诺外部借用已解除或可靠移交，宿主才可退出 |

直接丢弃请求只能撤销观察。013–015 必须明确默认路径的最后推进者，并验证无显式 Instance
时的迟到回调。若后端必须依赖宿主继续驱动，应公开可保留的推进对象并重新评审默认路径。
021 需验证停止绘制、先报错后排空、重复观察与长期无法排空。见[提交与退休](submission-retirement.md)。

## 分段验收

- 013–014 用公共头建立无窗口入口、选择设备并处理不可能满足的限制。检查失败后可重新发请求。
- 015–016 分别走默认和高级路径，读取启用限制、取得队列，移动设备后仍能定位同一队列。
  跨设备提交在具备可提交工作后复验。不能为测试强制暴露原生句柄或内部序号。
- 021–025 停止绘制继续推进，分别记录原生和浏览器的成功、失败和清理结果。
  M1 允许后端内部最小工作验证真实完成，公共绘制与计算留给 046–048。
