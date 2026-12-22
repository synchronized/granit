// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

// 同一宿主跨事件完成纹理上传、复制和回读，所有状态只推进一次。
struct transfer_case {
  unsigned step{};
  gpu::texture_request creating;
  gpu::texture image;
  gpu::texture_view_request viewing, base_request, last_request, untouched_request;
  gpu::texture_view view, base, last, untouched;
  std::optional<gpu::readback> base_pixels, last_pixels;
  std::optional<gpu::readback_data> saved;
  static gpu::command_buffer read_level(gpu::device& d, gpu::texture_view& level) {
    auto encoder = d.create_command_encoder().value();
    CHECK_STEP(encoder.read_texture(level.ref()).ok());
    return std::move(encoder).finish().value();
  }
  gpu::buffer_request source_request, target_request;
  gpu::buffer src, dst;
  gpu::request<gpu::mapping_lease> mapping;
  std::optional<gpu::submission> copied;
  std::optional<gpu::readback> pixels;
  void upload(gpu::device& d) {
    auto batch = d.create_upload_batch().value();
    std::array<std::byte, 32> data{};
    for (unsigned i = 0; i < data.size(); ++i)
      data[i] = std::byte(i);
    gpu::texture_region region{1, 1, 0, 0, 3, 2};
    auto before = batch.remaining();
    CHECK_STEP(batch.upload_texture(image.ref(), {3, 1, 0, 0, 1, 1}, {}, data).failed());
    CHECK_STEP(batch.upload_texture(image.ref(), {2, 2, 0, 0, 1, 1}, {}, data).failed());
    CHECK_STEP(batch.upload_texture(image.ref(), {2, 1, 1, 0, 1, 1}, {}, data).failed());
    CHECK_STEP(batch.upload_texture(image.ref(), region, {0, 11}, data).failed());
    CHECK_STEP(batch.upload_texture(image.ref(), region, {0, UINT64_MAX}, data).failed());
    CHECK_STEP(
        batch.upload_texture(image.ref(), region, {4, 16}, std::span(data).first(31)).failed());
    CHECK_STEP(batch.remaining().bytes == before.bytes &&
               batch.remaining().operations == before.operations);
    std::array<std::byte, 96> full{};
    for (unsigned i = 0; i < full.size(); ++i)
      full[i] = std::byte(i + 31);
    CHECK_STEP(batch.upload_texture(image.ref(), {0, 1, 0, 0, 6, 4}, {}, full).ok());
    CHECK_STEP(batch.upload_texture(image.ref(), region, {4, 16}, data).ok());
    CHECK_STEP(batch.upload_texture(image.ref(), {2, 1, 0, 0, 1, 1}, {8, 0}, data).ok());
    std::array<std::byte, 4> patch{std::byte{250}, std::byte{251}, std::byte{252}, std::byte{253}};
    CHECK_STEP(batch
                   .upload_texture(image.ref(), {1, 1, 2, 1, 1, 1}, {},
                                   caors::shared_byte_buffer::copy(patch))
                   .ok());
    CHECK_STEP(batch.remaining().bytes == before.bytes - 128 &&
               batch.remaining().operations == before.operations - 4);
    data.fill(std::byte{});
    full.fill(std::byte{});
    auto q = d.default_queue();
    auto read = read_level(d, view);
    auto early = q.submit(read);
    CHECK_STEP(early.status == gpu::submit_status::rejected_reusable &&
               early.issue == gpu::submit_issue::uninitialized_read && !read.empty());
    auto cmd = std::move(batch).finish().value();
    CHECK_STEP(q.submit(cmd).status == gpu::submit_status::accepted);
    auto partial = d.create_upload_batch().value();
    CHECK_STEP(partial.upload_texture(image.ref(), {1, 0, 0, 0, 1, 2}, {}, data).ok());
    CHECK_STEP(partial.upload_texture(image.ref(), {1, 0, 1, 0, 2, 2}, {}, data).ok());
    auto split = std::move(partial).finish().value();
    CHECK_STEP(q.submit(split).issue == gpu::submit_issue::uninitialized_read && !split.empty());
    auto other = read_level(d, untouched);
    CHECK_STEP(q.submit(other).issue == gpu::submit_issue::uninitialized_read);
    pixels = q.submit(read).download;
    auto first = read_level(d, base);
    auto tail = read_level(d, last);
    base_pixels = q.submit(first).download;
    last_pixels = q.submit(tail).download;
    CHECK_STEP(pixels && base_pixels && last_pixels);
    auto abandoned = read_level(d, base);
    auto receipt = q.submit(abandoned);
    CHECK_STEP(receipt.download && !receipt.download->status());
    receipt.download.reset();
  }
  bool run(gpu::device& d, gpu::texture_format format) {
    if (step == 0) {
      creating = d.request_texture({6, 4, 2, 3, format,
                                    gpu::texture_usage::sampled | gpu::texture_usage::copy_dst |
                                        gpu::texture_usage::copy_src});
      source_request =
          d.request_buffer({64, gpu::buffer_usage::copy_src, gpu::memory_intent::upload, true});
#if !CAORS_PLATFORM_WEB
      target_request =
          d.request_buffer({64, gpu::buffer_usage::copy_dst, gpu::memory_intent::readback, true});
#endif
    } else if (step == 1) {
      if (!collect(creating, image))
        return false;
#if CAORS_PLATFORM_WEB
      auto unsupported = source_request.try_take();
      if (!unsupported)
        return false;
      CHECK_STEP(unsupported->failed() && unsupported->error().reason.code() ==
                                              caors::make_error_code(caors::errc::unsupported));
#else
      if (!collect(source_request, src) || !collect(target_request, dst))
        return false;
      CHECK_STEP(d.query_access(src.ref()).value().direct == gpu::map_access::write);
      CHECK_STEP(d.query_access(dst.ref()).value().direct == gpu::map_access::read);
      mapping = d.request_mapping(src.ref(), gpu::map_access::write, 8, 16);
#endif
      viewing = d.request_texture_view(image.ref(), {1, 1, 1, 1});
      base_request = d.request_texture_view(image.ref(), {0, 1, 1, 1});
      last_request = d.request_texture_view(image.ref(), {2, 1, 1, 1});
      untouched_request = d.request_texture_view(image.ref(), {1, 1, 0, 1});
    } else if (step == 2) {
      if (!collect(viewing, view) || !collect(base_request, base) || !collect(last_request, last) ||
          !collect(untouched_request, untouched))
        return false;
#if !CAORS_PLATFORM_WEB
      auto ready = mapping.try_take();
      if (!ready)
        return false;
      CHECK_STEP(ready->ok());
      auto lease = std::move(*ready).value();
      auto bytes = lease.write().value();
      CHECK_STEP(bytes.size() == 16 && lease.read().failed());
      for (std::size_t i = 0; i < bytes.size(); ++i)
        bytes[i] = std::byte(i + 9);
      CHECK_STEP(std::move(lease).commit().ok());
      auto encoder = d.create_command_encoder().value();
      CHECK_STEP(encoder.copy_buffer(src.ref(), 8, dst.ref(), 16, 16).ok());
      auto cmd = std::move(encoder).finish().value();
      copied = d.default_queue().submit(cmd).observer;
      CHECK_STEP(copied);
      auto conflict = d.request_mapping(dst.ref(), gpu::map_access::read, 16, 16).try_take();
      CHECK_STEP(conflict && conflict->failed() &&
                 conflict->error().reason.code() == caors::make_error_code(caors::errc::pending));
#endif
      upload(d);
    } else if (step == 3) {
      auto result = pixels->status();
      auto first = base_pixels->status();
      auto tail = last_pixels->status();
      if (!result || !first || !tail)
        return false;
      CHECK_STEP(result->ok() && first->ok() && tail->ok());
      auto& top = first->value();
      CHECK_STEP(top.width == 6 && top.height == 4 && top.bytes.view().size() == 96);
      for (unsigned i = 0; i < 96; ++i)
        CHECK_STEP(top.bytes.view()[i] == std::byte(i + 31));
      saved = tail->value();
      CHECK_STEP(saved->width == 1 && saved->height == 1 && saved->bytes.view().size() == 4);
      auto bytes = result->value().bytes.view();
      CHECK_STEP(result->value().width == 3 && result->value().height == 2 && bytes.size() == 24);
      for (unsigned i = 0; i < 24; ++i)
        CHECK_STEP(bytes[i] == std::byte(i < 12 ? i + 4 : i < 20 ? i + 8 : i + 230));
#if !CAORS_PLATFORM_WEB
      if (!copied->status())
        return false;
      CHECK_STEP(copied->status()->ok());
      mapping = d.request_mapping(dst.ref(), gpu::map_access::read, 16, 16);
#endif
    } else if (step == 4) {
      pixels.reset();
      base_pixels.reset();
      last_pixels.reset();
#if !CAORS_PLATFORM_WEB
      auto result = mapping.try_take();
      if (!result)
        return false;
      CHECK_STEP(result->ok());
      auto lease = std::move(*result).value();
      auto bytes = lease.read().value();
      CHECK_STEP(bytes.size() == 16 && lease.write().failed());
      for (unsigned i = 0; i < 16; ++i)
        CHECK_STEP(bytes[i] == std::byte(i + 9));
#endif
    } else
      return true;
    ++step;
    return false;
  }
};
