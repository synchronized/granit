<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Granit contributors -->

# 设备能力查询与光栅状态

**候选设计，尚未实现。** 适用于[通用渲染计划阶段 1](../../plans/reusable-rendering.md)。
现有接口以[设备公共头](../../../include/granit/gpu/device.h)为准。
下文省略命名空间和无关字段，示例中的 `gpu` 指 `granit::gpu`。

## 调用侧先选设备，再选渲染路径

独立查看器只需要最低尺寸和层数。宿主可以在请求前检查适配器，避免请求不可用的配置。

```cpp
gpu::device_desc desc{};
desc.required_limits.max_texture_dimension_2d = 4096;
desc.required_limits.max_texture_array_layers = 6;
const auto available = adapter.limits();
if (available.max_texture_dimension_2d < 4096 || available.max_texture_array_layers < 6)
  return choose_smaller_scene();
auto pending = adapter.request_device(desc);
```

在现有 `device_limits` 尾部增加这两个 `std::uint32_t` 字段。第一项是宽高各自的上限，
第二项按物理层计。请求值表示最低要求，零沿用后端默认值。允许设备启用更高值。
保持[设备申请与退出](device-api.md)的异步流程。直接申请设备和经适配器申请都须检查要求。
Vulkan 选择设备时检查，WebGPU 只提交非零要求并在创建后读取实际限制。
在现有 `request_issue` 末尾追加 `texture_dimension_limit` 和 `texture_layer_limit`。
复用 `request_error.required` 和 `available`，分别以纹素或层数表示。多项同时失败时
按缓冲区、尺寸、层数顺序报告首项。后端未提供具体失败原因时保留原错误，不猜测限值。

| 使用者的问题 | 查询入口 | 约束 |
|---|---|---|
| 能否申请这组最低限制 | `adapter.limits()` | 不保证逻辑设备默认启用相同上限 |
| 当前能申请多大的资源 | `device.limits()` | 通用上限，具体格式和用途还需检查 |
| Uniform 和 Storage 能绑定多长、偏移如何对齐 | `device.binding_limits()` | 沿用现有字节单位和动态绑定额度 |
| 一组入口能否共同使用这些绑定 | `device.check_shader_bindings(...)` | 复用逐阶段及组合检查 |
| 能录制哪些管线状态 | `device.pipeline_limits()` | 追加 `bool depth_bias_clamp{}` |
| 本应用留给资源的预算 | `device.effective_budget()` | 独立于硬件能力和驱动分配结果 |

## 格式筛选与描述预检

建议增加以下值类型和两个 `device` 成员。只查询当前逻辑设备，宿主线程同步调用，
不创建试探纹理，不产生资源身份。返回值可独立保存，重建设备后需重新查询。

```cpp
struct texture_format_caps {
  texture_usage usage{};
  bool filterable{}, comparison{}, blendable{};
  std::uint32_t sample_counts{};
  bool supports_samples(std::uint32_t count) const noexcept;
};

// device
[[nodiscard]] caors::result<texture_format_caps> query_format(texture_format) const noexcept;
[[nodiscard]] caors::result<void> check_texture(texture_desc) const noexcept;
```

`usage` 汇总逐项可用的采样、附件和双向复制用途。过滤指线性过滤，比较指深度比较采样，
混合要求可作颜色附件。采样数按实际个数询问，内部按支持的采样数值按位或存储，
仅当参数为非零的二次幂且对应位存在时返回真。阶段 1 仅可渲染格式对 1 返回真。
`depth32_float` 在阶段 1 仍只作附件，比较采样随阶段 2 的绑定与反射一起启用。
窗口呈现继续使用 `query_surface`。

例如，离屏效果需要可混合且能线性采样的颜色纹理。先按格式筛选，再检查组合。

```cpp
const auto caps = device.query_format(gpu::texture_format::rgba16_float);
if (!caps)
  return report(caps.error());
if (!caps->filterable || !caps->blendable || !caps->supports_samples(1))
  return choose_fallback();
gpu::texture_desc image{width, height, 1, 1, gpu::texture_format::rgba16_float,
                        gpu::texture_usage::sampled | gpu::texture_usage::render_attachment};
if (auto check = device.check_texture(image); !check)
  return report(check.error());
auto pending = device.request_texture(image);
```

- 已知但完全不可用的格式返回空能力。非法枚举、`none`、零尺寸、空用途或非法 mip 范围
  返回 `invalid_argument`。合法描述超出设备限制或用途组合不支持时返回 `unsupported`。
  关闭中的设备返回 `cancelled`，设备丢失保留原错误。保持已有创建请求的错误兼容性，
  先用回归测试锁定现有错误分类，若有变化则记录迁移影响。
- 将[公共创建检查](../../../src/gpu/core/device.cpp)和
  [Vulkan 组合查询](../../../src/gpu/backends/vulkan/resources.cpp)拆成可复用的检查步骤。
  WebGPU 依据设备实际启用的能力和 Granit 支持范围判断。两端创建时仍执行相同检查。
  检查通过不预留预算，也不保证后续分配或异步操作成功。

## 图形管线光栅状态

```cpp
enum class cull_mode : std::uint8_t { none, front, back };
enum class front_face : std::uint8_t { counter_clockwise, clockwise };
struct depth_bias {
  std::int32_t constant{};
  float slope_scale{}, clamp{};
  friend bool operator==(depth_bias, depth_bias) noexcept = default;
};
struct raster_state {
  cull_mode cull{};
  front_face front{};
  depth_bias bias{};
  friend bool operator==(raster_state, raster_state) noexcept = default;
};
```

在 `graphics_pipeline_desc` 尾部追加 `raster_state raster{}`，保持旧聚合初始化的字段顺序。
默认双面、逆时针正面、零偏移。公共结构尺寸改变时，宿主和插件须一起重新编译。
以下为已设置布局与着色器入口的阴影深度管线追加状态。

```cpp
pipeline.color = gpu::texture_format::none;
pipeline.depth = {gpu::compare_mode::less, true};
pipeline.raster.cull = gpu::cull_mode::back;
pipeline.raster.front = mirrored ? gpu::front_face::clockwise : gpu::front_face::counter_clockwise;
pipeline.raster.bias = {1, 1.5f, 0.0f};
auto pending = device.request_graphics_pipeline(pipeline);
```

- 绕序按投影后从画面正面观察的方向定义。Vulkan 已使用负高度视口，核对同组顶点在
  两端的可见性，避免额外翻转。镜像变换由调用方显式切换绕序。GPU 层不读取场景变换。
- 偏移作用于光栅化深度，常量以深度格式相关单位计，斜率系数随深度梯度生效。
  零钳制表示不限制。与标准阴影的接收端采样偏移独立，不自动叠加或替换。
- 无深度比较时设置非零偏移、非法枚举或非有限浮点返回 `invalid_argument`。
  Vulkan 仅在设备启用相应能力后允许非零钳制，能力缺失返回 `unsupported`。
  WebGPU 同样按可用能力处理。禁止静默忽略请求。
- 请求按值保存状态。同步更新管线哈希、相等比较、预热与实际创建路径。
  正负浮点零应有相同身份。仅状态不同的请求不得错误共用管线。

## 评审后的实施顺序

先固化旧调用、错误分类和默认像素。GPU-Q 按限制协商、格式筛选、组合预检推进。
GPU-R 按公共检查、缓存身份、两端原生映射推进。两路共用 GPU-T 的
[阶段验收](../../plans/reusable-rendering.md#阶段-1--设备能力与光栅状态)。
补测钳制可用与不可用、正负零、关闭后查询和重建后能力变化。
