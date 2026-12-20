<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Granit contributors -->

# 资源创建、借用与提交的 API

[使用与验收](../public-api.md) · [设备入口](device-api.md) · [资源契约](resource-ownership.md)

Buffer、Texture 与 Texture View 创建和借用已实现，录制与提交见[命令录制](command-recording.md)。`gpu` 代表 `granit::gpu`。宿主持有可用的 `device` 和
借用的 `queue`，提供 `report`、`verify` 和完成结果处理函数。

设备线程通过 `device::describe(buffer_ref)` 或 `device::describe(texture_ref)`
取得描述副本。跨设备、失效引用和关闭后的查询失败。副本不会延长资源寿命，
内存意图仍表示创建请求。实际映射能力由 `query_access` 查询。

`buffer_usage::vertex` 和 `buffer_usage::index` 可组合使用，上传时另外指定
`copy_dst`。缓冲区移交与多范围共享见[几何与网格](../rendering/render-scene.md#120122-几何与网格)。

## Buffer 请求与交付

030 的[内部校验](../../../src/gpu/memory/buffer_validation.h)先覆盖复制源和目标。用设备启用上限
检查非零容量，复制时另查用途、非空区间和四字节对齐。先比较偏移再做减法。
[资源测试](../../../tests/unit/gpu/core/resource_test.cpp)覆盖溢出、跨设备、移动和重置。
[独立消费者](../../../tests/backends/common/lifecycle.cpp)只通过公共头验证请求与借用。

Chrome 158.0.8127.108、Emscripten 5.0.6 和 emdawnwebgpu v20251002.162335 下，
对两个 256 字节描述分别包围独立的 validation 错误作用域，分别传入零用途和 CopyDst。
直接调用 WebGPU 和经 C++ 桥接都立即拿到两个非空对象。桥接实验在第 19 轮发起创建并
注册 AllowProcessEvents 回调，第 20 轮才分别读到 Validation 和 NoError。轮次仅为单次观测。
零用途可在本地拒绝，此对照只说明非空对象不能证明创建成功。
参见 [WebGPU Buffer 创建](https://www.w3.org/TR/webgpu/#buffer-creation)
和[错误作用域](https://www.w3.org/TR/webgpu/#error-scopes)。

调用方保留 `device.request_buffer(desc)` 返回的 `buffer_request`，通过所属实例推进。
`try_take()` 返回 `std::optional<caors::result<buffer, request_error>>`。空表示继续等待，
本地拒绝可立即取值。Vulkan 创建并绑定内存，WebGPU 等待校验、内存和内部错误作用域
全部返回，成功后才发布资源。取消或关闭会阻止未交付结果，宿主仍须推进至排空。
同一宿主线程使用。设备关闭后 `contains` 返回假，残留 Owner 可以安全重置。

## 普通路径先看一次借用

无成功载荷的同步录制操作用 `caors::result<void>`。不额外提供一套输出参数形式。
以下函数只录制复制，调用方已准备好同设备、用途相符且大小足够的资源。

```cpp
caors::result<void> record_copy(gpu::command_encoder& encoder,
                                gpu::buffer_ref src, gpu::buffer_ref dst) {
  return encoder.copy_buffer(src, 0, dst, 0, 256);
}
```

一般调用传入 `source.ref()` 和 `destination.ref()` 即可。不要求预查 `contains`、
移动 Owner 或手动 `reset`。下面特意提前释放，用于评审生命周期边界。

## 把临时缓冲区交给录制函数

离屏工具准备一段已初始化的数据，录制一次复制，随后立即释放源 Owner。
`destination` 是同设备、至少 256 字节且允许复制写入的 `buffer_ref`，由调用者保留目标 Owner
供后续回读。`encoder` 已由设备创建。宿主的 `upload_known_bytes` 负责检查上传接纳结果，
按[上传契约](memory-transfer.md)保留输入并保证复制能看到已上传的 256 字节。

```cpp
gpu::buffer_desc desc{};
desc.size = 256;
desc.usage = gpu::buffer_usage::copy_src | gpu::buffer_usage::copy_dst;
auto pending = device.request_buffer(desc); // 只发起一次，跨宿主事件保存
```

```cpp
// 宿主事件中
instance.poll();
auto created = pending.try_take();
if (!created) return;
if (created->failed()) return report(created->error().reason);
gpu::buffer source = std::move(*created).value();
gpu::buffer_ref borrowed = source.ref();
gpu::buffer owned = std::move(source);
verify(source.empty());

auto uploaded = upload_known_bytes(queue, borrowed);
if (!uploaded.ok()) return report(uploaded.error());
auto copied = record_copy(encoder, borrowed, destination);
if (!copied.ok()) return report(copied.error());
owned.reset();
verify(!device.contains(borrowed));
```

移动 Owner 不改变借用指向的资源。录制函数只需要 `buffer_ref`，无需接管 Owner。
`contains` 仅用于示例断言。普通调用直接检查 `copy_buffer` 的结果，查询无法保证后续使用时仍然有效。
录制成功保留必要依赖。重置 Owner 后，即使新建同尺寸缓冲区，旧引用也不能再录制。
已建立的依赖不冻结内容，上传顺序和访问冲突另按[命令状态](command-recording.md)验证。

## 调用方如何决定重试

继续使用上面的 `encoder`。结束操作消耗录制器，提交操作接收可变命令对象。
`submit_receipt` 将命令处置、完成观察和可选的回读分开。
本地拒绝后仍需检查重试条件。例如 `uninitialized_read` 表示应先补齐写入。

```cpp
auto finished = std::move(encoder).finish();
if (!finished.ok()) return report(finished.error());
auto commands = std::move(finished).value();
auto receipt = queue.submit(commands);
switch (receipt.status) {
case gpu::submit_status::accepted:
  return keep_observing(*receipt.observer, receipt.download);
case gpu::submit_status::rejected_reusable:
  return reconsider(receipt.issue, receipt.reason, std::move(commands));
case gpu::submit_status::rejected_consumed:
  return prepare_again();
case gpu::submit_status::indeterminate:
  return stop_and_drain();
}
```

- `keep_observing` 接管提交并[观察终态](submission-retirement.md#017020-从调用方观察一次提交)。接纳后原命令为空。迟到错误通过提交或设备报告，
  不能恢复命令。回读交付后按字节比较，不能只检查提交返回值。
- `reconsider` 仅在明确未入队且命令仍有效时取得原命令。修正原因、核对依赖后才能重试。
- `prepare_again` 处理明确未入队但命令已消费的情况。上例源 Owner 已释放，
  要重建源数据并重新录制，不能使用旧借用。
- `stop_and_drain` 在接纳不明时停止相关工作，保留设备继续清理。命令不可再用，
  设备持有追踪记录。不能依据错误码推断工作未执行。见[提交与退休](submission-retirement.md)。

以上处理函数由宿主提供。单份回执适用于一次可独立判定的提交。
多次调用部分接纳时必须逐项保留结果，不能用最后一次拒绝覆盖之前的接纳。
接纳时 `issue == gpu::submit_issue::none` 且 `reason.ok()`。失败时 `reason` 是
Caors 错误，`issue` 指明调用方下一步要检查的条件。错队列用 `wrong_queue`，
关闭用 `closed`，两者都可能保留命令。遇到 `capacity` 先推进完成通知再试，
`allocation_failed` 需要先缓解内存压力。空命令返回 `empty_command`。
接纳不明或设备丢失时以 `status` 决定命令处置，不能凭错误原因重放。

## 采样器请求

离屏工具可分别设置放大、缩小和 mip 过滤，以及三个方向的寻址模式。默认最近点过滤、
边缘钳制。超出最近点与线性、边缘钳制与两种重复模式的枚举值在本地拒绝。
通过 `instance.poll()` 推进后再取值，保持 Owner 至绑定建立。
`sampler_desc::compare` 默认关闭。比较采样器可以创建，普通颜色采样器槽会拒绝它。
当前颜色纹理用例不覆盖深度比较。

```cpp
gpu::sampler_desc filtering{};
filtering.min_filter = gpu::filter_mode::linear;
filtering.mag_filter = gpu::filter_mode::linear;
filtering.address_u = gpu::address_mode::repeat;
auto pending_sampler = device.request_sampler(filtering);
```

## 从纹理创建视图

首版为二维、单采样 `rgba8_unorm` 或 `bgra8_unorm` 纹理，层数与 mip 级数默认均为 1。
视图沿用原格式。用途至少包含 `sampled` 或 `render_attachment` 才能创建视图。
`base_mip` 和 `base_layer` 从零开始，两项计数为零时分别选到末尾。
一层对应二维视图，多层对应二维数组视图。跨设备、失效引用与越界范围都会被拒绝。

以下各段按宿主事件分步执行，应用保留请求，在每次事件开始时调用 `instance.poll()`。
`report` 为宿主错误处理函数。

```cpp
gpu::texture_desc desc{};
desc.width = 64;
desc.height = 64;
desc.usage = gpu::texture_usage::render_attachment | gpu::texture_usage::copy_src;
auto pending_image = device.request_texture(desc);
```

```cpp
auto created = pending_image.try_take();
if (!created) return;
if (created->failed()) return report(created->error().reason);
auto image = std::move(*created).value();
auto pending_view = device.request_texture_view(image.ref());
image.reset();  // 已受理的请求保留底层纹理
```

```cpp
auto made = pending_view.try_take();
if (!made) return;
if (made->failed()) return report(made->error().reason);
gpu::texture_view view = std::move(*made).value();
```

已有 View 保留底层纹理。若后续回读还要用原 Texture Ref，必须在重置前录制该操作，
或保留 Owner 到最后一次建立依赖。视图不会使失效的原引用重新可用。

## 逐步验证

| 阶段 | 只从公开接口观察的结果 |
|---|---|
| 030、031 | 合法描述可创建和移动。零尺寸、越界 mip 等失败后能继续创建。重置后旧引用失效。 |
| 039–043 | 跨设备、过期引用、范围越界必须由实际录制操作拒绝。释放源 Owner 后，已录制工作仍可提交。 |
| 044–048 | 上传已知字节并比对回读。另用已有视图渲染，检查像素。提交失败分支能决定是否重录。 |

030、031 的第一轮不依赖完整命令系统。录制与实际读写的后续证据回填相应条目，
不能用内部释放计数代替消费结果。
