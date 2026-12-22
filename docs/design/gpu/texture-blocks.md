<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Granit contributors -->

# 纹理格式与压缩块传输

[调用方接口](../../reference/gpu.md#压缩纹理与源布局)已接入。扩展 GRANIT-074 和 GRANIT-078。
沿用[格式筛选与描述预检](capabilities-raster.md)和[传输公共 API](transfer-api.md)。
下文 `gpu` 指 `granit::gpu`，示例中的错误处理与资产选择函数由调用方提供。

## 先选择可用的制品

上层将制品格式映射到 `texture_format`，自行维护持久化编号和候选顺序。
以下调用方持有同一张颜色纹理的 BC7 sRGB 与 RGBA8 sRGB 两份数据，要求线性过滤。

```cpp
using format = gpu::texture_format;
using usage = gpu::texture_usage;
gpu::texture_desc desc{width, height, 1, levels, format::bc7_rgba_unorm_srgb,
                       usage::sampled | usage::copy_dst};
for (auto candidate : {format::bc7_rgba_unorm_srgb, format::rgba8_unorm_srgb}) {
  desc.format = candidate;
  auto caps = device.query_format(candidate);
  if (!caps)
    return report(caps.error());
  if (!caps->filterable)
    continue;
  auto check = device.check_texture(desc);
  if (!check) {
    if (is_unsupported(check.error()))
      continue;
    return report(check.error());
  }
  return start_upload(device.request_texture(desc), desc, asset_for(candidate));
}
return no_usable_variant();
```

`start_upload` 保留请求、描述和对应制品，按既有异步流程推进到资源就绪。
不允许只换格式标签继续用原字节。数据纹理选择线性格式，颜色纹理按制品编码选 sRGB。
设备重建后重新选择。查询错误、设备丢失和非法描述须上报，不能当作不支持跳过。

- 本阶段增加 `r8_unorm`、`rg8_unorm`、`rgba8_unorm_srgb`、BC1 RGBA、BC3 RGBA、
  BC5 RG UNORM、BC7 RGBA、ASTC LDR 和 ETC2。彩色压缩格式区分线性与 sRGB，
  ASTC 块尺寸和 ETC2 的 RGB、RGB+A1、RGBA 由格式枚举区分。BC5 只提供线性数据。
- 默认尝试启用设备支持的可选压缩族，缺少某族不影响普通设备创建。
  已知但未启用的格式返回空能力。只按当前设备报告采样、过滤和复制能力。
  压缩格式不允许作为附件、呈现格式或多采样目标。过滤能力不能代替用途组合预检。
- 首版不要求 BC2、BC4、BC6H、EAC 或 ASTC HDR。压缩编码、生成 mip、转码、
  资产封装与选择策略留给调用方。采样沿用现有浮点纹理绑定和视图维度。

## 无设备计算源布局

使用两个纯查询函数，返回值不借用设备或输入数据。只需要上传时两者都可省略。

```cpp
namespace granit::gpu {
struct texture_format_info {
  std::uint32_t block_width, block_height, bytes_per_block;
  bool compressed, srgb;
};
struct texture_copy_layout {
  std::uint64_t row_bytes, rows, row_pitch, required_bytes;
};
[[nodiscard]] caors::result<texture_format_info>
describe_texture_format(texture_format format) noexcept;

[[nodiscard]] caors::result<texture_copy_layout>
compute_texture_layout(const texture_desc& desc, texture_region region,
                       data_layout source = {}) noexcept;
}
```

普通格式按 1×1 块描述。拒绝 `none` 和未知枚举。深度格式可描述，布局计算仍拒绝
不支持传输的深度格式。现有 `texture_format_size` 仅表达每纹素字节数，压缩格式
返回零，内部调用点统一迁到块布局，避免用零计费。布局计算只检查格式、几何、层级、
源布局和整数范围，不判断设备能力、用途、预算或初始化状态。

## 逐层逐级上传

```cpp
gpu::texture_region region{mip, layer, 0, 0, mip_width, mip_height};
gpu::data_layout source{offset, 0};
auto layout = gpu::compute_texture_layout(desc, region, source);
if (!layout)
  return report(layout.error());
if (bytes.size() < layout->required_bytes)
  return truncated_input();
return batch.upload_texture(image.ref(), region, source, bytes);
```

区域始终用逻辑纹素，行距和偏移始终用字节。每次上传一个 mip 的一个物理层，
Cube 面按已有层顺序处理。首写覆盖完整子资源，后续局部覆盖的起点必须按块对齐。
宽高分别要求整块，允许在对应 mip 右边或下边结束时覆盖最后一个不完整块。
越界、空区域、短行距和溢出在追加前拒绝。失败不改批次，提交时复查初始化。

- `row_bytes` 为宽度除以块宽向上取整后乘每块字节数，`rows` 为高度除以块高向上取整。
  `row_pitch` 取非零的源行距或紧密行长，不向调用方强加后端暂存对齐。
- `required_bytes = offset + (rows - 1) * row_pitch + row_bytes`，包含源前缀，
  最后一行不要求尾部填充。逻辑传输量为 `rows * row_bytes`，暂存另计。
- 例如 12×12 BC7 的 mip 1 为 6×6，需两行，每行 32 字节。偏移 8、行距 48 时
  至少需 88 字节，87 字节失败。末级 1×1 仍需完整 16 字节。回读单层单级视图
  返回紧密块字节，宽高仍为逻辑纹素，不解码成 RGBA。

[WebGPU 纹理创建](https://www.w3.org/TR/webgpu/#texture-creation)的基础尺寸限制
由设备预检处理，本版基础尺寸未对齐时返回 `unsupported`，保留调用方指定的逻辑尺寸。
小 mip 复制按 [WebGPU 物理子资源范围](https://www.w3.org/TR/webgpu/#copies)
和 [Vulkan 边缘复制规则](https://docs.vulkan.org/spec/latest/chapters/copies.html)
分别转换。上传和回读共享校验，后端独立计算暂存行距。
