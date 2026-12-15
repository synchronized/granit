<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Granit contributors -->

# 设备启动与退出的候选 API

[使用与验收](../public-api.md) · [GAF15–29](../architecture.md) · [宿主推进](../integration/window-platform.md)

以下为待评审的 C++ 调用草案。`gpu` 是 `granit::gpu` 的别名。`app`、`report`、
`start_work` 和宿主事件调度属于应用。示例尚未进入公共头。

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
    auto queue = device.default_queue();
    start_work(std::move(device), queue);
  }
};
```

拟让 `poll()` 返回 `std::optional<caors::result<T>>`。外层空仅表示等待，内层失败保存领域错误。
启动阶段可立即失败，统一由第一次轮询交付。即使立即成功也不返回半初始化 Device。
请求只移动，首次取得终态后停止轮询，重复提取应得到明确的已取走错误。请求必须拥有或复制
异步使用的输入。放弃请求撤销用户观察，后端保留迟到回调和已取得对象所需的清理责任。

### 结果类型和安装边界

`caors::result<T>` 只表示候选语义。[现有 Core](../caors-integration.md)私有链接
`caors::base`，[安装测试](../../../tests/packaging/gpu/CMakeLists.txt)限制传递依赖。
直接公开 Caors 类型能复用错误处理，但会改变公开头、包依赖和二进制边界。
另一种选择是保留 Granit 自有的操作结果，在内部转换 Caors 错误，代价是需要维护转换和测试。
建议先保持现有包边界，评审返回类型时比较两种消费代码。若调整边界须先确认，再验证
共享、静态和迁移安装消费者。不能要求应用自行添加私有包含路径。

## 高级路径 · 按能力选择

离屏计算工具要求设备至少能创建 `bytes_needed` 字节的缓冲区。宿主只发起一次选择请求，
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

三段分别位于不同宿主函数，`bytes_needed`、`report_and_close` 和 `start_compute` 由宿主提供。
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
关闭时执行一次 `closing = device.request_close()`，持有设备及必要宿主设施。
随后停止普通提交，在后续宿主事件调用以下逻辑。`handle_close_error` 负责保留尚未完成的
清理和宿主推进，`release_host` 只在确认排空后执行。

```cpp
auto drained = closing.poll();
if (!drained) return;
if (!drained->ok()) return handle_close_error(drained->error());
release_host();
```

轮询每次只做有限工作，等待时让出宿主线程。浏览器需返回事件循环，停止绘制后也要安排推进。
超时、设备丢失和取消观察均不证明资源已安全释放。关闭失败后的继续清理入口、请求放弃时的
最后推进者和线程约束须在 021 前明确，不能仅靠析构隐式等待。见[提交与退休](submission-retirement.md)。

## 分段验收

- 013–014 用公共头建立无窗口入口、选择设备并处理不可能满足的限制。检查失败后可重新发请求。
- 015–016 分别走默认和高级路径，读取启用限制、取得队列，移动设备后仍能定位同一队列。
  跨设备提交在具备可提交工作后复验。不能为测试强制暴露原生句柄或内部序号。
- 021–025 停止绘制继续推进，分别记录原生和浏览器的成功、失败和清理结果。
  M1 允许后端内部最小工作验证真实完成，公共绘制与计算留给 046–048。
