// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include <caors/containers/vector.h>
#include <caors/math/matrix.h>
#include <granit/standard/canvas/canvas.h>
#include <variant>

namespace granit::rendering {
struct debug_point {
  caors::vec2 position{};
  caors::vec4 color{1, 1, 1, 1};
};
struct screen_line {
  debug_point from, to;
  float width = 1;
};
struct screen_triangle {
  debug_point a, b, c;
};
using screen_primitive = std::variant<screen_line, screen_triangle>;
/** 世界位置使用宿主场景单位，线宽以物理像素计。 */
struct world_point {
  caors::vec3 position{};
  caors::vec4 color{1, 1, 1, 1};
};
enum class debug_visibility { depth_test, always };
struct world_line {
  world_point from, to;
  float width = 1;
  debug_visibility mode = debug_visibility::depth_test;
};
struct world_triangle {
  world_point a, b, c;
  debug_visibility mode = debug_visibility::depth_test;
};
using world_primitive = std::variant<world_line, world_triangle>;
enum class debug_issue { invalid_parameter, capacity };
template <class T> using debug_result = caors::result<T, debug_issue>;
/** 宿主逐帧构建，外部同步。容量按图元数计，跨帧显示由宿主重发。 */
class debug_list {
  friend class debug_request;
  caors::vector<world_primitive> world_;
  std::size_t capacity_;
  caors::vector<screen_primitive> screen_;

public:
  explicit debug_list(std::size_t capacity) : capacity_(capacity) {}
  /** 按顺序复制整批。失败不修改已接纳的图元。 */
  [[nodiscard]] debug_result<void> append(std::span<const screen_primitive>);
  /** 世界和屏幕图元共用容量，分别保持追加顺序。 */
  [[nodiscard]] debug_result<void> append(std::span<const world_primitive>);
  /** 将逻辑坐标中的图元追加到 Canvas。零长度线段不生成几何，不消耗列表。 */
  [[nodiscard]] debug_result<void> append_screen_to(canvas_list&,
                                                    std::optional<canvas_rect> clip = {}) const;
  [[nodiscard]] std::size_t size() const noexcept { return screen_.size() + world_.size(); }
  void clear() noexcept {
    screen_.clear();
    world_.clear();
  }
};
class debug_pass;
/** 单个视图的不可变绘制数据，副本共享资源。 */
class debug_layer {
  friend class debug_request;
  friend class debug_pass;
  struct data;
  std::shared_ptr<const data> data_;
  explicit debug_layer(std::shared_ptr<const data> data) : data_(std::move(data)) {}

public:
  /** 两个附件必须与准备尺寸匹配。线性颜色叠加后可继续接 Canvas。 */
  [[nodiscard]] debug_pass over(key<render_graph::version> color,
                                key<render_graph::version> depth) const;
};
class debug_pass {
  friend class debug_layer;
  using slot = key<render_graph::version>;
  debug_layer layer_;
  slot input_, z_, output_, depth_;
  debug_pass(debug_layer layer, slot c, slot z)
      : layer_(std::move(layer)), input_(std::move(c)), z_(std::move(z)) {}

public:
  [[nodiscard]] slot color() const noexcept { return output_; }
  [[nodiscard]] slot depth() const noexcept { return depth_; }
  [[nodiscard]] readiness prepare(const feature_input&) const noexcept;
  [[nodiscard]] bool build(const feature_input&, blackboard&, render_graph::builder&) const;
};
/** 在设备线程创建和推进。放弃请求不撤销已接纳的传输。 */
class debug_request {
  gpu::upload_policy uploads_{gpu::upload_policy::completed};
  struct state;
  std::unique_ptr<state> state_;
  explicit debug_request(std::unique_ptr<state>);

public:
  /** 在首次推进前选择内部上传交付时机。提前消费仅限默认队列，见 gpu::queued。 */
  void set_upload_policy(gpu::upload_policy policy) noexcept { uploads_ = policy; }
  debug_request(debug_request&&) noexcept;
  debug_request& operator=(debug_request&&) noexcept;
  ~debug_request();
  /** 同步复制世界图元。零到一正向深度，预算仅计算展开后的顶点字节。 */
  [[nodiscard]] static material_result<debug_request>
  begin(const gpu::device&, gpu::shader_library, const debug_list&,
        const caors::math::mat4_t<float>& view_projection, gpu::pixel_extent, gpu::texture_format,
        std::size_t budget = SIZE_MAX);
  /** 空表示等待，终态仅可消费一次。 */
  [[nodiscard]] std::optional<material_result<debug_layer>> try_take(const gpu::device&);
};
} // namespace granit::rendering
