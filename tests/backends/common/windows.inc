// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

struct window_pair {
  std::optional<gpu::surface> left, right;
#ifdef GPU_TEST_SDL3
  SDL_Window* windows[2]{};
#elif CAORS_PLATFORM_WINDOWS
  HWND windows[2]{};
#elif defined(GPU_TEST_XCB)
  std::unique_ptr<xcb_connection_t, decltype(&xcb_disconnect)> connection{nullptr, xcb_disconnect};
  xcb_window_t windows[2]{};

  void checked(xcb_void_cookie_t cookie) {
    auto* error = xcb_request_check(connection.get(), cookie);
    if (error) {
      std::fprintf(stderr, "XCB request %u failed: %u\n", error->major_code, error->error_code);
      std::free(error);
      CHECK_STEP(false);
    }
    CHECK_STEP(!xcb_connection_has_error(connection.get()));
  }

  void destroy_window(unsigned index) {
    checked(xcb_destroy_window_checked(connection.get(), windows[index]));
    windows[index] = XCB_NONE;
  }
#endif
  void create(gpu::instance& root) {
#if CAORS_PLATFORM_WINDOWS
#ifdef GPU_TEST_SDL3
    for (auto& handle : windows) {
      handle = SDL_CreateWindow("Granit", 160, 120, SDL_WINDOW_HIDDEN);
      CHECK_STEP(handle);
    }
    CHECK_STEP(sdl::create_surface(root, nullptr).failed());
    auto offscreen = gpu::create_instance().value();
    CHECK_STEP(sdl::create_surface(offscreen, windows[0]).failed());
    offscreen.request_close();
    auto a = sdl::create_surface(root, windows[0]);
    auto b = sdl::create_surface(root, windows[1]);
#else
    auto module = GetModuleHandleW(nullptr);
    CHECK_STEP(root.create_surface(gpu::surface_source::win32(module, nullptr)).failed());
    for (auto& handle : windows) {
      handle = CreateWindowExW(0, L"STATIC", L"Granit", WS_OVERLAPPEDWINDOW, 0, 0, 160, 120,
                               nullptr, nullptr, module, nullptr);
      CHECK_STEP(handle);
    }
    auto a = root.create_surface(gpu::surface_source::win32(module, windows[0]));
    auto b = root.create_surface(gpu::surface_source::win32(module, windows[1]));
#endif
#elif defined(GPU_TEST_XCB)
    int screen{};
    connection.reset(xcb_connect(nullptr, &screen));
    auto* host = connection.get();
    CHECK_STEP(host && !xcb_connection_has_error(host));
    auto it = xcb_setup_roots_iterator(xcb_get_setup(host));
    for (int i = 0; i < screen && it.rem; ++i)
      xcb_screen_next(&it);
    CHECK_STEP(it.rem && it.data);
    const auto& display = *it.data;
    CHECK_STEP(root.create_surface(gpu::surface_source::xcb(host, XCB_NONE)).failed());
    for (auto& handle : windows) {
      handle = xcb_generate_id(host);
      checked(xcb_create_window_checked(host, XCB_COPY_FROM_PARENT, handle, display.root, 0, 0, 160,
                                        120, 0, XCB_WINDOW_CLASS_INPUT_OUTPUT, display.root_visual,
                                        0, nullptr));
      checked(xcb_map_window_checked(host, handle));
    }
    CHECK_STEP(root.create_surface(gpu::surface_source::xcb(nullptr, windows[0])).failed());
    auto a = root.create_surface(gpu::surface_source::xcb(host, windows[0]));
    auto b = root.create_surface(gpu::surface_source::xcb(host, windows[1]));
#elif CAORS_PLATFORM_WEB
    CHECK_STEP(root.create_surface(gpu::surface_source::canvas("#missing")).failed());
    CHECK_STEP(root.create_surface(gpu::surface_source::canvas("[")).failed());
    char selector[] = "#left";
    auto a = root.create_surface(gpu::surface_source::canvas(selector));
    // 创建返回后即允许宿主复用选择器缓冲区，后续配置仍须命中原画布。
    selector[1] = 'x';
    auto b = root.create_surface(gpu::surface_source::canvas("#right"));
#else
    (void)root;
#endif
#if CAORS_PLATFORM_WINDOWS || CAORS_PLATFORM_WEB || defined(GPU_TEST_XCB)
    CHECK_STEP(a.ok() && b.ok());
    left.emplace(std::move(a).value());
    right.emplace(std::move(b).value());
#endif
  }
  template <class T> void check(T& owner) {
    if (!left)
      return;
    for (auto ref : {left->ref(), right->ref()}) {
      auto caps = owner.query_surface(ref);
      CHECK_STEP(caps.ok() && !caps.value().formats().empty());
      CHECK_STEP(caps.value().modes().front() == gpu::present_mode::fifo);
    }
  }
  gpu::swapchain_request opening, left_opening;
  std::optional<gpu::swapchain> left_chain;
  bool pausing{}, detached{};
  std::optional<gpu::swapchain> chain;
  gpu::swapchain_desc config{};
  unsigned pass{}, presented{};
  bool cancelled{};
  std::optional<gpu::completion_point> previous;
  std::optional<gpu::acquired_image> expired;
  std::optional<gpu::command_buffer> stale;
  bool tested_expiry{};
  bool configure(gpu::device& owner, gpu::device& peer) {
    if (!right)
      return true;
    if (pass == 4)
      return true;
    if (expired) {
      CHECK_STEP(expired->empty());
      auto refused = owner.default_queue().submit(*stale);
      CHECK_STEP(refused.issue == gpu::submit_issue::expired_image && stale->empty());
      expired.reset();
      stale.reset();
    }
    if (pass == 0) {
      auto caps = owner.query_surface(right->ref());
      CHECK_STEP(caps.ok());
      config = caps.value().recommend({160, 120}).value();
      auto left_config = owner.query_surface(left->ref()).value().recommend({160, 120}).value();
      left_opening = owner.request_swapchain(left->ref(), left_config);
      opening = owner.request_swapchain(right->ref(), config);
      auto rejected = peer.request_swapchain(right->ref(), config).try_take();
      CHECK_STEP(rejected && rejected->failed());
      ++pass;
      return false;
    }
    if (!left_chain) {
      auto value = left_opening.try_take();
      if (!value)
        return false;
      CHECK_STEP(value->ok());
      left_chain.emplace(std::move(*value).value());
    }
    if (!chain) {
      auto value = opening.try_take();
      if (!value)
        return false;
      CHECK_STEP(value->ok());
      chain.emplace(std::move(*value).value());
    }
    if (!pausing) {
      auto got = left_chain->try_acquire();
      if (got.failed()) {
        CHECK_STEP(got.error().issue == gpu::acquire_issue::not_ready);
        return false;
      }
      auto image = std::move(got).value();
      auto encoder = owner.create_command_encoder("Pair encoder").value();
      {
        GRANIT_GPU_SCOPE(encoder, "Pair group");
        CHECK_STEP(
            encoder
                .begin_render_pass(image.view(), gpu::attachment_load::clear, {}, {}, "Pair clear")
                .ok());
        GRANIT_GPU_MARKER(encoder, "Pair marker");
        CHECK_STEP(encoder.end_pass().ok());
      }
      auto cmd = std::move(encoder).finish("Pair commands").value();
      auto submitted = owner.default_queue().submit(cmd);
      CHECK_STEP(submitted.observer);
      CHECK_STEP(left_chain->present(image, submitted.observer->point()).error.ok());
      auto pause = config;
      pause.pixels = {};
      CHECK_STEP(left_chain->request_reconfigure(pause).ok());
      pausing = true;
      return false;
    }
    if (!detached) {
      if (left_chain->state() == gpu::target_state::reconfiguring)
        return false;
      CHECK_STEP(left_chain->try_acquire().error().issue == gpu::acquire_issue::paused);
      // 右窗已在左窗暂停期间完成呈现，此时让左侧宿主目标退出。
      if (presented) {
#if CAORS_PLATFORM_WEB
        EM_ASM({
          const old = document.querySelector('#left');
          old.replaceWith(old.cloneNode());
        });
        CHECK_STEP(owner.query_surface(left->ref()).failed());
#endif
        left->request_close();
        CHECK_STEP(owner.query_surface(left->ref()).failed());
        CHECK_STEP(owner.query_surface(right->ref()).ok());
        detached = true;
      }
    }
    if (detached && presented == 1) {
      if (!left->close_status().drained())
        return false;
      CHECK_STEP(left_chain->close_status().drained());
#ifdef GPU_TEST_SDL3
      if (windows[0]) {
        CHECK_STEP(SDL_GetWindowID(windows[0]));
        SDL_DestroyWindow(windows[0]);
        windows[0] = nullptr;
      }
#elif CAORS_PLATFORM_WINDOWS
      if (windows[0]) {
        CHECK_STEP(IsWindow(windows[0]) && DestroyWindow(windows[0]));
        windows[0] = nullptr;
      }
#elif defined(GPU_TEST_XCB)
      if (windows[0])
        destroy_window(0);
#endif
    }
    if (chain->state() == gpu::target_state::reconfiguring) {
      CHECK_STEP(chain->configuration().failed());
      return false;
    }
    if (pass == 2) {
      CHECK_STEP(chain->state() == gpu::target_state::paused && chain->configuration().failed());
      CHECK_STEP(chain->try_acquire().error().issue == gpu::acquire_issue::paused);
      config.pixels = {120, 90};
#ifdef GPU_TEST_XCB
      // 在暂停期间调整原生窗口，等服务端处理完再恢复交换链。
      const std::uint32_t size[]{config.pixels.width, config.pixels.height};
      checked(xcb_configure_window_checked(
          connection.get(), windows[1], XCB_CONFIG_WINDOW_WIDTH | XCB_CONFIG_WINDOW_HEIGHT, size));
#endif
      CHECK_STEP(chain->request_reconfigure(config).ok());
    } else {
      CHECK_STEP(chain->state() == gpu::target_state::ready);
      auto actual = chain->configuration().value();
      CHECK_STEP(actual.color.format == config.color.format && actual.mode == config.mode);
      CHECK_STEP(actual.pixels.width && actual.pixels.height);
#ifdef GPU_TEST_XCB
      CHECK_STEP(actual.pixels.width == config.pixels.width &&
                 actual.pixels.height == config.pixels.height);
#endif
#if CAORS_PLATFORM_WEB
      CHECK_STEP(actual.pixels.width == config.pixels.width &&
                 EM_ASM_INT({ return document.querySelector('#right').width; }) ==
                     static_cast<int>(actual.pixels.width));
#endif
      auto got = chain->try_acquire();
      if (got.failed()) {
        CHECK_STEP(got.error().issue == gpu::acquire_issue::not_ready);
        return false;
      }
      auto image = std::move(got).value();
      auto ref = image.view();
      CHECK_STEP(owner.contains(ref) && !peer.contains(ref));
      CHECK_STEP(chain->try_acquire().error().issue == gpu::acquire_issue::not_ready);
      auto encoder = owner.create_command_encoder().value();
      CHECK_STEP(encoder.begin_render_pass(ref, gpu::attachment_load::load).failed());
      CHECK_STEP(
          encoder.begin_render_pass(ref, gpu::attachment_load::clear, {}, {}, "Pair second").ok());
      GRANIT_GPU_MARKER(encoder, "Second marker");
      CHECK_STEP(encoder.end_pass().ok());
      CHECK_STEP(encoder.begin_render_pass(ref, gpu::attachment_load::load).ok());
      CHECK_STEP(encoder.end_pass().ok());
      auto cmd = std::move(encoder).finish().value();
      auto q = owner.default_queue();
      if (pass == 1) {
        auto bad = config;
        bad.mode = static_cast<gpu::present_mode>(255);
        CHECK_STEP(chain->request_reconfigure(bad).failed() && chain->configuration().ok());
        auto paused = config;
        paused.pixels.width = 0;
        CHECK_STEP(chain->request_reconfigure(paused).ok());
        CHECK_STEP(chain->configuration().failed() && chain->request_reconfigure(config).failed());
        CHECK_STEP(image.empty() && !owner.contains(ref));
        auto refused = q.submit(cmd);
        CHECK_STEP(refused.issue == gpu::submit_issue::expired_image && cmd.empty());
      } else {
#if CAORS_PLATFORM_WEB
        if (!tested_expiry) {
          tested_expiry = true;
          expired.emplace(std::move(image));
          stale.emplace(std::move(cmd));
          return false;
        }
#endif
        auto receipt = q.submit(cmd);
        CHECK_STEP(receipt.status == gpu::submit_status::accepted && receipt.observer);
        auto point = receipt.observer->point();
        if (!cancelled) {
          cancelled = true;
          image.cancel();
          image.cancel();
          CHECK_STEP(image.empty());
          previous = point;
          return false;
        }
        auto wrong = chain->present(image, *previous);
        CHECK_STEP(wrong.disposition == gpu::present_disposition::retained &&
                   wrong.error.failed() && !image.empty());
        auto result = chain->present(image, point);
        CHECK_STEP(result.error.ok() && image.empty() && !owner.contains(ref));
#if CAORS_PLATFORM_WEB
        CHECK_STEP(result.disposition == gpu::present_disposition::consumed);
#else
        CHECK_STEP(result.disposition == gpu::present_disposition::queued);
#endif
        CHECK_STEP(chain->present(image, point).error.failed());
        previous = point;
        if (++presented < 6) {
          if (presented == 3 || result.state == gpu::target_state::outdated)
            CHECK_STEP(chain->request_reconfigure(config).ok());
          return false;
        }
        std::puts("multi-window-ok");
        std::puts("swapchain-ok");
      }
    }
    ++pass;
    return false;
  }
  void release() {
    if (!left)
      return;
    CHECK_STEP(left_chain && left_chain->close_status().drained() && detached);
    CHECK_STEP(chain && chain->close_status().drained());
    CHECK_STEP(left->close_status().drained() && right->close_status().drained());
#ifdef GPU_TEST_SDL3
    CHECK_STEP(!windows[0] && SDL_GetWindowID(windows[1]));
    SDL_DestroyWindow(windows[1]);
    SDL_Quit();
    std::puts("sdl-borrow-ok");
#elif CAORS_PLATFORM_WINDOWS
    CHECK_STEP(!windows[0] && IsWindow(windows[1]) && DestroyWindow(windows[1]));
#elif defined(GPU_TEST_XCB)
    CHECK_STEP(!windows[0] && windows[1]);
    destroy_window(1);
    connection.reset();
    std::puts("xcb-borrow-ok");
#elif CAORS_PLATFORM_WEB
    CHECK_STEP(EM_ASM_INT({ return document.querySelector('#right').isConnected; }));
#endif
    std::puts("surface-pair-ok");
  }
};
