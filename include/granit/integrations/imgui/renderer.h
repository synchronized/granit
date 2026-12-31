// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once

#include <algorithm>
#include <array>
#include <caors/containers/map.h>
#include <caors/containers/set.h>
#include <caors/containers/vector.h>
#include <caors/core/byte_buffer.h>
#include <cmath>
#include <cstring>
#include <functional>
#include <granit/standard/canvas/canvas.h>
#include <imgui.h>
#include <limits>
#include <type_traits>

namespace granit::integration::imgui {
enum class issue {
  invalid_data,
  unsupported_callback,
  missing_image,
  texture_conflict,
  busy,
  stale,
  device_mismatch,
  allocation_failed,
  upload_failed,
  canvas_failed
};
template <class T> using result = caors::result<T, issue>;

/** 业务图片借用至 advance 完成，适配器不接管所有权。 */
struct image_binding {
  gpu::texture_view_ref view;
  gpu::sampler_ref sampler;
};
using image_resolver = std::function<std::optional<image_binding>(ImTextureID)>;

/** 仅控制 Canvas 几何上传。图集仍等上传成功后再发布。 */
struct renderer_options {
  gpu::upload_policy uploads{gpu::upload_policy::completed};
};

/** 每个设备与宿主纹理集合使用一个实例。串行交接，不允许并发或回调重入。
 * 宿主管理 Context 和后端标志。下一帧前完成 publish 或 cancel。
 * 关闭前先在 UI 线程 detach，随后在设备线程析构。
 */
class renderer {
  using key = std::uintptr_t;
  struct image {
    int serial;
    ImTextureID id;
    int width, height;
    ImTextureFormat format;
    gpu::texture texture;
    gpu::texture_view view;
    image(const ImTextureData& t, ImTextureID token)
        : serial(t.UniqueID), id(token), width(t.Width), height(t.Height), format(t.Format) {}
    bool matches(const ImTextureData& t) const {
      return t.UniqueID == serial && t.TexID == id && width == t.Width && height == t.Height &&
             t.Format == format && !t.BackendUserData && !t.QueueUserData;
    }
  };
  using images = caors::map<key, std::shared_ptr<image>>;
  struct change {
    key identity;
    int serial;
    ImTextureStatus status;
    ImTextureID previous;
    caors::byte_buffer rgba;
  };
  struct draw {
    rendering::canvas_state state;
    key internal{};
    caors::vector<rendering::canvas_vertex> vertices;
    caors::vector<std::uint32_t> indices;
  };
  struct frame {
    rendering::canvas_viewport viewport;
    images next;
    caors::vector<change> changes;
    caors::vector<draw> draws;
    std::size_t cursor{};
    std::optional<gpu::sampler_request> sampling;
    std::optional<gpu::texture_request> texture;
    std::optional<gpu::texture_view_request> view;
    std::optional<gpu::submission> transfer;
    std::optional<rendering::canvas_request> canvas;
    std::optional<rendering::canvas_layer> layer;
    bool published{};
  };
  gpu::shader_library library_;
  gpu::texture_format format_;
  gpu::upload_policy uploads_;
  std::optional<gpu::queue> queue_;
  gpu::sampler sampler_;
  rendering::canvas_cache canvas_cache_;
  images images_;
  std::unique_ptr<frame> pending_;
  key sequence_{};
  bool detached_{};

