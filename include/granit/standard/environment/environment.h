// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include <array>
#include <caors/containers/vector.h>
#include <granit/standard/lighting/lighting.h>

namespace granit::rendering {
enum class environment_issue {
  invalid_shape,
  invalid_radiance,
  invalid_asset,
  allocation_failed,
  device,
  upload
};
template <class T> using environment_result = caors::result<T, environment_issue>;
/** 与设备无关的只读离线制品。副本共享自有字节。 */
class environment_asset {
  friend class environment_request;
  std::shared_ptr<const caors::vector<std::byte>> bytes_;
  explicit environment_asset(std::shared_ptr<const caors::vector<std::byte>> bytes)
      : bytes_(std::move(bytes)) {}

public:
  /** 离线同步计算。输入为六个紧密排列的线性 sRGB 正方形，顺序为 ±X、±Y、±Z。
   * 边长为 2–1024 的二次幂，采样数为 16–4096。拒绝全黑、负值和非有限值。 */
  [[nodiscard]] static environment_result<environment_asset>
  bake(std::uint32_t edge, std::span<const caors::vec3> faces, std::uint32_t samples = 128);
  /** 校验布局版本和长度。输入仅在本次调用中借用。 */
  [[nodiscard]] static environment_result<environment_asset> load(std::span<const std::byte>);
  /** 借用至最后一份副本释放。 */
  [[nodiscard]] std::span<const std::byte> bytes() const noexcept {
    return bytes_ ? std::span<const std::byte>(*bytes_) : std::span<const std::byte>{};
  }
};
/** 共享已完成上传的设备贴图，不能跨设备使用。 */
class environment_map {
  friend class environment_request;
  friend class forward_renderer;
  friend class opaque_request;
  friend class forward_opaque;
  struct storage {
    gpu::texture_view view;
    std::uint32_t edge;
    bool uniform;
    gpu::sampler sampler;
    bool linear;
    std::array<caors::vec3, 6> axes;
    std::array<gpu::texture_view, 2> cubes{};
    bool cube_requested{};
  };
  std::shared_ptr<const storage> data_;
  explicit environment_map(storage data) : data_(std::make_shared<storage>(std::move(data))) {}
};
/** 完整预过滤环境或六方向近似。 */
enum class environment_sampling { prefiltered, ambient_cube };
/** 各朝向平均照度乘艺术倍率，角度为绕 +Y 轴的弧度。 */
struct environment_light {
  environment_map map;
  float lux{1}, multiplier{1}, rotation_radians{};
  /** 以六个轴向的漫反射颜色近似间接光，镜面细节会变柔。天空仍按原图采样。 */
  environment_sampling sampling{environment_sampling::prefiltered};
};
/** 设备线程串行推进。请求保活制品至上传，销毁只撤回等待。 */
class environment_request {
  std::optional<caors::result<environment_map, environment_issue>> advance_async();
  friend struct gpu::detail::compound_async;
  void watch(gpu::detail::notification&, bool) noexcept;
  struct state;
  std::unique_ptr<state> data_;
  environment_result<bool> advance(const gpu::device&);

public:
  /** 选择额外上传预过滤镜面和漫反射立方体。仅线性图集可用，保留天空与旧程序所需图集。 */
  struct options {
    bool cube_ibl{};
  };
  environment_request(const gpu::device&, environment_asset, options = {false});
  environment_request(environment_request&&) noexcept;
  environment_request& operator=(environment_request&&) noexcept;
  ~environment_request();
  /** 返回空表示等待，终态只能取一次。 */
  [[nodiscard]] std::optional<environment_result<environment_map>> try_take(const gpu::device&);
};
} // namespace granit::rendering
