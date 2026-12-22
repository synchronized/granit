<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Granit contributors -->

# 纹理视图、采样与反射

[阶段 2](../../plans/reusable-rendering.md)候选设计，尚未接入运行库。
现有接口见[资源描述](../../../include/granit/gpu/device.h)和
[着色器绑定](../../../include/granit/gpu/shader/binding.h)。

## 先区分存储和视图

仍使用二维分层存储。在 `texture_desc` 末尾增加 `bool cube_compatible{}`。
只有明确请求后才要求方形、至少六层和后端立方体存储能力。
Vulkan 的组合预检与实际创建都须使用相同的 Cube 兼容标志。
普通六层数组仍可为非方形。尺寸、物理层数和 mip 上限沿用阶段 1 的设备检查。

在 `texture_view_desc` 末尾增加可选的 `dimension`。省略时先展开剩余范围，
单层取 `d2`，多层取 `d2_array`，保持既有调用语义。保存视图时记录解析后的维度。
不按层数自动推断 Cube。以下三个视图可以来自同一个纹理。

```cpp
gpu::texture_desc desc{512, 512, 6, 1, gpu::texture_format::rgba8_unorm,
                       gpu::texture_usage::render_attachment | gpu::texture_usage::sampled};
desc.cube_compatible = true;
// image 是 request_texture(desc) 成功后取得的所有者。
auto face = device.request_texture_view(image.ref(), {0, 1, 2, 1});
auto slice = device.request_texture_view(image.ref(), {0, 1, 2, 1, gpu::view_dimension::d2_array});
auto sky = device.request_texture_view(image.ref(), {0, 1, 0, 6, gpu::view_dimension::cube});
```

- `d2` 只允许一层，`d2_array` 至少一层。Cube 要求兼容存储并恰好连续六层，
  从所选起点依次对应 +X、−X、+Y、−Y、+Z、−Z。暂不接入 Cube Array。
- 渲染附件继续要求单层单级的 `d2` 视图。按面写入后再采样完整 Cube。
  采样数组属于单个绑定，与描述符数组分开校验。
- 允许 `depth32_float` 声明采样以及附件与采样组合。阶段 2 首先覆盖二维深度比较，
  不隐含支持深度复制、普通浮点读取、深度 Cube 或多重采样。
  `query_format` 的比较能力和 `check_texture` 必须与实际可绑定路径一致。

## 统一绑定契约

建议将 `binding_kind::texture_2d` 改为 `binding_kind::texture`，保留独立的 `sampler`。
在 GPU 着色器公共头定义一个共享的值描述，供 `shader_binding`、`binding_layout` 和
Shader Tools 的 `resource_layout` 使用。缓冲区仍走现有范围与对齐规则。

候选公共类型如下，在三个描述尾部追加同一类型的 `sampling` 字段。
视图创建允许省略维度，着色器绑定始终持有明确维度。

```cpp
enum class view_dimension : std::uint8_t { d2, d2_array, cube };
enum class texture_sample_type : std::uint8_t { filterable_float, depth };
enum class sampler_kind : std::uint8_t { ordinary, comparison };

struct sampling_layout {
  view_dimension dimension{};
  texture_sample_type sample_type{};
  sampler_kind sampler{};
  friend bool operator==(sampling_layout, sampling_layout) noexcept = default;
};
```

| 绑定 | 有效描述 | 通过条件 |
|---|---|---|
| 纹理 | 视图维度、采样类型 | 颜色为可过滤浮点，维度与视图严格匹配。深度比较要求二维深度视图 |
| 采样器 | 普通或比较 | 普通要求比较禁用，比较要求启用，沿用 `sampler_desc.compare` |
| 缓冲区 | 无采样字段 | 拒绝附带非默认采样描述 |

默认值表达普通 2D 颜色和普通采样器。非相关字段必须为默认值，避免同一绑定有多种身份。
布局创建、跨阶段合并、材质映射、缓存哈希和相等比较共享判断。采样器比较函数属于
采样器实例，无需写入着色器接口。保留按组和绑定号定位资源的方式。

该命名调整会影响显式枚举调用和公共结构尺寸。实施时一次迁移运行库、宿主工具、
标准效果、测试与示例，给出旧写法和新写法对照。仅使用归档的消费者不应被迫重编译旧着色器。

## Slang 与双目标核对

以下是[工具链探针](../../records/slang.md#阶段-2-纹理采样探针)的片元输入。

```cpp
[[vk::binding(0, 0)]] Texture2DArray<float4> layers;
[[vk::binding(1, 0)]] TextureCube<float4> sky;
[[vk::binding(2, 0)]] DepthTexture2D shadow;
[[vk::binding(3, 0)]] SamplerState linearSampler;
[[vk::binding(4, 0)]] SamplerComparisonState cmp;

float4 main() : SV_Target0 {
  return layers.SampleLevel(linearSampler, float3(0.5, 0.5, 1), 0)
       + sky.SampleLevel(linearSampler, float3(1, 0, 0), 0)
       + shadow.SampleCmpLevelZero(cmp, float2(0.5, 0.5), 0.6);
}
```

1. 从实际入口提取维度和数组标志。比较采样需要把比较操作追溯到对应纹理和采样器的
   组与绑定号，不能从 `OpTypeSampler` 或单个 Depth 操作数推断。优先核对现有反射库
   可提供的使用关系。无法证明的间接访问、同一采样器混用和不支持的维度须给出诊断。
2. 原生 SPIR-V 与 WGSL 分别验证。Tint 回译用于比对，保留原始 WGSL 的深度与比较声明
   作为证据。仅 WGSL 交付也要独立检查，禁止要求消费者同时打包另一端。
   Vulkan 的模块校验和工具端复用同一绑定判定，运行库不链接 Slang 或 Tint。
3. 为新增采样信息预留 GRSH 新版本，保持 v2、v3 旧编号、默认语义和字节基准。
   只有用到扩展字段的阶段升级。先检查 GRSL 目录能否沿用，验证新旧阶段混装、
   单目标加载、未知编码拒绝和接口摘要变化。禁止忽略未知字段后按 2D 绑定。

## 录制和提交

[录制器](../../../src/gpu/command/recording.cpp)须同时检查颜色和深度附件。
对同一存储，只有层区间和 mip 区间都相交才产生采样与写入冲突。
提交检查逐层遍历所选 mip，不能把部分 mip 的多层视图合成单个连续区间。
任何一面未初始化都应拒绝读取，补写后允许重试。Vulkan 屏障按实际层、级和颜色或深度
方面覆盖，避免重复转换交叠区域。继续通过视图保活父纹理，直至命令安全退休。

## 实施出口

先用单层数组、非方形数组、六面 Cube 和非法范围验证两端视图创建。再覆盖上面的混合入口、
双目标反射、材质绑定以及篡改归档的拒绝路径。最终以同一独立消费者在 Vulkan 和 Chrome
验证数组层、六个轴向及偏离中心方向、遮挡与未遮挡像素。交叉检查同层异级、
异层同级、缺一面、跨设备、释放后提交和重建设备后的旧绑定。