  template <class T> static bool valid(const ImVector<T>& v) {
    return v.Size >= 0 && v.Size <= v.Capacity && (!v.Size || v.Data);
  }
  template <class T = ImTextureID> static T token(key value) {
    if constexpr (std::is_pointer_v<T>)
      return reinterpret_cast<T>(value);
    else
      return static_cast<T>(value);
  }
  static key identity(const ImTextureData* t) { return reinterpret_cast<key>(t); }
  static ImTextureData* find(const ImVector<ImTextureData*>* textures, key id) {
    if (!textures || !valid(*textures))
      return nullptr;
    ImTextureData* match = nullptr;
    for (auto* t : *textures) {
      if (identity(t) != id)
        continue;
      if (match)
        return nullptr;
      match = t;
    }
    return match;
  }
  static bool pixels_valid(const ImTextureData& t) {
    return t.Width > 0 && t.Height > 0 && t.Pixels &&
           ((t.Format == ImTextureFormat_RGBA32 && t.BytesPerPixel == 4) ||
            (t.Format == ImTextureFormat_Alpha8 && t.BytesPerPixel == 1)) &&
           std::uint64_t(t.Width) * t.Height <= SIZE_MAX / 4 &&
           t.Width <= (std::numeric_limits<int>::max)() / t.Height / t.BytesPerPixel;
  }
  result<void> snapshot(frame& f, const ImTextureData& t) {
    const auto id = identity(&t);
    auto old = images_.find(id);
    if (old != images_.end() && !old->second->matches(t))
      return caors::unexpected{issue::texture_conflict};
    if (t.Status == ImTextureStatus_OK || t.Status == ImTextureStatus_Destroyed) {
      if (old != images_.end() && t.Status != ImTextureStatus_OK)
        return caors::unexpected{issue::texture_conflict};
      return {};
    }
    if (t.BackendUserData || t.QueueUserData)
      return caors::unexpected{issue::texture_conflict};
    change c{id, t.UniqueID, t.Status, t.TexID, caors::byte_buffer{}};
    if (t.Status == ImTextureStatus_WantDestroy) {
      if (old == images_.end() && t.TexID != ImTextureID_Invalid)
        return caors::unexpected{issue::texture_conflict};
      f.next.erase(id);
    } else {
      if (!pixels_valid(t))
        return caors::unexpected{issue::invalid_data};
      auto next = t.TexID;
      if (t.Status == ImTextureStatus_WantCreate) {
        if (old != images_.end() || next != ImTextureID_Invalid)
          return caors::unexpected{issue::texture_conflict};
        do {
          next = token(++sequence_);
        } while (next == ImTextureID_Invalid);
      } else if (t.Status != ImTextureStatus_WantUpdates || old == images_.end()) {
        return caors::unexpected{issue::texture_conflict};
      }
      // 局部更新也生成完整的新版本，已发布的图层继续引用旧纹理。
      f.next[id] = std::make_shared<image>(t, next);
      const auto count = std::size_t(t.Width) * t.Height;
      auto bytes = reinterpret_cast<const std::byte*>(t.Pixels);
      if (!c.rgba.try_reserve(count * 4))
        return caors::unexpected{issue::allocation_failed};
      if (t.Format == ImTextureFormat_RGBA32)
        c.rgba.append({bytes, count * 4});
      else {
        // Alpha8 扩展为白色遮罩，整个快照写完才交给设备线程。
        c.rgba.resize_uninitialized(count * 4);
        auto* rgba = c.rgba.data();
        std::memset(rgba, 255, count * 4);
        for (std::size_t i = 0; i < count; ++i)
          rgba[i * 4 + 3] = bytes[i];
      }
    }
    f.changes.push_back(std::move(c));
    return {};
  }
  static float linear(ImU32 color, unsigned shift) {
    static const auto table = [] {
      std::array<float, 256> values{};
      for (unsigned i = 0; i < values.size(); ++i) {
        auto s = float(i) / 255.f;
        values[i] = s <= 0.04045f ? s / 12.92f : std::pow((s + 0.055f) / 1.055f, 2.4f);
      }
      return values;
    }();
    return table[(color >> shift) & 255u];
  }
  static result<void> copy_list(frame& f, const ImDrawList& list, const image_resolver& resolve,
                                ImDrawCallback reset, const caors::set<key>& seen) {
    auto& v = list.VtxBuffer;
    auto& i = list.IdxBuffer;
    if (!valid(v) || !valid(i) || !valid(list.CmdBuffer))
      return caors::unexpected{issue::invalid_data};
    caors::vector<std::uint32_t> local(v.Size, UINT32_MAX);
    for (const auto& cmd : list.CmdBuffer) {
      if (cmd.UserCallback) {
        if (cmd.UserCallback == reset ||
            cmd.UserCallback == reinterpret_cast<ImDrawCallback>(std::intptr_t{-8}))
          continue;
        return caors::unexpected{issue::unsupported_callback};
      }
      if (!cmd.ElemCount)
        continue;
      auto clip = cmd.ClipRect;
      const auto width = clip.z - clip.x, height = clip.w - clip.y;
      if (!std::isfinite(clip.x) || !std::isfinite(clip.y) || !std::isfinite(width) ||
          !std::isfinite(height) || cmd.ElemCount % 3 || cmd.IdxOffset > unsigned(i.Size) ||
          cmd.ElemCount > unsigned(i.Size) - cmd.IdxOffset || cmd.VtxOffset >= unsigned(v.Size))
        return caors::unexpected{issue::invalid_data};
      draw item;
      item.state.clip =
          rendering::canvas_rect{clip.x, clip.y, std::max(0.f, width), std::max(0.f, height)};
      const auto* indices = i.Data + cmd.IdxOffset;
      for (unsigned n = 0; n < cmd.ElemCount; ++n) {
        if (indices[n] >= unsigned(v.Size) - cmd.VtxOffset)
          return caors::unexpected{issue::invalid_data};
        auto index = cmd.VtxOffset + indices[n];
        auto& slot = local[index];
        if (slot == UINT32_MAX) {
          auto& vertex = v.Data[index];
          auto p = vertex.pos, uv = vertex.uv;
          if (!std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(uv.x) ||
              !std::isfinite(uv.y))
            return caors::unexpected{issue::invalid_data};
          auto color = vertex.col;
          slot = static_cast<std::uint32_t>(item.vertices.size());
          item.vertices.push_back(
              {{p.x, p.y},
               {uv.x, uv.y},
               {linear(color, IM_COL32_R_SHIFT), linear(color, IM_COL32_G_SHIFT),
                linear(color, IM_COL32_B_SHIFT),
                float((color >> IM_COL32_A_SHIFT) & 255u) / 255.f}});
        }
        item.indices.push_back(slot);
      }
      for (unsigned n = 0; n < cmd.ElemCount; ++n)
        local[cmd.VtxOffset + indices[n]] = UINT32_MAX;
      if (width <= 0 || height <= 0)
        continue;
      if (auto* t = cmd.TexRef._TexData) {
        item.internal = identity(t);
        if (!seen.contains(item.internal) || !f.next.contains(item.internal))
          return caors::unexpected{issue::missing_image};
      } else {
        if (!resolve)
          return caors::unexpected{issue::missing_image};
        auto binding = resolve(cmd.TexRef._TexID);
        if (!binding || binding->view == gpu::texture_view_ref{} ||
            binding->sampler == gpu::sampler_ref{})
          return caors::unexpected{issue::missing_image};
        item.state.image = binding->view;
        item.state.sampler = binding->sampler;
      }
      f.draws.push_back(std::move(item));
    }
    return {};
  }

