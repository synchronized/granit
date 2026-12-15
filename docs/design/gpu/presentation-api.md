<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Granit contributors -->

# M3 呈现公共 API 草案

[设计索引](../README.md) · [窗口归属](../integration/window-platform.md) ·
[帧与呈现](frame-presentation.md) · [使用侧复审](../public-api.md#m2-使用侧复审)

**050–063 候选，尚不可链接。** 本页设计 C++ 调用方式。GWP、GFP 约定的窗口归属、
取得资格、提交与呈现边界继续有效。以下签名和首批来源是评审建议。
现有离屏应用不提供窗口来源，不创建交换链，也不需要帧槽。

## 调用方先做什么

宿主已有两个窗口或 Canvas。希望共用一个 Device，单个目标最小化、过期或关闭时，
另一个目标仍可提交。先明确需要支持哪些窗口系统，再创建 Instance。给已存在的
离屏设备增加窗口时先查询能力，失败不销毁设备，也不自动重建设备。

### 050–052 来源与选择

以下声明位于 `granit::gpu`。平台适配头分别声明来源工厂，公共设备头不包含平台 SDK。
建议 Win32 使用宿主模块和窗口的强类型句柄，XCB 使用连接与窗口编号，Wayland 使用显示与
Surface 指针，Web 使用宿主指定的 Canvas 选择器。具体平台组合须由 050、061、062 验证。
可选 060 适配仅把 SDL 窗口转换为相应来源，默认配置不链接 SDL。

```cpp
enum class surface_kind { win32, xcb, wayland, canvas };
// 各平台头内的候选工厂，平台类型来自对应宿主。
surface_source from_win32(HINSTANCE module, HWND window);
surface_source from_xcb(xcb_connection_t* connection, std::uint32_t window);
surface_source from_wayland(wl_display* display, wl_surface* window);
surface_source from_canvas(std::string_view selector);

// 现有描述与类的新增成员
// instance_desc
std::span<const surface_kind> presentation_sources{};
// instance
caors::result<surface> create_surface(surface_source source) const;
// device_desc，供两条设备请求路径共用
std::span<const surface_ref> required_surfaces{};
// adapter 和 device
caors::result<surface_caps> query_surface(surface_ref target) const;
// surface
surface_ref ref() const noexcept;
void notify_lost() noexcept;
void request_close() noexcept;
close_progress close_status() const noexcept;
```

来源值借用到 `create_surface` 返回，选择器必须仍有效。成功后固定所选宿主对象，
不能在同名 Canvas 被替换时静默改绑。窗口、连接和 Canvas 由宿主持有直到该 Surface
排空。创建失败返回 Caors 错误，不能销毁窗口。宿主意外失去目标时立即通知，
停止该目标的新工作，清理仍依赖的对象。不得解引用失效宿主对象。

`presentation_sources` 仅声明平台种类，允许后续增加同类窗口。空列表沿用离屏路径。
缺少所需种类时返回不支持，宿主可保留原实例并另建声明充分的实例。
`required_surfaces` 则指定选择时必须同时支持的具体目标，空列表不承诺呈现。
两个数组只借用到发起调用返回。异步请求保留验证依赖，目标关闭时请求必须失败或取消。
跨实例引用本地拒绝。一个目标不支持时，宿主可缩小集合重新请求，不自动拆成多个设备。

```cpp
// 宿主保存 instance、两个 surface 和 opening，以下各步失败均转入下文的退出流程。
gpu::surface_kind kinds[]{gpu::surface_kind::canvas};
auto created = gpu::create_instance({.presentation_sources = kinds});
if (created.failed()) return report(created.error());
auto instance = std::move(created).value();
auto left = instance.create_surface(gpu::from_canvas("#left"));
if (left.failed()) return drain_and_report(std::move(instance), left.error());
auto right = instance.create_surface(gpu::from_canvas("#right"));
if (right.failed())
  return drain_and_report(std::move(instance), std::move(left).value(), right.error());
gpu::surface_ref targets[]{left.value().ref(), right.value().ref()};
auto opening = instance.request_device({.required_surfaces = targets});
keep_starting(std::move(instance), std::move(left).value(), std::move(right).value(),
              std::move(opening));
```

`report`、`drain_and_report` 与 `keep_starting` 由宿主提供。后两者接管所有传入对象，
其中 `drain_and_report`请求关闭并保留推进责任，成功路径保留请求直至取值或取消。
普通路径继续在后续事件中 `instance.poll()`、`opening.try_take()`。高级路径使用
`instance.request_adapter(desc)`，逐个 `query_surface` 后请求设备，复核设备端实际能力。
浏览器不要求宿主提供原生扩展名。初始化期间退出沿用[设备退出契约](device-api.md)。

#### Vulkan 窗口呈现能力查询

按 [ADR-009](../../decisions/ADR-009-vulkan-presentation-compatibility.md)，
基础路径和增强路径共用下列行为。应用只查询具体目标的支持情况。
缺少可选扩展时继续检查基础路径。只有两条路径都无法满足契约时才因退休能力拒绝目标。

| 调用 | 缺少可用清理路径时的结果 |
|---|---|
| 创建来源和 Surface | 仅验证平台和宿主条件，成功不代表设备能呈现 |
| Adapter 查询 | 对该目标返回 `caors::errc::unsupported`，允许继续选择其他适配器 |
| 带必需目标请求设备 | 排除不支持全部目标的候选，无匹配时返回不支持 |
| 已建 Device 查询 | 按实际启用的能力判断，不支持时保留离屏设备和已有工作 |

### 053–057 目标与取得资格

```cpp
struct pixel_extent { std::uint32_t width, height; };
enum class present_mode { fifo, mailbox, immediate };
enum class color_space { srgb_nonlinear };
struct surface_format { texture_format format; color_space space; };
struct swapchain_desc { surface_format color; pixel_extent pixels; present_mode mode; };
enum class target_state { ready, paused, reconfiguring, outdated, lost, closing, failed };
enum class acquire_issue { not_ready, paused, outdated, surface_lost, device_lost, closed, failed };
struct acquire_error { acquire_issue issue; caors::error reason; };
enum class present_disposition { retained, queued, consumed, indeterminate };
struct present_receipt {
  present_disposition disposition;
  target_state state;
  caors::error error;
};
// surface_caps 持有查询结果，以下视图借用至该快照移动或销毁
std::span<const surface_format> formats() const noexcept;
std::span<const present_mode> modes() const noexcept;
caors::result<swapchain_desc> recommend(pixel_extent pixels) const;
// device
request<swapchain> request_swapchain(surface_ref target, swapchain_desc desc) const;
// swapchain
target_state state() const noexcept;
caors::result<swapchain_desc> configuration() const;
caors::result<acquired_image, acquire_error> try_acquire();
caors::result<void> request_reconfigure(swapchain_desc desc);
present_receipt present(acquired_image& image, completion_point rendered);
void request_close() noexcept;
close_progress close_status() const noexcept;
// acquired_image
texture_view_ref view() const noexcept;
bool empty() const noexcept;
void cancel() noexcept;
```

`recommend` 使用像素尺寸，优先可用的常规颜色格式和 FIFO。明确请求的组合不支持时
返回错误。零尺寸暂停，恢复时重新查询。能力快照不保证后续仍可用。
M2 只有 `rgba8_unorm`，不能把其他格式伪装成它。实现前验证目标所需 BGRA 和 sRGB
组合，保证描述、管线与实际附件一致。重配接纳后不再取得旧代图像，已有未提交命令
不能跨代重用。用 `state()` 看进度，`configuration()` 只在就绪时返回实际配置。
失败通过该结果获取原因。关闭和再次重配须能处理没有可用旧代的情况。

### 共享队列暂忙

原生基础路径在重建或关闭一个窗口时，后端可[等待相关队列空闲](frame-presentation.md#vulkan)。
共用该队列的其他窗口和离屏工作可能暂缓，宿主继续按事件推进，无需通知进程退出。
以下仅适用于清理期间仍有效的其他目标，失效资格不能重试。

| 遇到等待的步骤 | 候选返回值 | 宿主希望保留这一帧时 |
|---|---|---|
| 尚未取得图像 | `not_ready` | 稍后重新取得 |
| 提交前被本地拒绝 | `rejected_reusable`、`capacity` 和 Caors `pending` | 保留命令与取得资格，推进后重试提交 |
| 已接纳提交，呈现尚未入队 | `retained` 和 Caors `pending` | 保留图像和原完成点，仅重试呈现 |

## 一次宿主事件中的绘制

下例使用现有录制器和队列。调用前已准备好与目标匹配的空布局图形管线。
先准备录制器，再取得图像。调用后宿主根据返回值决定下一步。一次事件分别调用两个目标，
不在此函数内轮询。返回前未完成呈现的资格由析构移交清理，宿主仍推进实例。

```cpp
enum class next_step { done, later, configure, replace_surface, stop_target, stop_device };
next_step draw_target(gpu::device& device, gpu::swapchain& target,
                      gpu::graphics_pipeline_ref pipeline) {
  auto opened = device.create_command_encoder();
  if (opened.failed()) return next_step::stop_device;
  auto encoder = std::move(opened).value();
  auto acquired = target.try_acquire();
  if (acquired.failed()) {
    using enum gpu::acquire_issue;
    switch (acquired.error().issue) {
    case not_ready: case paused: return next_step::later;
    case outdated: return next_step::configure;
    case surface_lost: return next_step::replace_surface;
    case device_lost: return next_step::stop_device;
    default: return next_step::stop_target;
    }
  }
  auto image = std::move(acquired).value();
  if (encoder.begin_render_pass(image.view()).failed() ||
      encoder.draw(pipeline, 3).failed() || encoder.end_pass().failed())
    return next_step::stop_target;
  auto finished = std::move(encoder).finish();
  if (finished.failed()) return next_step::stop_target;
  auto commands = std::move(finished).value();
  auto submitted = device.default_queue().submit(commands);
  if (submitted.status == gpu::submit_status::indeterminate) return next_step::stop_device;
  if (submitted.status == gpu::submit_status::rejected_reusable &&
      submitted.issue == gpu::submit_issue::capacity) return next_step::later;
  if (submitted.status != gpu::submit_status::accepted) return next_step::stop_target;
  auto outcome = target.present(image, submitted.observer->point());
  if (outcome.disposition == gpu::present_disposition::indeterminate)
    return next_step::stop_target;
  if (outcome.state == gpu::target_state::lost) return next_step::replace_surface;
  if (outcome.state == gpu::target_state::outdated) return next_step::configure;
  if (outcome.disposition == gpu::present_disposition::retained &&
      outcome.error.code() == caors::make_error_code(caors::errc::pending))
    return next_step::later;
  if (outcome.error.failed()) return next_step::stop_target;
  return next_step::done;
}
```

`done` 只说明本轮已交给呈现路径。宿主继续观察设备故障。上例在队列暂忙时放弃本帧，
由析构移交取消，下次事件从新图像开始，可能触发重建。055 还要验证保留原工作重试。Web 不能把当前图像留到下一次宿主事件再提交。
早退时录制器若仍打开，资格移交清理必须等待该录制器解除借用。

| 呈现处置 | 调用方还持有图像吗 | 可做的下一步 |
|---|---|---|
| retained | 是 | 仅在资格仍有效时重试同一次呈现，或取消。关联点错误可换成正确点 |
| queued | 否 | 按目标状态推进或重配，呈现入队后也可能报错 |
| consumed | 否 | 结束使用，后端负责清理。浏览器不据此证明已上屏 |
| indeterminate | 否 | 隔离受影响代，禁止重放或再次归还 |

所有分支都禁止重提已接纳命令。首版一个取得资格只对应一次最终提交，
一条最终命令仅涉及一个取得资格。提交点必须属于该设备、队列、代和此次取得，
不能用同队列其他提交的完成点替代。宿主无需同步等 GPU 完成。
仅交付一个布尔值会丢失错误时的归还责任。组合提交与呈现可后续提供，仍须保留两份结果。

## 058–063 帧资源与退出

```cpp
struct frame_context_desc { std::uint32_t slots; };
// device
caors::result<frame_context> create_frame_context(frame_context_desc desc) const;
// frame_context
enum class frame_issue { busy, closed, device_lost, failed };
struct frame_error { frame_issue issue; caors::error reason; };
caors::result<frame_lease, frame_error> try_begin();
void request_close() noexcept;
close_progress close_status() const noexcept;
// frame_lease
caors::result<command_encoder> create_command_encoder() const;
void end() noexcept;
```

帧上下文可选。无可用槽时 `try_begin` 返回 `busy`，关闭后返回 `closed`，调用方可以跳过本轮。
多个视图可从同一租约取得独立录制器。结束租约只停止新增工作，未提交命令、CPU 借用及
所有相关执行仍阻止旧槽复用。槽数、图像数和提交容量独立。首批仅暴露录制器借用，
临时缓冲区的公开借用签名须结合内存服务复审。

| 对象 | 操作线程与有效期 | 关闭责任 |
|---|---|---|
| Surface、Swapchain、Frame Context | 只移动，宿主串行使用。引用不延长窗口寿命 | 析构请求局部关闭，Instance 继续推进 |
| Acquired Image、Frame Lease | 只移动，宿主使用。Web 当前图像不能跨事件保存 | 取消、结束或析构只移交清理，不隐式呈现或阻塞 |
| Encoder、命令 | 原生允许独占移交，提交回宿主。Web 单线程 | 放弃未提交工作，保留必要的归还路径 |
| 配置请求 | 同设备请求一样仅取值一次，取消后仍推进 | 迟到成功不得恢复已关闭目标 |

关闭某一窗口先停止新取得，归还未提交工作和图像，撤销未交付请求，关闭交换链与
Surface。每次事件继续 `instance.poll()` 并推进其他窗口。即使交换链对象尚未交付，
也要等该 Surface 的 `close_status().drained()` 才销毁窗口或解除 Canvas 依赖。
全局退出再归还共享帧租约、关闭设备和实例，直至整体排空。故障与超时不能代替排空。

### 验收前必须证明

- 050–052 同一宿主分别传错平台种类、失效目标、跨实例引用及不兼容的第二目标。
  失败后仍能离屏工作，外部宿主保持所有权。
- 053–057 两个目标交叉传入图像与完成点，检查本地拒绝不消费合法资格。
  另测提交后重配、取消、部分目标失败、末次呈现后不再取得和直接退出。
- 058–059 延迟一个窗口的提交或保留未提交命令，其他窗口继续工作，旧槽不能提前复用。
- 060 为可选适配。061–063 检查 Web 纹理过期、重配、关闭中回调和原生双窗口独立排空。
  [后端退休规则](frame-presentation.md#vulkan)必须单独验证。两条原生路径复用相同的双窗口调用代码。
  延迟一个目标的清理，验证另一目标暂忙后恢复，无重复提交或呈现。
