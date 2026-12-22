// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include "../../shared/vector_checks.h"
#include <algorithm>
#include <caors/containers/map.h>
#include <caors/containers/vector.h>
#include <cmath>
#include <granit/standard/text/text.h>

namespace granit::rendering {
namespace {
using enum text_issue;
auto reject(text_issue reason, glyph_key key = {}) {
  return caors::unexpected{text_error{reason, key}};
}
struct slot {
  std::uint32_t width, height;
  std::int32_t left, top;
  std::size_t page{};
  std::uint32_t x{}, y{};
};
struct storage {
  gpu::texture image;
  gpu::texture_view view;
};
struct shelf {
  std::uint32_t x{}, y{}, row{};
  bool place(atlas_desc desc, slot& glyph) {
    auto start = x, line = y, h = row;
    if (glyph.width + 2 > desc.width - start) {
      start = 0;
      line += h;
      h = 0;
    }
    if (glyph.height + 2 > desc.height - line)
      return false;
    glyph.x = start + 1;
    glyph.y = line + 1;
    x = start + glyph.width + 2;
    y = line;
    row = std::max(h, glyph.height + 2);
    return true;
  }
};
struct page {
  shelf placement;
  std::shared_ptr<storage> gpu_page = std::make_shared<storage>();
  caors::vector<std::byte> pixels;
};
using table = caors::map<glyph_key, slot>;
bool valid(const glyph_bitmap& b) {
  if (!b.key.font_key || bool(b.width) != bool(b.height))
    return false;
  if (!b.width)
    return b.coverage.empty();
  auto stride = b.row_bytes ? b.row_bytes : b.width;
  return stride >= b.width && b.coverage.size() >= b.width &&
         b.height - 1 <= (b.coverage.size() - b.width) / stride;
}
}
struct text_atlas::state {
  atlas_desc desc;
  gpu::queue queue;
  gpu::sampler sampler;
  bool busy{};
  table glyphs;
  caors::vector<std::shared_ptr<page>> pages;
};
struct glyph_upload::state {
  std::shared_ptr<text_atlas::state> atlas;
  table added;
  caors::vector<std::shared_ptr<page>> pages;
  std::optional<gpu::sampler_request> sampling;
  std::optional<gpu::texture_request> image;
  std::optional<gpu::texture_view_request> view;
  std::optional<gpu::submission> transfer;
  std::size_t current{};
  ~state() {
    if (atlas)
      atlas->busy = false;
  }
  text_result<void> insert(const glyph_bitmap& b) {
    if (!valid(b))
      return reject(invalid_parameter, b.key);
    auto desc = atlas->desc;
    if (b.width > desc.width - 2 || b.height > desc.height - 2)
      return reject(budget, b.key);
    auto existing = atlas->glyphs.find(b.key);
    auto [it, fresh] =
        existing == atlas->glyphs.end()
            ? added.try_emplace(b.key, slot{b.width, b.height, b.bearing_x, b.bearing_y})
            : std::pair{existing, false};
    auto& g = it->second;
    if (!fresh && (g.width != b.width || g.height != b.height || g.left != b.bearing_x ||
                   g.top != b.bearing_y))
      return reject(conflict, b.key);
    if (!g.width)
      return {};
    if (fresh) {
      // 仅复制本批实际更改的宿主页面。旧位置与四周透明边界始终保留。
      for (; g.page < pages.size(); ++g.page) {
        auto& p = pages[g.page];
        auto layout = p->placement;
        if (!layout.place(desc, g))
          continue;
        if (g.page < atlas->pages.size() && p == atlas->pages[g.page])
          p = std::make_shared<page>(*p);
        p->placement = layout;
        break;
      }
      if (g.page == pages.size()) {
        if (g.page >= desc.max_pages)
          return reject(budget, b.key);
        auto p = std::make_shared<page>();
        p->pixels.resize(desc.width * desc.height);
        p->placement.place(desc, g);
        pages.push_back(std::move(p));
      }
    }
    auto& pixels = pages[g.page]->pixels;
    for (unsigned y = 0; y < g.height; ++y) {
      auto src = b.coverage.subspan(y * (b.row_bytes ? b.row_bytes : b.width), b.width);
      auto dst = std::span(pixels).subspan((g.y + y) * desc.width + g.x, g.width);
      if (fresh)
        std::ranges::copy(src, dst.begin());
      else if (!std::ranges::equal(src, dst))
        return reject(conflict, b.key);
    }
    return {};
  }
};
glyph_upload::glyph_upload(std::unique_ptr<state> s) : state_(std::move(s)) {}
glyph_upload::glyph_upload(glyph_upload&&) noexcept = default;
glyph_upload& glyph_upload::operator=(glyph_upload&&) noexcept = default;
glyph_upload::~glyph_upload() = default;
text_result<text_atlas> text_atlas::create(const gpu::device& d, atlas_desc desc) {
  if (desc.width < 3 || desc.height < 3 || !desc.max_pages ||
      std::uint64_t(desc.width) * desc.height > (4ull << 20))
    return reject(invalid_parameter);
  if (d.default_queue().check(d, gpu::queue_operation::graphics).failed())
    return reject(device_mismatch);
  auto s = std::make_shared<state>();
  s->desc = desc;
  s->queue = d.default_queue();
  return text_atlas(std::move(s));
}
text_result<glyph_upload> text_atlas::upload(const gpu::device& d,
                                             std::span<const glyph_bitmap> bitmaps) {
  if (!state_)
    return reject(stale);
  if (state_->queue.check(d, gpu::queue_operation::graphics).failed())
    return reject(device_mismatch);
  if (state_->busy)
    return reject(busy);
  auto job = std::make_unique<glyph_upload::state>();
  job->atlas = state_;
  state_->busy = true;
  job->pages = state_->pages;
  for (auto& b : bitmaps) {
    auto r = job->insert(b);
    if (r.failed())
      return caors::unexpected{r.error()};
  }
  if (!job->pages.empty() && state_->sampler.empty())
    job->sampling = d.request_sampler({gpu::filter_mode::linear, gpu::filter_mode::linear});
  return glyph_upload(std::move(job));
}
std::optional<text_result<void>> glyph_upload::try_take(const gpu::device& d) {
  auto fail = [&](text_issue reason) -> text_result<void> {
    state_.reset();
    return reject(reason);
  };
  if (!state_)
    return fail(stale);
  auto& s = *state_;
  auto& a = *s.atlas;
  // 提交失败可能同时使队列不可用，优先报告已知的传输终态。
  if (s.transfer) {
    auto done = s.transfer->status();
    if (done && done->failed())
      return fail(upload_failed);
    if (done) {
      s.transfer.reset();
      ++s.current;
    }
  }
  if (a.queue.check(d, gpu::queue_operation::graphics).failed())
    return fail(device_mismatch);
  if (s.transfer)
    return std::nullopt;
  if (s.sampling) {
    auto ready = s.sampling->try_take();
    if (!ready)
      return std::nullopt;
    if (ready->failed())
      return fail(allocation_failed);
    a.sampler = std::move(*ready).value();
    s.sampling.reset();
  }
  auto w = a.desc.width, h = a.desc.height;
  while (s.current < s.pages.size()) {
    auto i = s.current;
    if (i < a.pages.size() && s.pages[i] == a.pages[i]) {
      ++s.current;
      continue;
    }
    auto& p = *s.pages[i];
    auto& target = *p.gpu_page;
    if (target.image.empty()) {
      if (!s.image)
        s.image = d.request_texture({w, h, 1, 1, gpu::texture_format::rgba8_unorm,
                                     gpu::texture_usage::sampled | gpu::texture_usage::copy_dst});
      auto ready = s.image->try_take();
      if (!ready)
        return std::nullopt;
      if (ready->failed())
        return fail(allocation_failed);
      target.image = std::move(*ready).value();
      s.image.reset();
      s.view = d.request_texture_view(target.image.ref(), {0, 1, 0, 1});
    }
    if (s.view) {
      auto ready = s.view->try_take();
      if (!ready)
        return std::nullopt;
      if (ready->failed())
        return fail(allocation_failed);
      target.view = std::move(*ready).value();
      s.view.reset();
    }
    auto batch = d.create_upload_batch();
    if (batch.failed())
      return fail(upload_failed);
    // 整页初始化包括透明边界，已有字形的每个采样像素保持不变。
    caors::vector<std::byte> rgba(p.pixels.size() * 4, std::byte{255});
    for (std::size_t j = 0; j < p.pixels.size(); ++j)
      rgba[j * 4 + 3] = p.pixels[j];
    if (batch.value().upload_texture(target.image.ref(), {0, 0, 0, 0, w, h}, {}, rgba).failed())
      return fail(upload_failed);
    auto cmd = std::move(batch).value().finish();
    if (cmd.failed())
      return fail(upload_failed);
    auto sent = a.queue.submit(cmd.value());
    if (sent.status == gpu::submit_status::rejected_reusable &&
        sent.issue == gpu::submit_issue::capacity)
      return std::nullopt;
    if (sent.status != gpu::submit_status::accepted)
      return fail(upload_failed);
    s.transfer = sent.observer;
    return std::nullopt;
  }
  a.pages = std::move(s.pages);
  a.glyphs.merge(s.added);
  state_.reset();
  return text_result<void>{};
}
text_result<void> text_atlas::append_to(canvas_list& list, std::span<const positioned_glyph> glyphs,
                                        std::optional<canvas_rect> clip) const {
  if (!state_)
    return reject(stale);
  if (clip && (!std::isfinite(clip->x) || !std::isfinite(clip->y) || !std::isfinite(clip->width) ||
               !std::isfinite(clip->height) || clip->width < 0 || clip->height < 0))
    return reject(invalid_parameter);
  auto& a = *state_;
  struct quad {
    canvas_vertex vertices[4];
    canvas_state style;
  };
  caors::vector<quad> quads;
  auto available =
      std::min((UINT32_MAX - list.vertices_.size()) / 4, (UINT32_MAX - list.indices_.size()) / 6);
  for (auto& item : glyphs) {
    auto [key, baseline, color, density] = item;
    if (!key.font_key || !std::isfinite(density) || density <= 0 || !std::isfinite(baseline[0]) ||
        !std::isfinite(baseline[1]) || color[3] > 1 || !detail::finite_components(color, 0.f))
      return reject(invalid_parameter, key);
    auto it = a.glyphs.find(key);
    if (it == a.glyphs.end())
      return reject(missing, key);
    auto& g = it->second;
    if (!g.width || (clip && (!clip->width || !clip->height)))
      continue;
    if (quads.size() >= available)
      return reject(budget, key);
    float x = baseline[0] + float(g.left) / density, y = baseline[1] - float(g.top) / density;
    float r = x + g.width / density, b = y + g.height / density;
    if (!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(r) || !std::isfinite(b))
      return reject(invalid_parameter, key);
    float w = float(a.desc.width), h = float(a.desc.height);
    auto u = g.x / w, v = g.y / h, u1 = (g.x + g.width) / w, v1 = (g.y + g.height) / h;
    auto view = a.pages[g.page]->gpu_page->view.ref();
    quads.push_back({{{{x, y}, {u, v}, color},
                      {{r, y}, {u1, v}, color},
                      {{r, b}, {u1, v1}, color},
                      {{x, b}, {u, v1}, color}},
                     {view, a.sampler.ref(), clip}});
  }
  constexpr std::uint32_t indices[] = {0, 1, 2, 0, 2, 3};
  for (auto& q : quads)
    if (list.append(q.vertices, indices, q.style).failed())
      return reject(invalid_parameter);
  return {};
}
} // namespace granit::rendering
