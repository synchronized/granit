// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include "progress.h"
#include "transfer.h"
#include "viewer.h"
#include <caors/containers/vector.h>
#include <thread>

namespace {
void check_samplers(const caors::vector<viewer::part>& parts) {
  using enum gpu::filter_mode;
  using enum gpu::address_mode;
  constexpr gpu::address_mode wrap[]{repeat, clamp_to_edge, mirror_repeat};
  auto queue = image_queue(parts);
  check(parts.size() == 8 && queue.size() == 1 && queue.front().mip_mask == bit(usage::color));
  for (size_t i = 0; i < parts.size(); ++i) {
    const auto& slot = parts[i].textures.base;
    check(slot && slot.source == parts.front().textures.base.source);
    const auto& s = slot.sampling;
    check(s.min_filter == (i >= 6 || i % 2 ? linear : nearest));
    check(s.mag_filter == (i >= 6 || i % 2 == 0 ? linear : nearest));
    check(s.mip_filter == (i == 4 || i == 5 ? linear : nearest));
    check(s.min_lod == 0 && s.max_lod == (i < 2 || i >= 6 ? .25f : 32.f));
    check(s.address_u == (i < 6 ? wrap[i % 3] : repeat));
    check(s.address_v == (i < 6 ? wrap[(i + 1) % 3] : repeat));
  }
}

void check_mip_requests() {
  auto source = std::make_shared<viewer::image>();
  caors::vector<viewer::part> parts(2);
  parts[0].textures.base = {source, {.max_lod = .25f}};
  parts[0].textures.metal = {source, {.max_lod = .25f}};
  check(image_queue(parts).front().mip_mask == 0);
  parts[1].textures.emission = {source, {}};
  parts[1].textures.normal = {source, {}};
  for (int i = 0; i < 2; ++i) {
    auto queue = image_queue(parts);
    check(queue.size() == 1);
    check(queue.front().uses == (bit(usage::normal) | bit(usage::color) | bit(usage::data)));
    check(queue.front().mip_mask == (bit(usage::normal) | bit(usage::color)));
    std::swap(parts[0].textures, parts[1].textures);
  }
}

struct regression {
  viewer::frame_rate rate;
  std::weak_ptr<const caors::background::output> geometry;
  void progress(SDL_Window* window, const char* message) { SDL_SetWindowTitle(window, message); }
  void textures_ready(std::uint64_t mip_us) {
    check(!finished_mips);
    finished_mips = mip_us;
  }
  std::optional<std::uint64_t> finished_mips;
  Uint64 start = SDL_GetTicks();
  viewer::maps shared;
  bool fallback = false, retained = false;
  std::optional<rd::material> before_failure;
  bool helmet = false;
  std::optional<rd::alpha_mode> expected_alpha;
  bool cancel_decode = false;
  unsigned loading_frames = 0;
  size_t last_count = 0, last_loaded = 0;
  bool preview = false;
  caors::vector<std::byte> sky_pixels;

