<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Granit contributors -->

# GPU 设备、提交与呈现

链接 `granit::gpu`，使用 [device.h](../../include/granit/gpu/device.h) 中的 `granit::gpu`。
由创建实例的宿主线程推进设备。首次运行见[设备教程](../tutorials/device.md)。

## 查询格式

单独包含 [format.h](../../include/granit/gpu/format.h) 即可在编译期查询格式，无需创建设备。
`vertex_format_size`、`index_format_size`、`texture_format_size` 分别返回单个属性、
索引和纹素的逻辑字节数。未知值、`texture_format::none` 和压缩格式的纹素大小返回零。
计算压缩数据长度应使用块布局，不能将零当作实际字节数。

用 `is_color_format` 和 `is_depth_format` 区分颜色与深度。颜色格式不一定能作为附件。`is_present_format` 只判断
是否允许请求该窗口格式，实际支持范围取决于表面能力。RGBA16F 可用于离屏颜色附件。

### 设备可用范围

在 `device_desc.required_limits` 中用 `max_buffer_size`、`max_texture_dimension_2d` 和
`max_texture_array_layers` 指定最低需求，单位依次为字节、单边纹素数和物理层数。
零沿用默认值。先用 `adapter.limits()` 筛选，创建后以 `device.limits()` 为准。
尺寸或层数不足时检查 `request_error.issue` 的 `texture_dimension_limit` 或
`texture_layer_limit` 及对应的 `required`、`available`。缓冲区绑定范围和对齐另查
`binding_limits()`，应用预算另查 `effective_budget()`。

在宿主线程调用 `device.query_format(format)`。成功后 `usage` 表示逐项可用的用途，
`filterable`、`comparison`、`blendable` 分别表示线性过滤、比较采样和附件混合。
用 `supports_samples(1)` 检查单采样附件。深度比较另查 `comparison`。
无效格式及 `none` 返回 `invalid_argument`。

创建前可用 `device.check_texture(desc)` 检查完整描述。零尺寸、无效 mip 范围和非法用途
返回 `invalid_argument`，超出上限或组合不支持返回 `unsupported`。预检不会预留资源，
仍须处理异步创建失败。两项查询在关闭期间返回 `cancelled`，设备丢失后保留故障。

## 压缩纹理与源布局

可选用 R8、RG8、RGBA8 sRGB、BC1/3/5/7、ASTC LDR 和 ETC2。
设备创建时启用可用的压缩族。已知但未启用的格式返回空能力。
压缩图只支持采样和复制。按 `query_format` 和 `check_texture` 的结果选择已有制品。
WebGPU 要求基础尺寸整块对齐。若预检返回 `unsupported`，可选另一份匹配的制品，
不能把同一串压缩字节改标成 RGBA8。重建设备后重新查询。

无需设备即可用 `describe_texture_format(format)` 取得块宽高、块字节数、
压缩和 sRGB 标记。普通格式为 1×1 块。上传时仍使用逻辑纹素坐标。
下例检查 BC7 的 6×6 子资源，最后一行不带尾部填充。

```cpp
gpu::texture_desc desc{12, 12, 1, 2, gpu::texture_format::bc7_rgba_unorm,
                       gpu::texture_usage::sampled | gpu::texture_usage::copy_dst};
gpu::texture_region region{1, 0, 0, 0, 6, 6};
gpu::data_layout source{8, 48};
auto layout = gpu::compute_texture_layout(desc, region, source);
if (!layout || bytes.size() < layout->required_bytes)
  return reject_input();
return batch.upload_texture(image.ref(), region, source, bytes);
```

这里 `row_bytes` 为 32，`rows` 为 2，`row_pitch` 为 48，
`required_bytes` 为 88。布局检查不查询设备，也不分配暂存空间。
直接调用 `upload_texture` 会执行相同检查，紧密数据可传 `{}`。
首次写入须完整覆盖该层该级，局部写起点按块对齐，末端可到逻辑边缘。
回读单层单级视图返回紧密块数据，尺寸保持为逻辑纹素。传输不做解码或颜色转换。

## 新纹理上传

