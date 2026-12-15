<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Granit contributors -->

# M4 内存与传输公共 API 与草案

[设计索引](../README.md) · [内存契约 GMT](memory-transfer.md) · [实施清单](../../implementation.md)

**070–072 已接入，073–075 为候选设计。** 以下声明位于 `granit::gpu`，示例使用别名
`gpu`。现有[单次上传和回读](memory-transfer.md#基础上传与回读)继续可用。
宿主用同一个设备、默认队列和 `instance.poll()`，无需创建窗口、帧或传输线程。

| 调用方要做什么 | 首选入口 | 什么时候能继续 |
|---|---|---|
| 一次更新少量常量，随后绘制 | 现有 `encoder.upload_buffer` | 成功返回即可改写源，绘制可录在同一条命令里 |
| 分批加载网格和纹理 | `device.create_upload_batch`，结束后交给现有队列 | 追加成功就能释放源。提交获接纳后按队列顺序安排消费者 |
| 判断能否发布加载结果 | 保留 `receipt.observer` | 本次提交成功后再由应用判断资产版本和完整性 |
| 要求 CPU 直接写入复制源 | 创建时要求可映射，随后 `request_mapping` | 租约交付后填充字节，成功提交写入并解除映射后才允许 GPU 使用 |
| 保存截图或计算结果 | 现有 `receipt.download` | 只在回读成功后取拥有型数据，映射细节由后端负责 |

## 073 一次加载与重试（候选）

宿主已有一个具备 `copy_dst` 的缓冲区和一张同用途的 RGBA8 纹理。下面构建一条命令，
上传顶点和第 0 级 3×2 的完整图像。例中 `pixels` 恰有 24 字节。错误返回时放弃整批，
上层仍持有原资产。需要拆批时按下文的接纳规则处理。

```cpp
auto build_upload(gpu::device& device, gpu::buffer_ref vertices, gpu::texture_ref texture,
                  std::span<const std::byte> mesh, const caors::shared_byte_buffer& pixels)
    -> caors::result<gpu::command_buffer, gpu::transfer_error> {
  auto opened = device.create_upload_batch();
  if (opened.failed()) return caors::unexpected{opened.error()};
  auto batch = std::move(opened).value();
  auto a = batch.upload_buffer(vertices, 0, mesh);
  if (a.failed()) return caors::unexpected{a.error()};
  gpu::texture_region region{.width = 3, .height = 2};
  auto b = batch.upload_texture(texture, region, {}, pixels.view());
  if (b.failed()) return caors::unexpected{b.error()};
  return std::move(batch).finish();
}
```

每轮事件至多尝试一次提交。命令和 `done` 由宿主跨事件保存。示例返回真表示退出
提交阶段。`handle_failure` 接收完整回执，决定如何处理剩余命令和故障。

```cpp
bool enqueue(gpu::queue& queue, gpu::command_buffer& commands,
             std::optional<gpu::submission>& done) {
  auto receipt = queue.submit(commands);
  if (receipt.status == gpu::submit_status::accepted) {
    done = std::move(receipt.observer);
    return true;
  }
  if (receipt.status == gpu::submit_status::rejected_reusable &&
      receipt.issue == gpu::submit_issue::capacity)
    return false;
  handle_failure(receipt, commands);
  return true;
}
```

`done` 初始为空。接纳后停止调用 `enqueue`。后续事件推进实例，读取 `done->status()`。
空值继续等，失败不发布，成功表示整批传输成功。发生接纳不明时禁止重放，按
[设备故障流程](device-api.md)继续排空。丢弃观察者只停止观察。
不能以源已复制、完成点已分配、资源已可清理或另一次提交成功推断本批成功。

### 候选声明

```cpp
enum class transfer_issue : std::uint8_t {
  invalid, unsupported, batch_limit, budget_limit, busy, closed, device_lost, failed
};
struct transfer_error {
  transfer_issue issue;
  caors::error reason;
};
struct texture_region {
  std::uint32_t mip{}, layer{}, x{}, y{}, width{}, height{};
};
struct data_layout {
  std::uint64_t offset{}, bytes_per_row{};
};
struct upload_limits {
  std::uint64_t bytes{};
  std::uint32_t operations{};
};
class upload_batch {
public:
  upload_batch(upload_batch&&) noexcept;
  upload_batch& operator=(upload_batch&&) noexcept;
  ~upload_batch();
  upload_limits remaining() const noexcept;
  caors::result<void, transfer_error> upload_buffer(
      buffer_ref, std::uint64_t, std::span<const std::byte>) noexcept;
  caors::result<void, transfer_error> upload_buffer(
      buffer_ref, std::uint64_t, const caors::shared_byte_buffer&) noexcept;
  caors::result<void, transfer_error> upload_texture(
      texture_ref, texture_region, data_layout, std::span<const std::byte>) noexcept;
  caors::result<void, transfer_error> upload_texture(
      texture_ref, texture_region, data_layout, const caors::shared_byte_buffer&) noexcept;
  caors::result<command_buffer, transfer_error> finish() && noexcept;
};
```

`device` 新增成员。

```cpp
caors::result<upload_batch, transfer_error> create_upload_batch() const noexcept;
```

- 批次只移动，在宿主线程串行构建。设备关闭后停止追加和结束录制，归还未提交批次后继续推进排空。成功追加保活目标，释放外部 Owner 后不能再用旧 Ref
  追加，已录制操作仍有效。按追加顺序执行，统一参加提交时的资源状态检查。
- 两种源首版都在成功返回前复制。失败不保留源。共享字节缓冲允许直接传拥有者，
  与现有录制器语义一致。延迟复制需要额外的源消费通知，首版不引入这项等待。
- 空批结束失败。`finish()` 无论成败都消费批次，成功移交全部保活给一条命令。
  不自动提交或拆批。析构、移动覆盖及失败时归还未移交工作。
- 本地校验、批次上限、预算或暂忙拒绝都不追加、不消耗剩余额度。后端发生无法恢复的
  录制失败时整批失效，禁止提交半批。只有接纳成功才按现有规则发布队列状态。

| 追加失败 | 调用方下一步 |
|---|---|
| `batch_limit` | 先结束非空批。空批仍放不下时拆分缓冲区范围或已初始化纹理的行。首次整级写放不下时明确失败 |
| `budget_limit` | 超出配置硬上限或必须由应用释放资源，缩小请求或减少占用，禁止原样轮询 |
| `busy` 与 Caors `pending` | 在途工作释放后可再试。先交付或丢弃自己持有的批次，再推进实例 |
| `invalid`、`unsupported` | 修正范围、用途或来源，必要时选另一条合法路径 |
| `closed`、`device_lost`、`failed` | 放弃本批并检查设备状态。保留具体 Caors 原因，内存分配失败不等同于暂忙 |

## 074 纹理区域与行布局（候选）

首版每次写一个 mip 的一个数组层。坐标和尺寸以纹素计，相对该级左上角。
按目标 RGBA8 或 BGRA8 的字节顺序输入，不转换颜色。层与 mip 先验界，再计算该级尺寸。
宽高非零，检查 `width <= mip_width - x` 前先验证起点，高度同理。
首版拒绝未支持的压缩格式，不能套用四字节公式。

`offset` 是源首字节位置。`bytes_per_row` 为零取紧密行长，否则不得小于行长。
用检查过的整数乘加计算源末端，最后一行无需补齐。

```text
row = width * 4
end = offset + (height - 1) * stride + row
```

要求 `end <= source.size()`。3×2、偏移 4、行距 16 时最少 32 字节，31 字节必须失败。
源按字节复制，后端承担暂存对齐及重排。如 [WebGPU 编码复制](https://www.w3.org/TR/webgpu/#abstract-opdef-validating-gputexelcopybufferinfo)
的行距约束只用于内部复制布局。批次逻辑字节计 24，暂存占用按实际预留空间单独计算。
局部写不使整个未初始化子资源变为可读。首版保守要求先完整初始化，再局部覆盖。
对未初始化区域的分片覆盖合并由 078 验证，不能从任一局部成功推断全部可读。

## 070 内存意图与实际能力

当前 Vulkan 先查找符合偏好的内存类型，无匹配或设备内存不足时尝试其他合法类型。
WebGPU 由浏览器选择存储。两个后端的 `direct` 都返回 `none`，直到 075 能交付租约。
硬要求直接映射返回 `unsupported`。仅表达偏好的调用方可按用途继续上传或回读。

```cpp
enum class memory_intent : std::uint8_t { automatic, device, upload, readback };
enum class map_access : std::uint8_t { none, write, read };
struct buffer_access {
  map_access direct{};
  bool copy_src{}, copy_dst{};
};
```

在 `buffer_desc` 尾部追加以下两项，使原有聚合初始化保持默认行为。

```cpp
memory_intent memory{memory_intent::automatic};
bool require_mapping{};
```

在 `device` 查询实际能力，过期、异设备和关闭后查询返回错误。

```cpp
caors::result<buffer_access> query_access(buffer_ref) const noexcept;
```

- `automatic` 由后端选择，`device` 偏好 GPU 常驻。两者都不接受 `require_mapping`。
  纹理首版仍用现有描述和复制路径，内存位置、堆与原生句柄均不公开。
- `upload` 偏好 CPU 写，`readback` 偏好 CPU 读。意图不增加用途。
  `require_mapping` 为真时必须提供对应直接访问，否则创建失败并返回 Caors
  `unsupported`。若只是偏好，可以返回不可直接映射的缓冲区。
- 创建普通可更新存储缓冲时声明 `storage | copy_dst`，直接写不可用仍能上传。
  读回目标数据需要源具备 `copy_src`。查询到的复制能力只表示许可，实际使用仍检查
  初始化、范围及当前冲突。不要对仅具备 `copy_src` 的缓冲假定能用上传批次写入。
- [WebGPU 缓冲用途](https://www.w3.org/TR/webgpu/#buffer-usage)限制映射与其他用途的组合。
  因此跨端默认选择传输，直接映射仅供确实需要访问该缓冲的调用方显式要求。

以下为 075 候选调用。已有缓冲要更新时，宿主按实际访问能力选择。下面的 `start_write` 见下一节，
`keep_request` 接管请求，`copy_upload` 走普通上传。两条路径都写前 64 字节。

```cpp
void update(gpu::device& device, gpu::buffer_ref dst) {
  auto access = device.query_access(dst);
  if (access.failed()) return report(access.error());
  if (access.value().direct == gpu::map_access::write)
    return keep_request(start_write(device, dst));
  if (access.value().copy_dst) return copy_upload(dst);
  report(caors::errc::unsupported);
}
```

## 075 直接映射（候选）

```cpp
class mapping_lease {
public:
  mapping_lease(mapping_lease&&) noexcept;
  mapping_lease& operator=(mapping_lease&&) noexcept;
  ~mapping_lease();
  caors::result<std::span<const std::byte>> read() const noexcept;
  caors::result<std::span<std::byte>> write() noexcept;
  caors::result<void> commit() && noexcept;
private:
  friend class request<mapping_lease>;
  explicit mapping_lease(detail::link) noexcept;
};
```

`device` 沿用异步请求模式，`request_stage` 增加 `mapping`。成功交付唯一租约。
以下按设备成员声明。

```cpp
request<mapping_lease> request_mapping(buffer_ref, map_access, std::uint64_t offset,
                                       std::uint64_t size) const noexcept;
```

例如宿主要求直接填充一个复制源。缓冲创建和映射分别在不同事件取值。

```cpp
auto create_source(gpu::device& device) {
  return device.request_buffer({.size = 64, .usage = gpu::buffer_usage::copy_src,
                                .memory = gpu::memory_intent::upload, .require_mapping = true});
}
auto start_write(gpu::device& device, gpu::buffer_ref src) {
  return device.request_mapping(src, gpu::map_access::write, 0, 64);
}
void progress_write(gpu::request<gpu::mapping_lease>& pending) {
  auto ready = pending.try_take();
  if (!ready) return;
  if (ready->failed()) return report(ready->error().reason);
  auto lease = std::move(*ready).value();
  auto bytes = lease.write();
  if (bytes.failed()) return report(bytes.error());
  for (auto& b : bytes.value()) b = std::byte{42};
  auto result = std::move(lease).commit();
  if (result.failed()) return report(result.error());
  schedule_copy();
}
```

`report` 与 `schedule_copy` 由宿主实现，并让该请求退出轮询。宿主保留缓冲 Owner
直到录制复制。读租约仅允许 `read()`，视图只读，使用结束析构即可。

| 阶段 | 有效性与关闭规则 |
|---|---|
| 请求 | 宿主串行调用，偏移为 8 的倍数，长度非零且为 4 的倍数，必须在界内。`none` 和错误模式失败。读要求已初始化 |
| 等待 | 按整缓冲互斥。已有录制、在途使用或其他映射冲突时本地拒绝，返回 `pending`，调用方先解除冲突再新建请求。已受理请求禁止新 GPU 使用。请求取值前释放 Owner 则取消交付 |
| 交付 | 已完成必要的缓存失效。租约独立保活底层分配。移动转交责任，旧对象不可访问。借用视图不得跨移动、提交或析构。写入方须填满声明区间 |
| 提交写入 | `commit()` 一次性结束写租约并报告刷新结果，成功后标记区间已初始化。它不提交队列工作。失败或放弃都不保证回滚，目标区间失效，重新写入前禁止读取 |
| 退出 | 取消未交付请求后继续推进，迟到成功由库解除映射。已交付租约不被关闭强制撤销，宿主停止访问并归还。设备关闭或丢失后写提交只清理并返回失败。底层映射和回调未结清前不得报告排空 |

如果平台无法保证已借出视图的寿命，应报告不支持直接映射。原生非一致内存的刷新还需
[按缓存原子处理](https://docs.vulkan.org/refpages/latest/refpages/source/vkFlushMappedMemoryRanges.html)，
不得影响相邻仍在使用的分配。整缓冲互斥简化跨端验证，代价是互不重叠的区间也不能并发映射。

## 071–072 预算、池和接纳

```cpp
struct memory_limits {
  std::optional<std::uint64_t> resources, staging, readback;
};
struct allocation_stats {
  std::uint64_t logical{}, backing{}, reusable{}, in_flight{};
  std::optional<std::uint64_t> estimated_physical, actual_physical;
};
struct memory_stats {
  allocation_stats resources, staging, readback;
};
```

在 `device_desc` 尾部追加 `memory_limits budget{};`，单位为字节。未指定由设备策略设置，
显式零禁止该类新增分配。默认不额外限制普通资源，上传和回读分别限制为 64 MiB。
这两个初值用于有界接纳，尚未针对负载调优。
`device` 新增两个宿主线程快照查询，调用不推进、不预留，关闭清理时可能失效，排空后不再提供。

```cpp
caors::result<memory_limits> effective_budget() const noexcept;
caors::result<memory_stats> memory_usage() const noexcept;
```

- 普通资源计入自有缓冲和纹理。视图、绑定引用和交换链借入图像不另计费。
  Vulkan 使用内存需求大小，WebGPU 使用请求的缓冲字节或各层各级纹素字节总数。
  超预算时检查 `request_issue::budget_limit`，`required` 和 `available` 给出当时的字节数。
  上传和回读在录制阶段额度不足返回 `out_of_memory`，未追加操作，可继续录制其他命令。
- 限额控制库实际申请并持有的底层分配容量。按分配唯一计费，申请前预留，失败归还，
  异步失败等真实释放后结清。后端不公开物理占用时，仍可限制库提交的分配大小，
  不承诺驱动显存硬上限。不能可靠计量必要容量时显式拒绝对应硬限制。
- `logical` 按活跃对象有效载荷计，`backing` 含池中空闲页、对齐和待安全释放的分配。
  `reusable` 只含可立即复用的空间，`in_flight` 是在途保活的去重容量。
  资源分配、上传暂存和回读暂存分别归入一类。回读交付后的应用自有 CPU 数据不占用回读池。
  这些指标可能重叠。物理估算和实测各自可缺失，禁止用零表示未知或直接加总共享内存。
- 上传页默认 64 KiB，预算较小时可缩小。按空隙分配切片，超出常规页的请求单独分配。
  释放切片只增加可用空间，最多缓存一张空闲常规页，实际释放才降低 `backing`。
  Vulkan 按非一致缓存原子隔离切片。WebGPU 的 CPU 副本与队列复制源各计一次，
  `reusable` 表示可再写入的有效容量。队列提交前才将对应切片写入私有复制源。
  回读每次独立分配，按含行尾对齐的复制范围占用额度，映射结束后释放。
- 073 的批量上传将与单次上传共用暂存预算。批次上限由新批次的 `remaining()` 给出。
- 设备已有 `submission_capacity`。在命令上保留批量上传分类以便 077 限制流式接纳，
  不另建队列。容量为一时须验证普通工作能恢复，不能永久为某类工作保留唯一槽。
  页大小、回收阈值和流式并发配额留给实现测量，不进入应用调用参数。

## 从候选到验收

| 任务 | 必须观察到的结果 |
|---|---|
| 070 | 同一存储用途分别测试偏好和硬要求。不可映射时前者仍能复制，后者明确失败 |
| 071–072 | 两批共享一页，延迟一批后另一批释放，重复使用空闲区不降低底层计费。另测大块、分配失败、整页释放及物理占用未知 |
| 073 | 两类源追加后立即覆盖或释放，回读逐字节一致。耗尽操作数、字节及全局容量，重试不重复写，接纳不明不重放 |
| 074 | 3×2 紧密与带填充源、末行无填充、越界 mip 和层、偏移与乘加溢出。核对 RGBA 与 BGRA 字节 |
| 075 | 错误方向、移动、重复提交、放弃写、刷新失败、关闭中归还、回调迟到和设备丢失。冲突期间禁止 GPU 访问，排空后无借用 |

用父工程与安装包分别编译公共调用，Vulkan 和浏览器 WebGPU 核对实际数据。
故障与延迟用可控后端覆盖。076 的异步回读、077 的接纳压力和 078 的多级纹理另行验收。