  result<bool> upload(const gpu::device& d, frame& f) {
    if (f.transfer) {
      auto done = f.transfer->status();
      if (!done)
        return false;
      if (done->failed())
        return caors::unexpected{issue::upload_failed};
      f.transfer.reset();
      ++f.cursor;
    }
    while (f.cursor < f.changes.size()) {
      auto& c = f.changes[f.cursor];
      if (c.status == ImTextureStatus_WantDestroy) {
        ++f.cursor;
        continue;
      }
      auto& target = *f.next.at(c.identity);
      auto w = std::uint32_t(target.width), h = std::uint32_t(target.height);
      if (target.texture.empty()) {
        if (!f.texture)
          f.texture =
              d.request_texture({w, h, 1, 1, gpu::texture_format::rgba8_unorm,
                                 gpu::texture_usage::sampled | gpu::texture_usage::copy_dst});
        auto ready = f.texture->try_take();
        if (!ready)
          return false;
        if (ready->failed())
          return caors::unexpected{issue::allocation_failed};
        target.texture = std::move(*ready).value();
        f.texture.reset();
        f.view = d.request_texture_view(target.texture.ref(), {0, 1, 0, 1});
      }
      if (f.view) {
        auto ready = f.view->try_take();
        if (!ready)
          return false;
        if (ready->failed())
          return caors::unexpected{issue::allocation_failed};
        target.view = std::move(*ready).value();
        f.view.reset();
      }
      auto batch = d.create_upload_batch();
      if (batch.failed() ||
          batch.value()
              .upload_texture(target.texture.ref(), {0, 0, 0, 0, w, h}, {}, c.rgba.view())
              .failed())
        return caors::unexpected{issue::upload_failed};
      auto cmd = std::move(batch).value().finish();
      if (cmd.failed())
        return caors::unexpected{issue::upload_failed};
      auto sent = queue_->submit(cmd.value());
      if (sent.retry_after_poll())
        return false;
      if (!sent.accepted())
        return caors::unexpected{issue::upload_failed};
      f.transfer = sent.observer;
      return false;
    }
    return true;
  }

public:
  /** 首次推进绑定设备。库须包含 Canvas 使用的顶点和片元着色器。
   * queued 要求同队列绘制，并在帧退休时检查绘制点连续成功。
   */
  renderer(gpu::shader_library library, gpu::texture_format format, renderer_options options = {})
      : library_(std::move(library)), format_(format), uploads_(options.uploads) {}
  renderer(const renderer&) = delete;
  renderer& operator=(const renderer&) = delete;

