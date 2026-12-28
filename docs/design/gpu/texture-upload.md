<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Granit contributors -->

# 新纹理分批初始化（候选）

面向独立应用和上层引擎。以下接口待实现，当前行为见[传输公共 API](transfer-api.md)。
目标是让调用方一次提供完整数据，跨批完成后才拿到可创建视图的纹理。

## 现有路径与反例

[查看器](../../../examples/model_viewer/viewer.h)按完整 mip 拆批。
[上传批次](../../../include/granit/gpu/device.h)默认最多 16 MiB 逻辑数据、256 次操作。
[提交校验](../../../src/gpu/command/recording.cpp)跟踪每层每级的有效性，
未初始化时拒绝局部首写。仅在查看器按行切片会在首批被拒绝。

以下按空批、满宽条带、暂存也限制为 16 MiB 推算单层基础级，不含 mip 尾部和设备开销。
实际批数受预算影响。这是算术核对，未运行 GPU。

| 正方形边长与格式 | 有效字节 | 暂存行距 | 每批最多块行 | 批数 |
|---|---:|---:|---:|---:|
| 2048 RGBA8 | 16,777,216 | 8192 | 2048 | 1 |
| 4096 RGBA8 | 67,108,864 | 16384 | 1024 | 4 |
| 8192 RGBA8 | 268,435,456 | 32768 | 512 | 16 |
| 4097 BC7 | 16,810,000 | 16640 | 1008 | 2 |

提高单批上限会放大暂存峰值。先整级清屏会多写一次，还要求格式支持相应操作。
开放任意矩形首写则要证明并集无洞。建议仅为独占新纹理增加有序条带路径，
保留公开批次的校验和额度。代价是首版每请求最多一批在途，吞吐需实测。

## 调用方草案

在 GPU 层提供只移动的 `texture_upload_request`。调用方提供带 `copy_dst` 的
`texture_desc` 和每个层级的数据。下例为单层单级，`pixels` 是
`caors::shared_byte_buffer`，`desc` 已声明采样用途。

```cpp
std::array levels{
    gpu::texture_upload_source{.mip = 0, .layer = 0, .layout = {}, .bytes = pixels}};
auto op = gpu::texture_upload_request::begin(device, desc, levels);
if (!op)
  co_return caors::unexpected{op.error()};
auto image = co_await std::move(*op);
if (!image)
  co_return caors::unexpected{image.error()};
auto view = co_await device.request_texture_view(image->ref());
// 将纹理和成功创建的视图一起交给调用方缓存。
```

- `begin(const device&, texture_desc, std::span<const texture_upload_source>)`
  返回 `caors::result<texture_upload_request>`。同步复制元数据，按值保留共享字节句柄。
  允许多个条目用不同 `data_layout` 偏移引用同一分配。调用成功后可释放原数组和句柄。
- [查看器解码结果](../../../examples/model_viewer/decode_job.h)持有
  `caors::background::output`，只提供只读视图。为避免再复制整条 mip 链，建议另设
  `begin_borrowed`，源条目将字节句柄换为 `std::span<const std::byte>`。
  元数据仍复制。调用方保证字节不变且存活至终态、同步取消返回或请求析构。
  移交协程后须等协程释放请求，不能在发出停止信号时释放。
  仅设备线程推进时访问源，录制成功的条带只引用自有暂存，后台回调不得持有源指针。
- 同一设备线程串行调用 `try_take(const device&)`，返回
  `std::optional<caors::result<texture>>`。空值表示待推进，终态只取一次，
  设备不匹配拒绝且不消费。幂等 `cancel()`、析构和移动覆盖均停止后续录制。
- 直接等待复用[复合请求](../../../include/granit/integrations/caors/compound_async.h)
  的通知与解绑模式，适配放在 Caors 集成层，避免 GPU 依赖 rendering。
  宿主继续推进原实例。无调度器可轮询，不阻塞浏览器线程。

## 内部不变量

1. 创建前用 `check_texture`、`compute_texture_layout` 和现有格式规则检查用途、
   尺寸、可上传性、行距、偏移、末行和整数溢出。每个层与 mip 恰一次，拒绝遗漏、
   重复和越界。按层、级、块行排序推进，独占新纹理，禁止传入已有目标。
2. 满宽条带从已接纳的下一块行开始。按源行距读取，按有效行字节扣批次额度，
   按 256 字节对齐行距和实际分配约束检查暂存预算。沿用[压缩边缘规则](texture-blocks.md)，
   末条带裁到实际纹素高度。小级可合批，同时受操作数限制。
3. 私有录制分别标识可丢弃旧内容、连续写入和完成覆盖。提交时校验目标、层级和
   连续前缀，批内先用临时游标，接纳后才提交进度，末条带才建立整级有效性。
   [Vulkan](../../../src/gpu/backends/vulkan/command.cpp) 当前用 `use.complete`
   选择 `UNDEFINED`。只有首条带可丢弃，后续条带必须保留已写数据，否则会丢掉早先写入。
   [WebGPU](../../../src/gpu/backends/webgpu/command.cpp) 复用缓冲到纹理复制，
   双端核对目的偏移、行距和尾块。
4. 放不下时先提交非空批。空批缩到一块行仍超硬预算则明确失败。暂忙只等待可释放
   的在途资源，登记通知并复查状态，禁止持有未提交批等待自己释放额度。
   接纳不明禁止重放。仅全部提交确认成功后移交所有者。
5. 取消、失败、关闭或设备丢失时不发布，解除等待并释放未提交工作。
   已接纳工作由原设备保活至安全退休。新设备重新发起，调用方拒绝旧代迟到结果。
   查看器仍须等同图所有颜色用途及视图成功后一起发布，失败沿用原绑定。

本请求不做局部更新、跨帧驻留、虚拟纹理、解码或 mip 生成。
分批限制暂存峰值，无法消除完整源和目标纹理本身的内存需求。
验收安排见[版本计划](../../versions/v0.92.0.md#实施计划)。