使用 `<granit/gpu/texture_upload.h>` 创建带 `copy_dst` 用途的新颜色纹理。
每层每级提供一个完整区间，顺序不限。缺少、重复、越界或源行距不足时同步拒绝。
创建视图还需 `sampled` 或 `render_attachment` 用途。直接等待另包含
`<granit/integrations/caors/texture_async.h>`。以下片段在设备执行器的 Caors 任务内使用，
`pixels` 为 `caors::shared_byte_buffer`，`check` 失败时结束当前任务。

```cpp
gpu::texture_desc desc{4096, 4096, 1, 1, gpu::texture_format::rgba8_unorm_srgb,
                       gpu::texture_usage::copy_dst | gpu::texture_usage::sampled};
std::array levels{gpu::texture_upload_source{.bytes = pixels}};
auto request = gpu::texture_upload_request::begin(device, desc, levels);
check(request.ok());
auto image = co_await std::move(*request);
check(image.ok());
auto view = co_await device.request_texture_view(image->ref());
check(view.ok());
```

- `begin` 复制描述并共享不可变字节。多个条目可用不同的 `layout.offset` 共享同一分配。
  [查看器](../../examples/model_viewer/viewer.h)用 `begin_borrowed` 和
  `borrowed_texture_upload_source` 借用解码结果，避免再复制整条链。
  字节必须保持有效且不变，直到终态、同步取消返回或析构。向协程发出停止信号后，
  须等协程释放请求再释放源。