  /** UI 同步点。复制绘制数据和纹理像素，不保存 ImGui 对象借用。
   * resolve 只在本次调用内解析业务图片。reset 可传入宿主的平台重置回调。
   */
  [[nodiscard]] result<void> capture(const ImDrawData& data, const image_resolver& resolve = {},
                                     ImDrawCallback reset = nullptr) {
    if (detached_)
      return caors::unexpected{issue::stale};
    if (pending_)
      return caors::unexpected{issue::busy};
    auto p = data.DisplayPos, size = data.DisplaySize;
    if (!data.Valid || !valid(data.CmdLists) || !std::isfinite(p.x) || !std::isfinite(p.y) ||
        !std::isfinite(size.x) || !std::isfinite(size.y) || size.x <= 0 || size.y <= 0)
      return caors::unexpected{issue::invalid_data};
    auto f = std::make_unique<frame>();
    f->viewport = {{p.x, p.y}, {size.x, size.y}};
    f->next = images_;
    caors::set<key> seen;
    if (data.Textures) {
      if (!valid(*data.Textures))
        return caors::unexpected{issue::invalid_data};
      for (auto* t : *data.Textures) {
        if (!t || !seen.insert(identity(t)).second)
          return caors::unexpected{issue::invalid_data};
        auto copied = snapshot(*f, *t);
        if (copied.failed())
          return copied;
      }
    }
    for (auto* list : data.CmdLists) {
      if (!list)
        return caors::unexpected{issue::invalid_data};
      auto copied = copy_list(*f, *list, resolve, reset, seen);
      if (copied.failed())
        return copied;
    }
    pending_ = std::move(f);
    return {};
  }

