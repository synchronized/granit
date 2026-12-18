// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include "viewer.h"

namespace {
struct regression {
  std::vector<std::byte> previous;
  auto encode_surface(display& out, rd::post_filter& tone, auto color) {
    check(tone.to_surface(color).failed());
    return get(out.encode.to_surface(color));
  }
  bool present(host& h, window_owner& window, gpu::device& d, rg::execution& exec,
               std::vector<display>& displays, unsigned index, unsigned frame) {
    auto& out = displays[index];
    if (frame == 1) {
      // 错误目标不得消耗图或取得资格，取消后旧图像也不可重试。
      auto wrong = displays[1].acquire(h);
      check(wrong.has_value());
      auto mismatch = exec.submit(d, *wrong);
      check(mismatch.failed() && mismatch.error() == rg::issue::incompatible_resource &&
            !wrong->empty());
      wrong->cancel();
      auto stale = exec.submit(d, *wrong);
      check(stale.failed() && stale.error() == rg::issue::expired_resource);
    }
    auto image = out.acquire(h);
    check(image.has_value() && exec.submit(d).failed());
    check(out.show(h, d, exec, *image));
    check(image->configuration().failed() && exec.submit(d, *image).failed());
    auto& left = displays.front();
    if (frame == 1) {
      auto pause = left.config;
      pause.pixels = {};
      check(left.chain.request_reconfigure(pause).ok());
      left.settle(h);
      check(left.chain.state() == gpu::target_state::paused);
    } else if (frame == 2) {
      check(left.chain.request_reconfigure(left.config).ok());
    } else if (frame == 3) {
      left.target.request_close();
      while (!left.target.close_status().drained()) {
        h.pump();
        SDL_Delay(1);
      }
      check(left.chain.close_status().drained() && left.target.close_status().error().ok());
      window.reset();
    } else {
      std::puts("viewer-dual-present-ok");
      return false;
    }

    return true;
  }
  bool readback(unsigned frame, SDL_Window* window, auto bytes, const auto& orbit) {
    auto* surface = update_window(window, bytes);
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
    if (frame > 1) {
      size_t changed = 0;
      for (unsigned y = 80; y < height - 80; ++y)
        for (unsigned x = 260; x < width - 120; ++x) {
          auto i = 4 * (y * width + x);
          if (bytes[i] != previous[i])
            ++changed;
        }
      check(changed > 1000);
    }
    previous.assign(bytes.begin(), bytes.end());
    if (frame == 1) {
      check(SDL_SavePNG(surface, "viewer.png"));
      drag(SDL_BUTTON_LEFT, 0, 80);
    } else if (frame == 2) {
      check(orbit.pitch > .45f && orbit.yaw == orbit.home_yaw);
      check(SDL_SavePNG(surface, "viewer-pitch.png"));
      drag(SDL_BUTTON_RIGHT, 80, 0);
    } else if (frame == 3) {
      check(orbit.yaw < 0);
      drag(SDL_BUTTON_MIDDLE, 45, 15);
    } else if (frame == 4) {
      check(m::dot(orbit.target, orbit.target) > 0);
      SDL_Event wheel{};
      wheel.type = SDL_EVENT_MOUSE_WHEEL;
      wheel.wheel.y = 3;
      check(SDL_PushEvent(&wheel));
    } else if (frame == 5) {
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
    bool cancel = mode == "--cancel";
    bool smoke = mode == "--smoke" || cancel;
    check(smoke || dual || mode == "--check");
    auto path = sample_path();
    auto parts = viewer::load(path.c_str());
    if (mode == "--check") {
      check(parts.size() == 1 && parts.front().indices.size() == 11808 && parts.front().textures);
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
    try {
      gpu::instance_desc desc;
      if (direct)
        desc.presentation_sources = std::span(&kind.value(), 1);
      host h{get(gpu::create_instance(desc))};
      regression output;
      // 第一次事件推进发生在发起设备请求之后。
      if (cancel) {
        SDL_Event quit{};
        quit.type = SDL_EVENT_QUIT;
        check(SDL_PushEvent(&quit));
      }
      run(h, window, parts, direct, output, second.get());
      check(!cancel);
    } catch (const stopped&) {
      if ((smoke && !cancel) || dual) {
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
