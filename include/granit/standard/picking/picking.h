// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include <granit/rendering/draw.h>

namespace granit::rendering {
/** 左上原点的物理像素，右边界和下边界不包含在内。 */
struct pick_point {
  std::uint32_t x{}, y{};
};
enum class pick_issue {
  invalid_parameter,
  device_mismatch,
  incompatible,
  allocation_failed,
  upload_failed,
  execution_failed,
  readback_failed,
  invalid_id,
  stale_object,
  consumed
};
template <class T> using pick_result = caors::result<T, pick_issue>;
/** 单个视图的一次异步拾取。设备线程串行使用。销毁放弃结果，在途提交仍需推进。 */
class pick_request {
  gpu::upload_policy uploads_{gpu::upload_policy::completed};
  struct state;
  std::unique_ptr<state> state_;
  explicit pick_request(std::unique_ptr<state>);

public:
  /** 在首次推进前选择内部上传交付时机。提前消费仅限默认队列，见 gpu::queued。 */
  void set_upload_policy(gpu::upload_policy policy) noexcept { uploads_ = policy; }
  pick_request(pick_request&&) noexcept;
  pick_request& operator=(pick_request&&) noexcept;
  ~pick_request();
  /** 复制投影和身份，保活几何和遮罩材质。宿主保持网格和纹理内容稳定至完成。
   * 跳过透明混合，标准贴图遮罩按 UV0 裁剪。投影、列表和尺寸须来自同一视图。 */
  [[nodiscard]] static pick_result<pick_request>
  begin(const gpu::device&, gpu::shader_library, const draw_list&,
        const caors::math::mat4_t<float>& view_projection, gpu::pixel_extent, pick_point);
  /** 在可安全读取场景时轮询。外层空表示等待，成功值为空表示背景。命中对象失效返回
   * stale_object。消费一次后返回 consumed，不推进实例。 */
  [[nodiscard]] std::optional<pick_result<std::optional<object_id>>> try_take(const gpu::device&,
                                                                              const scene&);
};
} // namespace granit::rendering
