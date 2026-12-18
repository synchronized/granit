// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include <compare>
#include <granit/standard/canvas/canvas.h>

namespace granit::rendering {
/** font_key 由宿主提供且非零。字形编号可以为零。同键内容不可修改。 */
struct glyph_key {
  std::uint64_t font_key{};
  std::uint32_t glyph_id{};
  friend auto operator<=>(glyph_key, glyph_key) = default;
};
/** 单通道 8 位覆盖率。行距为零表示紧密排列，空白字形宽高均为零。 */
struct glyph_bitmap {
  glyph_key key;
  std::uint32_t width{}, height{};
  std::int32_t bearing_x{}, bearing_y{};
  std::size_t row_bytes{};
  std::span<const std::byte> coverage{};
};
/** 基线为 Canvas 逻辑坐标，density 是每逻辑单位的位图像素数。 */
struct positioned_glyph {
  glyph_key key;
  caors::vec2 baseline{};
  caors::vec4 color{1, 1, 1, 1};
  float density = 1;
};
struct atlas_desc {
  std::uint32_t width = 512, height = 512, max_pages = 8;
};
enum class text_issue {
  invalid_parameter,
  conflict,
  missing,
  budget,
  busy,
  device_mismatch,
  allocation_failed,
  upload_failed,
  stale
};
struct text_error {
  text_issue reason;
  glyph_key key{};
};
template <class T> using text_result = caors::result<T, text_error>;
class glyph_upload;
/** 设备线程使用。副本共享图集及上传状态，已发布位置不重排或驱逐。 */
class text_atlas {
  friend class glyph_upload;
  struct state;
  std::shared_ptr<state> state_;
  explicit text_atlas(std::shared_ptr<state> s) : state_(std::move(s)) {}

public:
  /** 页面边长至少 3，单页展开后须能放入一个上传批次。 */
  [[nodiscard]] static text_result<text_atlas> create(const gpu::device&, atlas_desc = {});
  /** 返回前复制有效像素。一次只允许一个请求，失败保留已发布内容。 */
  [[nodiscard]] text_result<glyph_upload> upload(const gpu::device&, std::span<const glyph_bitmap>);
  /** 依次追加已排版字形。缺字整批拒绝，返回首个缺失键。图集须保活至 Canvas 请求就绪。 */
  [[nodiscard]] text_result<void> append_to(canvas_list&, std::span<const positioned_glyph>,
                                            std::optional<canvas_rect> clip = {}) const;
};
/** 设备线程轮询，析构放弃发布，已提交的传输仍由设备排空。 */
class glyph_upload {
  friend class text_atlas;
  struct state;
  std::unique_ptr<state> state_;
  explicit glyph_upload(std::unique_ptr<state>);

public:
  glyph_upload(glyph_upload&&) noexcept;
  glyph_upload& operator=(glyph_upload&&) noexcept;
  ~glyph_upload();
  /** 空表示等待。首次成功后整批可见，重复消费返回 stale。 */
  [[nodiscard]] std::optional<text_result<void>> try_take(const gpu::device&);
};
} // namespace granit::rendering