- 在同一设备线程串行操作。无调度器时调用 `request->try_take(device)`，
  空值表示待推进，传错设备不消费有效请求。两种方式都需要宿主推进实例。
  终态只可领取一次，默认等待全部上传完成。
  `try_take_queued(device)` 和 `caors_as_queued_task(owner, std::move(request))` 可提前交付
  `queued<texture>`。分批时先确认前序条带成功，末批接纳后即可取走资源并释放借用源。
  仅供同一默认队列后续提交使用，按[帧退休约定](standard.md#gpu-蒙皮)检查连续成功。
  幂等 `cancel()`、析构和移动覆盖
  都会放弃交付，已接纳工作继续安全退休。
- 请求按满宽块行分批，自动处理暂忙。一块行仍超预算则失败。分批降低暂存需求，
  源和完整目标仍须各自放得下。更新已有资源沿用 `upload_batch`。
  见[初始化和提交规则](../design/gpu/texture-upload.md)。

## 纹理采样

将原来的 `binding_kind::texture_2d` 改成 `binding_kind::texture`，重新编译调用方。
从反射创建布局时复制 `shader_binding::sampling`，材质资源声明也须与各槽一致。
默认值适用于普通二维颜色与普通采样器。

### 限制采样级别

`sampler_desc::min_lod` 和 `max_lod` 分别限制采样 LOD 的下界和上界，默认值为 0 和 32。
两者须为有限浮点数且满足 `0 <= min_lod <= max_lod`，可以相等。非法范围会在
`request_sampler` 的公共校验阶段失败。级别相对纹理视图，LOD 0 对应视图的 `base_mip`。
钳制范围不会改变视图覆盖的子资源，也不能替代流送时对已驻留级别的限制。

当缩小时只需要基础级，且要保留独立的放大与缩小过滤方式时，可采用以下设置。

```cpp
namespace gpu = granit::gpu;
auto request = device.request_sampler({
    .min_filter = gpu::filter_mode::linear,
    .mag_filter = gpu::filter_mode::nearest,
    .mip_filter = gpu::filter_mode::nearest,
    .min_lod = 0.0f,
    .max_lod = 0.25f,
});
```

最近级过滤会将 0 到 0.25 的 LOD 全部选到基础级，同时允许缩小采样使用正 LOD。
如需最近点缩小，只改 `min_filter`。上限为 0 时 Vulkan 会一直选择放大过滤器，
详见 [Vulkan 采样器映射](https://docs.vulkan.org/refpages/latest/refpages/source/VkSamplerCreateInfo.html)。
WebGPU 对应 [lodMinClamp 与 lodMaxClamp](https://www.w3.org/TR/webgpu/#dictdef-gpusamplerdescriptor)。

### 视图与比较采样

- 创建 Cube 时先设置 `texture_desc::cube_compatible`，再显式选取六个连续层和
  `view_dimension::cube`。单层数组也要显式指定 `d2_array`。
- 深度图声明 `depth32_float` 和 `render_attachment | sampled`，先写入再在后续通道
  通过二维深度槽与启用 `compare` 的采样器读取。不能同时读写相交的层与 mip。
- 提交前须初始化视图覆盖的每一层和每一级。详见[视图创建示例](../design/gpu/texture-sampling.md)。

## 三角形剔除与深度偏移

`graphics_pipeline_desc::raster` 默认双面，逆时针为正面。绕序从画面正面观察，
镜像变换需要调用方切换。以下片段假定布局和入口已填写，绘制时绑定深度附件。

```cpp
pipeline.raster.cull = gpu::cull_mode::back;
pipeline.raster.front = gpu::front_face::counter_clockwise;
pipeline.depth = {gpu::compare_mode::less, true};
pipeline.raster.bias = {1, 1.5f, 0.0f};
```

偏移依次为常量、斜率系数和钳制值。零表示不钳制，非零要求
`device.pipeline_limits().depth_bias_clamp` 为真，否则管线请求返回 `unsupported`。
未启用深度比较时设置非零偏移、非法绕序或剔除枚举、非有限偏移均返回
`invalid_argument`。光栅状态参与管线缓存身份。公共描述结构尺寸已改变，
宿主和插件应一起重新编译。

## 选择着色器

完整程序库用 `shader_library::load_archive` 或 `load_parts` 加载。`has_programs()` 表示
库含程序目录。用 `find_program("standard", "mesh_unlit")` 查询当前构建目标的程序。
第三个参数是可选的选择字节，省略时只匹配空选择。需要显式指定格式时使用
`find_program(key)`，完整键省略格式时为 `shader_format::invalid`，查询未命中。
两种查询都返回可复制的 `shader_program`。先检查 `if (program)`，
再访问 `program->vertex`、`program->fragment` 或 `program->compute`，未参与的阶段为空。
程序保留原库的不可变快照，可跨换库操作保存。长期持有单个程序也会保留整库的 CPU 数据。
阶段指针和代码视图仅在对应快照存活时有效。见[程序库交付](shader-tools.md#程序库交付)。

[制品库](../../include/granit/gpu/shader_library.h) 的 `find(name)` 只查询当前构建目标，
所有加载入口均检查整批输入，缺少当前目标或任一目标损坏时加载失败。
双目标归档只保留当前目标的代码和反射，目录字节仍随快照保留。
`find(name, format)` 与 `find_program(key)` 指定其他目标时均未命中。
原来依赖跨目标查询的诊断工具请迁移到[离线读取阶段](shader-tools.md#离线读取阶段)。
命中结果借用至最后一份库快照释放。使用设备接口时显式包含 `<granit/gpu/device.h>`。

常规路径从 Slang 编译结果或可信的离线制品取得代码。
同进程编译时，使用 `device.request_shader_module(entry.code_view())`。
独立阶段用 `shader_library::load_encoded` 加载，检查 `library.find(name)` 命中后，
调用 `device.request_shader_module(shader->code)`。两条路径都只借用输入到请求返回。
运行库无需链接编译器。详见[制品交接](shader-tools.md#缓存与运行库交接)。

### 接入原生目标代码

外部工具已有目标代码时，用 [shader_code::from_native](../../include/granit/gpu/shader/artifact.h)
构造只读视图。格式是显式模板实参。SPIR-V 使用 `std::span<const std::uint32_t>`，
`count()` 返回字数。WGSL 使用 `std::string_view`，`count()` 返回 UTF-8 字节数，无需终止符。

```cpp
#include <granit/gpu/device.h>
#include <granit/gpu/shader_library.h>

using namespace granit::gpu;
shader_module_request submit(device& gpu, std::span<const std::uint32_t> words,
                             std::string_view text) {
  auto code = target_shader_format() == shader_format::spirv
      ? shader_code::from_native<shader_format::spirv>(words)
      : shader_code::from_native<shader_format::wgsl>(text);
  return gpu.request_shader_module(code);
}
```

工厂只借用输入，不复制、编译或验证代码，也不生成反射。调用方应先验证目标代码及设备兼容性。
保持输入有效且不变，直到最后一次使用视图。直接请求模块时，请求返回后即可释放输入。
格式不匹配在请求阶段返回 `wrong_shader_target`。空载荷和检测到的无效代码返回 `invalid_shader`。
需要按名称查询程序、变体和反射时使用程序库。

## 请求与借用

- `create_instance()` 建立本地入口。默认用 `instance.request_device()`，需要先选择时用
  `instance.request_adapter()` 再调用 `adapter.request_device()`。收到 `adapter_consumed`
  后从实例重新选择。窗口的来源在实例创建时声明，必需目标通过 `required_surfaces` 传入。
- `request<T>` 只能移动。宿主串行调用 `try_take()`，外层空时保存请求并返回事件循环。
  有结果后区分成功值和 `request_error`。重复取值返回 `already_taken`。
  `request_error::format_fault(buffer)` 输出阶段、问题、错误码、所需量、可用量及着色器行列。
  返回的视图借用调用方字符缓冲，不追加终止符。空间不足时返回空视图，缓冲内容不变。
  `cancel()` 或销毁放弃未交付结果。取值和取消都不能代替 `instance.poll()`。
- `device.request_buffer(desc)` 成功后取得 `buffer`。`ref()` 借出身份，移动所有者不改变身份。
  `reset()` 后旧引用不能建立新依赖。`device.contains(ref)` 只检查此刻，不能延长寿命。
  已录制命令保活使用的资源，仍须确保内容更新顺序正确。
- 原生端可把不同录制器独占交给工作线程。同一录制器串行访问，结束录制后由宿主提交。
  `mapping_lease` 在宿主线程独占缓冲，移动、提交或析构租约后不得继续使用原映射视图。

## 协程等待

[Caors 适配](../../include/granit/integrations/caors/gpu_async.h)支持直接等待独占请求、
提交观察者、队列完成点和回读。具名独占请求需移动交出。`await_result` 的错误区分 GPU 领域错误、
`caors::submit_error` 和 `caors::operation_failure`。等待被取消不能证明 GPU 已停止。
宿主仍需[推进实例和执行器](../guides/async.md#在-caors-协程中等待-gpu)。

设备执行器上的帧退休协程可以直接等待后续绘制的完成点。以下假定 `draw` 是已接纳的
绘制提交观察者，`queue` 为同一队列。

```cpp
auto retired = co_await queue.wait_until(draw.point());
if (!retired) {
  // 区分 GPU 错误、等待登记失败和取消，不能把本帧当作成功。
}
```

同步宿主可用 `queue.wait_for(point, budget)`。零预算只查连续前缀，负预算返回参数错误。
Vulkan 对目标或尚未完成的前序提交最多等待一次，然后结算队列证据。
结果为 `wait_status::completed`、`timeout` 或 `device_lost`，前序失败返回错误。
预算不包含调度、读回或资源退休。WebGPU 对未完成点的正预算返回 `unsupported`。
超时不撤销提交。宿主仍须调用 `instance.poll()` 推进其他请求和排空。
例如宿主每次处理完事件后可调用 `queue.wait_for(point, std::chrono::milliseconds{2})`。
只有成功返回 `wait_status::completed` 才能按完成点退休。超时后把控制权交还事件循环，
设备丢失或提交失败时转入关闭流程。不要在同一轮事件处理中反复重置预算。

协程返回 `await_result<void>`。成功条件与 `queue.reached(point)` 返回真相同，包含目标点及
此前所有提交。单项乱序完成不会提前恢复。失效或跨队列的点、前序失败都沿用
`reached` 的错误。已登记的等待者在通知时保留结果，即使随后队列排空也能取得原始错误。
可同时等待同一点，取消仅解除本次等待。等待请求按值保存队列和点，
无须保留原观察者。完成点只证明连续成功，资源的安全回收仍由设备推进。

## 提交回执

`queue.submit(commands)` 接收可变的命令对象。`receipt.accepted()` 只表示队列已接纳，
此时可使用完成观察者。`receipt.retry_after_poll()` 仅在命令可复用且容量不足时为真。
其他情况按 `status`、`issue` 和 `reason` 处理。`receipt.format_fault(buffer)` 输出状态、
问题和错误码，缓冲约定与请求相同。已接纳时返回空视图。

| `submit_status` | 下一步 |
|---|---|
| `accepted` | 保留 `observer`，有回读时同时保留 `download`。禁止重复提交 |
| `rejected_reusable` | 确认命令仍有效。容量不足时推进实例，缺少初始化时先补写，再重试 |
| `rejected_consumed` | 原命令已消耗。处理失败原因，仍需执行时重新录制 |
| `indeterminate` | 无法证明未执行，禁止重放。停止新工作并推进关闭 |

`submission` 和 `readback` 可复制。各自的 `status()` 返回空表示仍在等待。
提交成功后回读仍可能失败。成功取得的 `readback_data` 独立于设备和观察者。
丢弃观察者不会撤回工作。见[上传示例](../../examples/headless/gpu_minimal.cpp)、
[拒绝测试](../../tests/unit/gpu/mock/commands.inc)和[回读测试](../../tests/unit/gpu/mock/readback.inc)。

## 呈现与关闭

`swapchain.try_acquire()` 暂无图像时返回 `not_ready`。成功后保留取得的图像，
用写入该图像的提交点调用 `present(image, observer->point())`。呈现处置为 `retained`
且原因是 `pending` 时，保留原图像和完成点，只重试呈现。已入队、已消耗或接纳不明时
不得重放。`request_reconfigure(desc)` 成功表示接纳，旧配置立即失效，新配置须等待推进。
见[双窗口调用](../../tests/backends/common/windows.inc)。

`request_close()` 发出关闭请求。归还映射、帧租约和录制工作，保留实例与事件源，
继续推进直到相应范围的 `close_status().drained()` 为真。`blocked_on()` 提示阻塞原因。
即使已出现故障也要排空，结束后单独检查 `error()`。`format_fault(storage)` 返回的文本
借用调用方缓冲区，无首错或空间不足时返回空视图。见[关闭测试](../../tests/unit/gpu/mock/completion.inc)。

## 后端诊断日志

宿主可通过 `<caors/diagnostics/log_route.h>` 的 `caors::set_default_log_route` 设置默认路由，
自行持有路由及管理关闭。Granit 使用 `granit.gpu` 频道和同名类别，按 error 级别同步投递。
未安装路由时无需额外配置。以请求、提交结果和 `close_status()` 判断业务状态。

- `source` 标识原因。`device_lost` 表示设备首次报告丢失，`submission_lost` 表示受影响的提交。
  `submission_rejected` 和 `admission_unknown` 分别表示后端明确拒绝和无法确认接纳。
  本地参数检查、容量不足、取消等结果不保证产生记录。
- `context.trace` 标识本次设备或适配器请求所属的诊断域，`context.span` 是域内操作号。
  重试使用新号。两者仅供当前运行库内关联，不作为持久 ID、完成点或提交序号。
- 接收端在发起请求、提交或推进的宿主线程上同步执行。回调应快速返回，禁止重入设备操作
  或等待当前推进完成。需异步消费时可使用 `caors::log_buffer` 并由宿主排空。
  路由关闭、到期或缓冲已满时允许丢日志。宿主卸载接收端代码前须确认路由关闭且回调已结束。

## 阶段特化

假设库中逻辑名和片元入口都叫 `fs`，且管线描述已绑定对应模块及布局。
下面的辅助函数只设置着色器的 `i32` 特化常量 `sample_count`，不会改变附件采样数。
未找到目标、入口或常量时返回空，未发起请求。否则调用方保存请求并检查 `try_take()`。

```cpp
#include <granit/gpu/device.h>
#include <granit/gpu/shader_library.h>
#include <optional>
#include <span>

namespace gpu = granit::gpu;

std::optional<gpu::graphics_pipeline_request>
request_specialized(const gpu::device& device, const gpu::shader_library& library,
                    gpu::graphics_pipeline_desc desc) {
  auto* shader = library.find("fs");
  if (!shader) return std::nullopt;
  auto* entry = shader->reflection.find("fs", gpu::shader_stage::fragment);
  if (!entry) return std::nullopt;
  auto samples = entry->specialize("sample_count", 8);
  if (!samples) return std::nullopt;
  desc.specialization.fragment = std::span(&*samples, 1);
  return device.request_graphics_pipeline(desc);
}
```

编号来自目标阶段的实际声明。调用方负责校验业务取值范围，省略时使用着色器默认值。
特化数组只需保留至请求函数返回。走材质路径时可将 `desc.specialization` 传给
[draw_pipeline_request::begin](../../include/granit/rendering/material.h) 的末参数。