  /** 设备线程。false 表示还需推进设备，true 后交给 UI 线程。失败时调用 cancel。 */
  [[nodiscard]] result<bool> advance(const gpu::device& d) {
    if (!pending_ || pending_->published)
      return caors::unexpected{issue::stale};
    auto& f = *pending_;
    auto queue = queue_.value_or(d.default_queue());
    if (queue.check(d, gpu::queue_operation::graphics).failed())
      return caors::unexpected{issue::device_mismatch};
    if (!queue_)
      queue_ = std::move(queue);
    if (f.layer)
      return true;
    if (!f.canvas) {
      if (!f.next.empty() && sampler_.empty()) {
        if (!f.sampling)
          f.sampling = d.request_sampler({gpu::filter_mode::linear, gpu::filter_mode::linear});
        auto ready = f.sampling->try_take();
        if (!ready)
          return false;
        if (ready->failed())
          return caors::unexpected{issue::allocation_failed};
        sampler_ = std::move(*ready).value();
        f.sampling.reset();
      }
      auto uploaded = upload(d, f);
      if (uploaded.failed() || !uploaded.value())
        return uploaded;
      rendering::canvas_list list;
      for (auto& item : f.draws) {
        if (item.internal) {
          item.state.image = f.next.at(item.internal)->view.ref();
          item.state.sampler = sampler_.ref();
        }
        if (list.append(item.vertices, item.indices, item.state).failed())
          return caors::unexpected{issue::invalid_data};
      }
      auto request = rendering::canvas_request::begin(
          d, library_, format_, f.viewport, list, {.cache = &canvas_cache_, .uploads = uploads_});
      if (request.failed())
        return caors::unexpected{issue::canvas_failed};
      f.canvas = std::move(request).value();
      f.draws.clear();
    }
    auto ready = f.canvas->try_take(d);
    if (!ready)
      return false;
    if (ready->failed())
      return caors::unexpected{issue::canvas_failed};
    f.layer = std::move(*ready).value();
    return true;
  }

  /** UI 同步点。传入仍有效的纹理表，整批核对后才写回。冲突时不修改任何纹理。 */
  [[nodiscard]] result<void> publish(const ImVector<ImTextureData*>* textures) {
    if (!pending_ || pending_->published || !pending_->layer)
      return caors::unexpected{issue::stale};
    auto& f = *pending_;
    for (auto& c : f.changes) {
      auto* t = find(textures, c.identity);
      if (!t || t->UniqueID != c.serial || t->TexID != c.previous || t->Status != c.status ||
          t->BackendUserData || t->QueueUserData)
        return caors::unexpected{issue::texture_conflict};
      if (c.status == ImTextureStatus_WantDestroy)
        continue;
      auto& entry = *f.next.at(c.identity);
      if (t->Width != entry.width || t->Height != entry.height || t->Format != entry.format ||
          !pixels_valid(*t))
        return caors::unexpected{issue::texture_conflict};
    }
    for (auto& c : f.changes) {
      auto* t = find(textures, c.identity);
      bool remove = c.status == ImTextureStatus_WantDestroy;
      t->SetTexID(remove ? ImTextureID_Invalid : f.next.at(c.identity)->id);
      t->SetStatus(remove ? ImTextureStatus_Destroyed : ImTextureStatus_OK);
    }
    // 保留上一版本至设备线程接手，UI 线程不销毁 GPU 资源。
    images_.swap(f.next);
    f.published = true;
    return {};
  }

  /** 设备线程。只取一次，返回图层可独立于适配器存活。 */
  [[nodiscard]] result<rendering::canvas_layer> take() {
    if (!pending_ || !pending_->published)
      return caors::unexpected{issue::stale};
    auto completed = std::move(pending_);
    return std::move(*completed->layer);
  }
  /** 设备线程放弃当前帧。不撤销已接纳的上传或已发布的状态。 */
  void cancel() noexcept { pending_.reset(); }

  /** UI 线程解除所有内部纹理。须在销毁 Context 前传入完整纹理表。 */
  [[nodiscard]] result<void> detach(const ImVector<ImTextureData*>* textures) {
    if (pending_)
      return caors::unexpected{issue::busy};
    if (detached_)
      return {};
    for (auto& [id, entry] : images_) {
      auto* t = find(textures, id);
      if (!t || !entry->matches(*t))
        return caors::unexpected{issue::texture_conflict};
    }
    for (auto& [id, entry] : images_) {
      auto* t = find(textures, id);
      t->SetTexID(ImTextureID_Invalid);
      t->SetStatus(ImTextureStatus_Destroyed);
    }
    detached_ = true;
    return {};
  }
};
} // namespace granit::integration::imgui
