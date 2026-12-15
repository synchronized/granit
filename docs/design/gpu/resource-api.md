<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Granit contributors -->

# 资源创建、借用与提交的候选 API

[使用与验收](../public-api.md) · [设备入口](device-api.md) · [资源契约](resource-ownership.md)

以下为待评审的 C++ 片段，尚未编译。`gpu` 代表 `granit::gpu`。宿主持有可用的 `device` 和
借用的 `queue`，提供 `report`、`verify` 和完成结果处理函数。描述字段、方法和返回形态均为候选。

## 把临时缓冲区交给录制函数

离屏工具准备一段已初始化的数据，录制一次复制，随后立即释放源 Owner。
`destination` 是同设备、至少 256 字节且允许复制写入的 `buffer_ref`，由调用者保留目标 Owner
供后续回读。`encoder` 已由设备创建。宿主的 `upload_known_bytes` 负责检查上传接纳结果，
按[上传契约](memory-transfer.md)保留输入并保证复制能看到已上传的 256 字节。

```cpp
gpu::buffer_desc desc{};
desc.size = 256;
desc.usage = gpu::buffer_usage::copy_src | gpu::buffer_usage::copy_dst;
auto created = device.create_buffer(desc);
if (!created.ok()) return report(created.error());

gpu::buffer source = std::move(created).value();
gpu::buffer_ref borrowed = source.ref();
gpu::buffer owned = std::move(source);
verify(source.empty());

auto uploaded = upload_known_bytes(queue, borrowed);
if (!uploaded.ok()) return report(uploaded.error());
auto copied = encoder.copy_buffer(borrowed, 0, destination, 0, 256);
if (!copied.ok()) return report(copied.error());
owned.reset();
verify(!device.contains(borrowed));
```

移动 Owner 不改变借用指向的资源。录制函数只需要 `buffer_ref`，无需接管 Owner。
`contains` 仅用于示例断言。普通调用直接检查 `copy_buffer` 的结果，查询无法保证后续使用时仍然有效。
录制成功保留必要依赖。重置 Owner 后，即使新建同尺寸缓冲区，旧引用也不能再录制。
已建立的依赖不冻结内容，上传顺序和访问冲突另按[命令状态](command-recording.md)验证。

## 调用方如何决定重试

继续使用上面的 `encoder`。建议提交接收可变命令对象，显式返回接纳情况与消费结果。
这里的 `keep_observing`、`handle_rejection`、`handle_uncertain` 是宿主分支，须保存需要后续处理的值。

```cpp
auto finished = encoder.finish();
if (!finished.ok()) return report(finished.error());
auto commands = std::move(finished).value();
auto result = queue.submit(commands);
if (result.accepted()) {
  keep_observing(std::move(result).submission());
} else if (result.indeterminate()) {
  handle_uncertain(result.error());
} else {
  handle_rejection(result.error(), result.command_consumed(), std::move(commands));
}
```

- 接纳后不重复提交，跟踪 `submission` 的终态。回读交付后按字节比较，不能只检查提交返回值。
- 只有确定未入队、命令未消费、依赖仍合法时才能修正原因后重试。已消费时需要重录，
  上例源 Owner 已释放，必须重新准备源数据。错误路径不能假定旧借用仍有效。
- 接纳不明时不重试。设备继续保管在途记录，调用方停止相关工作并推进故障清理。
  具体回收条件见[提交与退休](submission-retirement.md)。是否用独立结果类型表达这些分支仍待评审。

## 从纹理创建视图

离屏工具需要把单层颜色纹理作为附件。下例约定 `texture_desc` 为二维、单层、单 mip、
单采样的默认描述，`create_view({})` 选择完整颜色子资源。`use_color_attachment` 为宿主录制函数。

```cpp
gpu::texture_desc desc{};
desc.width = 64;
desc.height = 64;
desc.format = gpu::texture_format::rgba8_unorm;
desc.usage = gpu::texture_usage::render_attachment | gpu::texture_usage::copy_src;
auto created = device.create_texture(desc);
if (!created.ok()) return report(created.error());
gpu::texture image = std::move(created).value();
gpu::texture_ref borrowed = image.ref();
auto made = image.create_view({});
if (!made.ok()) return report(made.error());
gpu::texture_view view = std::move(made).value();
image.reset();
verify(!device.contains(borrowed));
auto recorded = use_color_attachment(encoder, view);
if (!recorded.ok()) return report(recorded.error());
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