  caors::vector<std::byte> previous;
  auto encode_surface(display& out, rd::post_filter& tone, auto color) {
    check(tone.to_surface(color).failed());
    return get(out.encode.to_surface(color));
  }
  caors::task<bool> present(window_owner& window, gpu::device& d, rg::execution& exec,
                            caors::vector<display>& displays, unsigned index, unsigned frame) {
    auto& out = displays[index];
    auto image = co_await out.acquire();
    check(image.has_value());
    check((co_await out.show(d, exec, *image)));
    rate.presented(SDL_GetTicks());
    if (!frame)
      co_return true;
    auto& left = displays.front();
    if (frame == 1) {
      auto pause = left.config;
      pause.pixels = {};
      check(left.chain.request_reconfigure(pause).ok());
      co_await left.settle();
      check(left.chain.state() == gpu::target_state::paused);
    } else if (frame == 2) {
      check(left.chain.request_reconfigure(left.config).ok());
    } else if (frame == 3) {
      left.target.request_close();
      auto deadline = SDL_GetTicks() + 10000;
      while (!left.target.close_status().drained()) {
        check(SDL_GetTicks() < deadline);
        co_await next_tick();
      }
      check(left.chain.close_status().drained() && left.target.close_status().error().ok());
      window.reset();
    } else {
      std::puts("viewer-dual-present-ok");
      co_return false;
    }

    co_return true;
  }
  bool readback(unsigned frame, SDL_Window* window, auto bytes, const auto& orbit,
                const model_stream& model) {
    rate.presented(SDL_GetTicks());
    if (model.total)
      check(geometry.expired() == (model.objects.size() == model.total));
    update_window(window, bytes);
    if (expected_alpha && !model.objects.empty()) {
      const auto& snapshot = model.objects.front().materials.front();
      check(snapshot.alpha() == *expected_alpha);
      check(snapshot.sidedness() == rd::surface_sidedness::double_sided);
    }
    if (!frame) {
      ++loading_frames;
      const size_t center = 4 * (width * (height / 2) + width / 2);
      if (loading_frames == 1) {
        std::printf("first-readback-ms %llu\n",
                    static_cast<unsigned long long>(SDL_GetTicks() - start));
        check(bytes[center] == bytes[center + 240] && std::to_integer<int>(bytes[center]) < 40);
      } else if (model.objects.empty()) {
        // 后台烘焙可能跨多帧，保留几何首次出现前最后一帧天空作为基线。
        sky_pixels.assign(bytes.begin(), bytes.end());
      } else {
        check(model.objects.size() >= last_count && model.objects.size() <= last_count + 1);
        check(model.loaded >= last_loaded && model.loaded <= last_loaded + 1);
        last_count = model.objects.size();
        last_loaded = model.loaded;
        if (last_count == model.total && !model.loaded) {
          size_t changed = 0;
          for (unsigned y = 80; y < height - 80; ++y)
            for (unsigned x = 260; x < width - 120; ++x) {
              auto i = 4 * (y * width + x);
              if (bytes[i] != sky_pixels[i])
                ++changed;
            }
          check(changed > 1000);
          preview = true;
          if (cancel_decode && model.decoder && model.decoder->submitted()) {
            SDL_Event quit{};
            quit.type = SDL_EVENT_QUIT;
            check(SDL_PushEvent(&quit));
          }
          previous.assign(bytes.begin(), bytes.end());
        }
        if (fallback && !retained && model.loaded == 1) {
          const auto& current = model.objects.front().materials.front();
          if (!model.failed) {
            before_failure = current;
            previous.assign(bytes.begin(), bytes.end());
          } else {
            check(before_failure && before_failure->group() == current.group());
            check(model.cache.entries.size() == 1 &&
                  model.world.applied().sequence == model.total + 1);
            for (unsigned y = 100; y < height - 80; ++y) {
              auto offset = 4 * (width * y + 300);
              check(std::memcmp(bytes.data() + offset, previous.data() + offset, 300 * 4) == 0);
            }
            retained = true;
            before_failure.reset();
          }
        }
      }
      return true;
    }
    if (frame == 1) {
      check(finished_mips == model.mip_us);
      std::printf("mip-us %llu\n", static_cast<unsigned long long>(model.mip_us));
      check(preview && model.loaded == last_loaded + 1 && model.ready());
      if (fallback) {
        check(retained && model.loaded == 2 && model.failed == 1 && !model.decoder);
        check(model.cache.entries.size() == 2 && model.objects.size() == 2);
        return false;
      }
      check(!model.failed);
      if (shared) {
        auto maps = model.cache.available(shared);
        check(model.cache.samplers.size() == 2 && model.loaded == 2);
        check(maps.base_color && maps.emission && maps.metallic_roughness);
        check(maps.base_color->view == maps.emission->view);
        check(maps.base_color->sampler != maps.emission->sampler);
        check(maps.base_color->sampler == maps.metallic_roughness->sampler);
      }
      if (helmet)
        check(last_count == 6 && model.loaded == 15);
    }
    namespace m = caors::math;
    auto drag = [&](Uint8 button, float x, float y) {
      SDL_Event event{};
      event.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
      event.button.button = button;
      event.button.down = true;
      event.button.x = 480;
      event.button.y = 250;
      check(SDL_PushEvent(&event));
      SDL_Event motion{};
      motion.type = SDL_EVENT_MOUSE_MOTION;
      motion.motion.x = 480 + x;
      motion.motion.y = 250 + y;
      motion.motion.xrel = x;
      motion.motion.yrel = y;
      check(SDL_PushEvent(&motion));
      event.type = SDL_EVENT_MOUSE_BUTTON_UP;
      event.button.down = false;
      check(SDL_PushEvent(&event));
    };
    if (frame > 2 || (frame == 1 && helmet) || expected_alpha) {
      size_t changed = 0;
      for (unsigned y = 80; y < height - 80; ++y)
        for (unsigned x = 260; x < width - 120; ++x) {
          auto i = 4 * (y * width + x);
          if (bytes[i] != previous[i] || bytes[i + 1] != previous[i + 1] ||
              bytes[i + 2] != previous[i + 2])
            ++changed;
        }
      check(changed > 1000);
    }
    // 变换贴图改变原来的连续色带，单独检查两张贴图替换预览后产生的像素变化。
    if (expected_alpha) {
      check(frame == 1 && model.loaded == 2);
      if (*expected_alpha == rd::alpha_mode::mask) {
        unsigned holes = 0;
        for (unsigned y = 80; y < height - 80; ++y)
          for (unsigned x = 260; x < width - 120; ++x) {
            const auto i = 4 * (y * width + x);
            if (previous[i] != sky_pixels[i] &&
                std::memcmp(bytes.data() + i, sky_pixels.data() + i, 3) == 0)
              ++holes;
          }
        check(holes > 1000);
      }
      std::puts("viewer-material-ok");
      return false;
    }
    // 完整场景静止一帧，面板可以变化，右侧场景和阴影必须保持一致。
    if (frame == 2) {
      for (unsigned y = 0; y < height; ++y) {
        const auto offset = (y * width + 260) * 4;
        check(std::memcmp(bytes.data() + offset, previous.data() + offset, (width - 260) * 4) == 0);
      }
    }
    previous.assign(bytes.begin(), bytes.end());
    if (frame == 1) {
      if (helmet) {
        unsigned brown = 0;
        for (unsigned y = 80; y < height - 80; ++y)
          for (unsigned x = 260; x < width - 120; ++x) {
            auto i = (y * width + x) * 4;
            if (std::to_integer<int>(bytes[i]) > std::to_integer<int>(bytes[i + 2]) + 15)
              ++brown;
          }
        check(brown > 1000);
      }
    } else if (frame == 2) {
      drag(SDL_BUTTON_LEFT, 0, 80);
    } else if (frame == 3) {
      check(orbit.pitch > .45f && orbit.yaw == orbit.home_yaw);

      // 固定俯仰角下的头顶内部，粗糙反射不应沿环境面边界突然变亮。
      if (!helmet)
        for (unsigned x = 400; x < 565; ++x)
          for (unsigned c = 0; c < 3; ++c) {
            auto i = (150 * width + x) * 4 + c;
            check(std::abs(std::to_integer<int>(bytes[i]) - std::to_integer<int>(bytes[i + 4])) <=
                  8);
          }
      drag(SDL_BUTTON_RIGHT, 80, 0);
    } else if (frame == 4) {
      check(orbit.yaw < 0);
      drag(SDL_BUTTON_MIDDLE, 45, 15);
    } else if (frame == 5) {
      check(m::dot(orbit.target, orbit.target) > 0);
      SDL_Event wheel{};
      wheel.type = SDL_EVENT_MOUSE_WHEEL;
      wheel.wheel.y = 3;
      check(SDL_PushEvent(&wheel));
    } else if (frame == 6) {
      check(orbit.distance < orbit.home_distance);
      SDL_Event key{};
      key.type = SDL_EVENT_KEY_DOWN;
      key.key.key = SDLK_HOME;
      check(SDL_PushEvent(&key));
    } else {
      check(orbit.pitch == 0 && orbit.yaw == orbit.home_yaw &&
            orbit.distance == orbit.home_distance && m::dot(orbit.target, orbit.target) == 0);
      std::puts("viewer-pixels-ok");
      return false;
    }

    return true;
  }
};
} // namespace
int main(int argc, char** argv) {
  try {
    std::string_view mode = argc > 1 ? argv[1] : "";
    if (mode == "--check-io") {
      const auto path = sample_path(false);
      examples::io::reader files;
      auto take = [&] {
        for (;;) {
          if (auto result = files.try_take())
            return std::move(*result);
          std::this_thread::yield();
        }
      };
      files.read_all_async(path.c_str(), 1);
      try {
        files.read_all_async(path.c_str(), 1);
        throw std::runtime_error("overlapping read accepted");
      } catch (const std::logic_error&) {
      }
      auto large = take();
      check(!large && large.error() == examples::io::read_error::too_large);
      files.read_all_async("", 1);
      auto missing = take();
      check(!missing && missing.error() == examples::io::read_error::unavailable);
      files.read_all_async(path.c_str(), 16u << 20);
      auto bytes = take();
      check(bytes && !bytes->empty() && !files.try_take());
      files.read_all_async(path.c_str(), bytes->size());
      auto exact = take();
      check(exact && std::ranges::equal(bytes->view(), exact->view()));
      files.read_all_async(path.c_str(), bytes->size());
      while (!files.drain())
        std::this_thread::yield();
      check(files.drain() && !files.try_take());
      try {
        files.read_all_async(path.c_str(), 1);
        throw std::runtime_error("closed reader accepted work");
      } catch (const std::logic_error&) {
      }
      return 0;
    }
    if (mode == "--mips") {
      check(argc == 3);
      auto source = std::make_shared<viewer::image>();
      source->path = argv[2];
      examples::io::reader images;
      viewer::decode_backend worker;
      viewer::decode_job job(images, worker);
      job.start(source, bit(usage::color) | bit(usage::data) | bit(usage::normal));
      for (;;) {
        if (auto result = job.poll()) {
          viewer_decoder::shape base{result->width, result->height};
          for (auto byte : result->pixels().subspan(base.size()))
            std::printf("%02x", std::to_integer<unsigned>(byte));
          return 0;
        }
        std::this_thread::yield();
      }
    }
    if (mode == "--hdr") {
      check(argc == 3);
      examples::io::reader files;
      files.read_all_async(argv[2], viewer::file_limit);
      auto result = files.try_take();
      while (!result) {
        std::this_thread::yield();
        result = files.try_take();
      }
      check(bool(*result));
      viewer::decode_backend worker;
      auto& bytes = **result;
      auto faces = viewer::load_environment(bytes.view(), 4);
      check(faces.size() == 96 && faces[0].x == 2.f && faces[0].y == 1.f && faces[0].z == .5f);
      check(faces[2 * 16].x > faces[3 * 16].x);
      auto reference =
          get(rd::environment_asset::bake(32, viewer::load_environment(bytes.view(), 32), 128));
      worker.compute<viewer_decoder::bake>(bytes);
      while (true) {
        if (auto baked = worker.result()) {
          check(std::ranges::equal(reference.bytes(), viewer::decode_backend::payload(*baked)));
          break;
        }
        std::this_thread::yield();
      }
      return 0;
    }
    if (mode == "--progress") {
      viewer::tests::progress early;
      early.app.cancel();
      try {
        while (!early.app.tick())
          std::this_thread::yield();
        throw std::runtime_error("missing early cancellation");
      } catch (const stopped&) {
        check(early.step == 0 && early.root.close_status().drained());
      }
      viewer::tests::progress probe;
      while (!probe.tick())
        std::this_thread::yield();
      return 0;
    }
    if (mode == "--camera-check") {
      granit_examples::orbit_camera camera;
      camera.radius = 1;
      camera.focus(1.5f);
      float initial = camera.distance;
      camera.orbit(120, 100000, height);
      check(camera.pitch == camera.limit);
      camera.pan(10000, 10000, height);
      check(std::abs(caors::math::dot(camera.target, camera.target) - 1) < .001f);
      camera.zoom(10000);
      check(camera.distance == camera.nearest());
      camera.zoom(-10000);
      check(camera.distance == camera.farthest());
      camera.focus(.5f);
      check(camera.distance > initial && caors::math::dot(camera.target, camera.target) == 0);
      camera.orbit(-120, -100000, height);
      check(camera.pitch == -camera.limit);
      camera.reset();
      check(camera.pitch == camera.limit && camera.yaw == camera.home_yaw &&
            camera.distance == camera.home_distance);
      return 0;
    }
    bool dual = mode == "--present-smoke";
    bool cancel_decode = mode == "--cancel-decode";
    bool cancel = mode == "--cancel" || cancel_decode;
    bool helmet = mode == "--helmet";
    bool base = mode == "--base-only";
    bool fallback = mode == "--fallback";
    bool material = mode == "--MASK" || mode == "--BLEND";
    bool smoke = material || mode == "--smoke" || cancel || helmet || base || fallback;
    check(smoke || dual || mode == "--check" || mode == "--check-samplers" ||
          mode == "--check-material");
    auto path = argc > 2 ? caors::string(argv[2]) : sample_path(helmet);
    auto parts = [&] {
      examples::io::reader files;
      viewer::decode_backend worker;
      viewer::model_request request(files, worker, path.c_str());
      for (;;) {
        if (auto result = request.poll())
          return std::move(*result);
        std::this_thread::yield();
      }
    }();
    check(!parts.empty() && bool(parts.front().mesh.storage));
    for (const auto& part : parts) {
      check(part.mesh.storage == parts.front().mesh.storage);
      auto bytes = viewer::decode_backend::payload(*part.mesh.storage);
      for (auto block : {part.mesh.vertices, part.mesh.indices, part.mesh.uv1})
        check(block.empty() || (block.data() >= bytes.data() &&
                                block.data() + block.size() <= bytes.data() + bytes.size()));
    }
    if (mode == "--check-material") {
      std::array<std::byte, 4> truncated;
      truncated.fill(std::byte{0xff});
      viewer::transfer::reader in{truncated};
      try {
        (void)in.block<viewer::vertex>();
        throw std::logic_error("应拒绝截断的顶点数据");
      } catch (const std::runtime_error&) {
      }
      check(parts.size() == 1);
      const auto& part = parts.front();
      check(part.sides == rd::surface_sidedness::double_sided &&
            part.alpha == rd::alpha_mode::mask && part.cutoff == .25f);
      const auto& uv = part.uv.base_color;
      check(uv.set == rd::surface_uv_set::uv1 && uv.offset.x == .25f && uv.offset.y == .5f &&
            uv.rotation == .75f && uv.scale.x == 2 && uv.scale.y == 3);
      check(part.uv.metallic_roughness.set == rd::surface_uv_set::uv0);
      std::array<float, 2> value;
      check(part.mesh.uv1.size() == part.mesh.vertex_count() * sizeof(value) &&
            !part.mesh.uv1.empty());
      for (size_t i = 0; i < part.mesh.vertex_count(); ++i) {
        std::memcpy(value.data(), part.mesh.uv1.data() + i * sizeof(value), sizeof(value));
        check(value[0] == .125f && value[1] == .875f);
      }
      return 0;
    }
    if (mode == "--check-samplers") {
      check_samplers(parts);
      check_mip_requests();
      return 0;
    }
    if (base) {
      check(parts.size() == 1 && parts.front().textures.base);
      parts.front().textures.metal = {};
      check(parts.front().textures.base_only());
    }
    if (helmet) {
      check(parts.size() == 6);
      for (auto& part : parts)
        check(part.textures.base && part.textures.normal && part.textures.metal &&
              part.textures.metal.source == part.textures.occlusion.source);
    }
    if (mode == "--check") {
      viewer::frame_rate rate;
      for (unsigned ms = 0; ms < 500; ms += 20)
        rate.presented(ms);
      check(rate.fps == 0);
      rate.presented(500);
      check(rate.fps == 50);
      rate.presented(750);
      check(rate.fps == 50);
      rate.presented(1300);
      check(rate.fps == 2.5);
      check(parts.size() == 1 && parts.front().mesh.index_count() == 11808 &&
            parts.front().textures);
      const auto& maps = parts.front().textures;
      check(maps.base && maps.metal);
      examples::io::reader images;
      viewer::decode_backend worker;
      viewer::decode_job job(images, worker);
      check(!job.submitted());
      job.start(std::make_shared<viewer::image>());
      try {
        (void)job.poll();
        throw std::runtime_error("empty image accepted");
      } catch (const viewer::image_error&) {
        check(!job.submitted());
      }
      for (const auto& source : {maps.base.source, maps.metal.source}) {
        job.start(source);
        auto result = job.poll();
        while (!job.submitted()) {
          std::this_thread::yield();
          result = job.poll();
        }
        try {
          job.start(source);
          throw std::runtime_error("overlapping decode accepted");
        } catch (const std::logic_error&) {
          check(job.submitted());
        }
        while (!result) {
          std::this_thread::yield();
          result = job.poll();
        }
        check(!job.submitted());
        std::printf("decoded %u x %u\n", result->width, result->height);
      }
      job.start(maps.base.source);
      check(!job.submitted());
      while (!job.drain())
        std::this_thread::yield();
      check(job.drain() && !job.submitted());
      try {
        job.start(maps.base.source);
        throw std::runtime_error("closed decoder accepted work");
      } catch (const std::logic_error&) {
      }
      return 0;
    }
    check(SDL_Init(SDL_INIT_VIDEO));
    window_owner window(SDL_CreateWindow("Granit", width, height, smoke ? SDL_WINDOW_HIDDEN : 0),
                        SDL_DestroyWindow);
    check(window != nullptr);
    window_owner second(
        dual ? SDL_CreateWindow("Granit View 2", secondary_size.width, secondary_size.height, 0)
             : nullptr,
        SDL_DestroyWindow);
    check(!dual || second);
    auto kind = sdl::presentation_source();
    bool direct = !smoke && kind.ok();
    check(!dual || direct);
    ImGui::CreateContext();
    regression output;
    output.geometry = parts.front().mesh.storage;
    if (material)
      output.expected_alpha = mode == "--MASK" ? rd::alpha_mode::mask : rd::alpha_mode::blend;
    if (fallback) {
      auto plain = parts.front();
      plain.textures = {};
      plain.world[12] += 1.5f;
      parts.push_back(std::move(plain));
      auto& maps = parts.front().textures;
      maps.occlusion = maps.metal;
      maps.metal.source = std::make_shared<viewer::image>();
      maps.metal.source->encoded = {1, 2, 3};
      maps.base.sampling.max_lod = 32;
      output.fallback = true;
    }
    if (mode == "--smoke" && argc == 2) {
      // 同图同颜色空间，只改变 LOD 上限。自发光系数为零，保持原颜色断言。
      auto& maps = parts.front().textures;
      maps.emission = maps.base;
      maps.emission.sampling.max_lod = 32;
      output.shared = maps;
    }
    try {
      gpu::instance_desc desc;
      if (direct)
        desc.presentation_sources = std::span(&kind.value(), 1);
      host h{get(gpu::create_instance(desc))};
      if (argc > 3)
        h.environment = argv[3];
      output.cancel_decode = cancel_decode;
      output.helmet = helmet;
      // 第一次事件推进发生在发起设备请求之后。
      if (cancel && !cancel_decode) {
        SDL_Event quit{};
        quit.type = SDL_EVENT_QUIT;
        check(SDL_PushEvent(&quit));
      }
      loop driver(h, render_scene(h, window, std::move(parts), direct, output, second.get()));
      // 测试宿主自行注入和泵送事件，交互版由 SDL 回调驱动。
      while (!driver.tick()) {
        SDL_Event event;
        while (!driver.quitting && SDL_PollEvent(&event))
          if (!h.process_event(event))
            driver.cancel();
        if (!driver.quitting)
          SDL_Delay(1);
      }
      check(!cancel);
    } catch (const stopped&) {
      if ((smoke && !cancel) || dual || (cancel_decode && !output.preview)) {
        ImGui::DestroyContext();
        throw std::runtime_error("冒烟测试未完成");
      }
    } catch (...) {
      ImGui::DestroyContext();
      throw;
    }
    ImGui::DestroyContext();
    second.reset();
    window.reset();
    SDL_Quit();
    return 0;
  } catch (const std::exception& error) {
    std::fprintf(stderr, "%s\n", error.what());
    SDL_Quit();
    return 1;
  }
}
