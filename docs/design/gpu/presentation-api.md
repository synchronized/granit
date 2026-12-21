<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Granit contributors -->

# M3 呈现公共 API

[设计索引](../README.md) · [窗口归属](../integration/window-platform.md) ·
[帧与呈现](frame-presentation.md) · [使用侧复审](../public-api.md#m3-使用侧复审)

**050–062 已接入。** 现在可以配置目标、取得图像、提交并呈现。
基础交换链和增强路径的验收分开记录，见[063 跨平台呈现与关闭](../../records/gpu-graph.md#063-跨平台呈现与关闭)。
现有离屏应用不提供窗口来源，不创建交换链，也不需要帧槽。

## 调用方先做什么

宿主已有两个窗口或 Canvas。希望共用一个 Device，单个目标最小化、过期或关闭时，
另一个目标仍可提交。先明确需要支持哪些窗口系统，再创建 Instance。给已存在的
离屏设备增加窗口时先查询能力，失败不销毁设备，也不自动重建设备。

### 060 可选 SDL3 适配

宿主链接 `granit::gpu` 和 `SDL3::SDL3`，包含 `<granit/integrations/sdl3/gpu_surface.h>`。
在主线程初始化视频后，调用 `granit::integration::sdl3::presentation_source()`，
把成功返回的种类放入 `instance_desc::presentation_sources`。每个窗口分别调用
`granit::integration::sdl3::create_surface(instance, window)`，直接取得
`caors::result<gpu::surface>`。创建失败不占用窗口，允许修正实例配置后重试。
成功后保持原生窗口及其属性有效到对应 Surface 排空，再由宿主销毁窗口。

适配头读取 Win32、Wayland 或 Emscripten 属性。X11 宿主用 Xlib-xcb 取得连接，
直接使用下表的 `surface_source::xcb`。未知驱动返回 `unsupported`。直接使用来源工厂无需 SDL3。

### 050–052 来源与选择

包含 [`<granit/gpu/surface_source.h>`](../../../include/granit/gpu/surface_source.h)，
它同时引入[设备入口](../../../include/granit/gpu/device.h)，不引入平台 SDK。
下例以 `namespace gpu = granit::gpu;` 为前提。平台句柄由宿主提供。
用 `source.kind()` 查询来源种类。原生指针以 `void*` 传入，宿主须保证类型和参数顺序正确。

| 平台 | 来源工厂 | 绑定与探测条件 |
|---|---|---|
| Windows | `surface_source::win32(module, window)` | 同进程的有效 HWND 和所属模块，宿主继续处理窗口消息 |
| Linux XCB | `surface_source::xcb(connection, id)` | 构建时可见 XCB 头，宿主保证连接和窗口编号有效 |
| Linux Wayland | `surface_source::wayland(display, window)` | 宿主保证连接和表面匹配并持续有效 |
| 浏览器 | `surface_source::canvas(selector)` | 选择已连接的 Canvas。探测会请求 WebGPU 上下文，已有不兼容上下文时失败 |

`create_surface` 建立实例内的逻辑身份。Vulkan 在选择和查询时临时创建原生表面，
检查同一图形与计算队列族对所有目标的支持、交换链扩展和颜色附件能力。
XCB、Wayland 入口仅先检查非空参数，实际平台兼容性在探测时判断。
`query_surface(ref)` 同步返回 Caors 结果。成功时保留 `surface_caps` 值，
再借用其 `formats()` 与 `modes()`。浏览器返回首选画布格式和 FIFO 抽象，
不开放原生模式切换。查询不会配置画布。

来源值借用到 `create_surface` 返回，选择器必须仍有效。成功后固定所选宿主对象，
不能在同名 Canvas 被替换时静默改绑。窗口、连接和 Canvas 由宿主持有直到该 Surface
排空。创建失败返回 Caors 错误，不能销毁窗口。宿主意外失去目标时立即调用 `notify_lost()`，
停止该目标的新工作，清理仍依赖的对象。不得解引用失效宿主对象。

`presentation_sources` 仅声明平台种类，允许后续增加同类窗口。空列表沿用离屏路径。
缺少所需种类时返回不支持，宿主可保留原实例并另建声明充分的实例。
`required_surfaces` 则指定选择时必须同时支持的具体目标，空列表不承诺呈现。
两个数组只借用到发起调用返回。异步请求保留验证依赖，目标关闭时未交付请求失败或取消。
已经交付的设备可继续使用。关闭用 `request_close()`，继续推进实例到 `close_status().drained()`。
跨实例引用本地拒绝。一个目标不支持时，宿主可缩小集合重新请求，不自动拆成多个设备。

```cpp
// 宿主保存 instance、两个 surface 和 opening，以下各步失败均转入下文的退出流程。
gpu::surface_kind kinds[]{gpu::surface_kind::canvas};
auto created = gpu::create_instance({.presentation_sources = kinds});
if (created.failed()) return report(created.error());
auto instance = std::move(created).value();
auto left = instance.create_surface(gpu::surface_source::canvas("#left"));
if (left.failed()) return drain_and_report(std::move(instance), left.error());
auto right = instance.create_surface(gpu::surface_source::canvas("#right"));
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

### 053 交换链配置

同一 Surface 只接纳一个活动交换链或创建请求。宿主在窗口线程查询并提交配置，
把请求保存到下一次事件。以下 `keep_request` 和 `report` 由宿主提供。

```cpp
auto caps = device.query_surface(window.ref());
if (caps.failed()) return report(caps.error());
auto choice = caps.value().recommend({width, height});
if (choice.failed()) return report(choice.error());
keep_request(device.request_swapchain(window.ref(), choice.value()));
```

`instance.poll()` 推进后调用请求的 `try_take()`。未完成继续保留，失败检查 Caors
错误，成功取走只移动的 `swapchain`。任一尺寸为零时为 `paused`，不创建原生交换链。
重配调用 `request_reconfigure(desc)`。非法枚举、关闭或重配中拒绝接纳。
接纳后状态为 `reconfiguring`，不再暴露旧配置。只有 `ready` 时 `configuration()`
返回实际像素尺寸、格式和模式。等待或暂停返回 `pending`，失败返回错误并允许修正后再请求。
关闭或析构移交清理，宿主继续推进直到 `close_status().drained()`。

`recommend` 取首个可用格式和 FIFO。重配时复核支持情况。Vulkan 按实际窗口尺寸或
允许范围配置。浏览器配置将写入 Canvas 像素宽高，要求原选择器仍指向同一 Canvas。
同一个 Canvas 只能绑定一次。宿主须保持窗口有效，并在原生创建期间继续处理消息。
颜色空间 `srgb_nonlinear` 与像素格式分开，不能据此推断附件进行了 sRGB 编码。
绘制管线的 `color` 要匹配实际配置。当前重配会释放旧配置再尝试创建，失败不回退。

### 054–057 图像取得与呈现

`swapchain::try_acquire()` 返回 `caors::result<acquired_image, acquire_error>`。
成功时从只移动的图像取得 `view()`，用同一台设备的录制器写入。
提交接纳后将 `observer->point()` 交给 `swapchain::present(image, point)`。
没有提交或决定不呈现时调用 `image.cancel()`。取消不撤回已接纳的提交。
用 `image.empty()` 检查资格是否已经结束。

首版每个目标同时保留一份资格。上一份录制或执行仍持有该视图时，下一次取得可返回
`not_ready`。当前图像仅用作一次清除开始的颜色通道，不允许直接采样、回读或加载旧内容。
提交接纳后立即停止新增录制。视图的有效期与原生命令保活分开，取消、关闭和重配立即撤销
公开身份。旧命令提交以 `expired_image` 拒绝并消费命令。跨目标、错误完成点的呈现
不消费仍有效的资格。取消后目标自动重配，期间继续推进实例。

取得和提交需要重新核对代次。旧命令不能跨代重用，已接纳的工作仍须完成清理。

### 共享队列暂忙

原生基础路径在重建或关闭一个窗口时，后端可[等待相关队列空闲](frame-presentation.md#vulkan)。
共用该队列的其他窗口和离屏工作可能暂缓，宿主继续按事件推进，无需通知进程退出。
以下仅适用于清理期间仍有效的其他目标，失效资格不能重试。

| 遇到等待的步骤 | 返回值 | 宿主希望保留这一帧时 |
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
由析构移交取消，下次事件从新图像开始，可能触发重建。保留工作时按上表重试。
Web 从取得到提交和结束资格须在同一次同步调用中完成，不能跨微任务或宿主事件。
浏览器自动合成，提交后取消不能保证浏览器不显示已提交内容。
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

## 058–059 帧上下文与租约

帧上下文可选。两个视图想共享帧容量时，在设备就绪后创建一次上下文，宿主保留到退出。
下例的 `keep_frames`、`report`、`skip_frame` 和 `record_views` 由应用提供。后者接管两个独立录制器，
在原生端可分别交给工作线程，结束录制后由宿主提交。

```cpp
auto created = device.create_frame_context({.slots = 2});
if (created.failed()) return report(created.error());
keep_frames(std::move(created).value());
```

每轮宿主事件先推进实例，再用保存的 `gpu::frame_context& frames` 开始一帧。

```cpp
auto started = frames.try_begin();
if (started.failed()) {
  if (started.error().issue == gpu::frame_issue::busy) return skip_frame();
  return report(started.error().reason);
}
auto frame = std::move(started).value();
auto left = frame.create_command_encoder();
if (left.failed()) return report(left.error());
auto right = frame.create_command_encoder();
if (right.failed()) return report(right.error());
frame.end();
record_views(std::move(left).value(), std::move(right).value());
```

- `slots` 必须非零。每次成功开始分配一个新的使用代次。槽满时返回 `busy` 和
  Caors `pending`，宿主下一轮再试。其他上下文和普通设备录制器仍可用。
- `end()` 和析构只停止新增录制。租约本身、已借出的录制器、未提交命令、等待重试的
  命令和所有相关执行都占用本代。归还后继续 `instance.poll()`，不要求继续绘制。
  呈现结果、提交观察者的存活和图像数量都不决定帧槽复用。
- `frame_context::request_close()` 拒绝新租约及新录制器，等待已借出的对象归还。
  已录制工作在设备开放时仍可提交。设备关闭会同时关闭上下文并停止提交。
  结束所有租约、归还未提交命令，推进到 `close_status().drained()`。
- 设备描述的 `submission_capacity` 单独限制队列在途提交，默认 32，范围 1–32。
  同一帧可以多次提交。队列暂满按[提交回执](resource-api.md#调用方如何决定重试)处理。
  首版只通过录制器借用帧级工作，临时缓冲区的公开借用签名留给内存服务设计。

## 对象与退出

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

### 验收要点

- 050–052 同一宿主分别传错平台种类、失效目标、跨实例引用及不兼容的第二目标。
  失败后仍能离屏工作，外部宿主保持所有权。
- 053–057 两个目标交叉传入图像与完成点，检查本地拒绝不消费合法资格。
  另测提交后重配、取消、部分目标失败、末次呈现后不再取得和直接退出。
- 058–059 延迟一个窗口的提交或保留未提交命令，其他窗口继续工作，旧槽不能提前复用。
- 060 为可选适配。061–063 检查 Web 纹理过期、重配、关闭中回调和原生双窗口独立排空。
  [后端退休规则](frame-presentation.md#vulkan)必须单独验证。两条原生路径复用相同的双窗口调用代码。
  延迟一个目标的清理，验证另一目标暂忙后恢复，无重复提交或呈现。
