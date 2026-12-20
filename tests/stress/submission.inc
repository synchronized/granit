// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

// 每批复用同一附件，提交前释放所有公开身份。第九条命令必须等待容量再提交。
struct stress_case {
  static constexpr unsigned capacity = 8;
  unsigned batches{}, completed{}, side{};
  enum class stage { allocate, texture, view, collect, retire } state{};
  gpu::texture_request image;
  gpu::texture_view_request view;
  gpu::command_buffer retry;
  std::array<std::optional<gpu::readback>, capacity + 1> reads;
  std::uint64_t peak_resources{}, peak_readback{};
  using clock = std::chrono::steady_clock;
  clock::time_point deadline{};

  void sample(const gpu::device& device) {
    auto stats = device.memory_usage().value();
    CHECK_STEP(stats.resources.in_flight && stats.readback.in_flight);
    if (stats.resources.backing > peak_resources)
      peak_resources = stats.resources.backing;
    if (stats.readback.backing > peak_readback)
      peak_readback = stats.readback.backing;
  }

  bool tick(const gpu::device& device) {
    CHECK_STEP(device.error().ok());
    if (state != stage::allocate)
      CHECK_STEP(clock::now() < deadline);
    auto queue = device.default_queue();
    switch (state) {
    case stage::allocate:
      deadline = clock::now() + std::chrono::seconds(30);
      side = completed % 2 ? 32 : 16;
      image = device.request_texture(
          {side, side, 1, 1, gpu::texture_format::rgba8_unorm,
           gpu::texture_usage::render_attachment | gpu::texture_usage::copy_src});
      state = stage::texture;
      break;
    case stage::texture: {
      auto result = image.try_take();
      if (!result)
        break;
      CHECK_STEP(result->ok());
      view = device.request_texture_view(result->value().ref());
      state = stage::view;
      break;
    }
    case stage::view: {
      auto result = view.try_take();
      if (!result)
        break;
      CHECK_STEP(result->ok());
      auto target = result->value().ref();
      std::array<gpu::command_buffer, capacity + 1> commands;
      for (auto& cmd : commands) {
        auto encoder = device.create_command_encoder().value();
        CHECK_STEP(encoder.begin_render_pass(target).ok());
        CHECK_STEP(encoder.end_pass().ok());
        CHECK_STEP(encoder.read_texture(target).ok());
        cmd = std::move(encoder).finish().value();
      }
      result.reset();
      CHECK_STEP(!device.contains(target));
      for (unsigned i = 0; i < capacity; ++i) {
        auto receipt = queue.submit(commands[i]);
        CHECK_STEP(receipt.status == gpu::submit_status::accepted && receipt.download);
        reads[i] = receipt.download;
      }
      retry = std::move(commands.back());
      auto full = queue.submit(retry);
      CHECK_STEP(full.status == gpu::submit_status::rejected_reusable &&
                 full.issue == gpu::submit_issue::capacity && !retry.empty());
      sample(device);
      if (completed == batches) {
        // 额外一批在队列满载时放弃回读和未接纳命令，立即请求关闭。
        for (auto& read : reads)
          read.reset();
        retry.reset();
        sample(device);
        std::printf("stress-close in-flight=%u\n", capacity);
        return true;
      }
      state = stage::collect;
      break;
    }
    case stage::collect: {
      bool pending = false;
      for (auto& read : reads) {
        if (!read)
          continue;
        auto result = read->status();
        if (!result) {
          pending = true;
          continue;
        }
        CHECK_STEP(result->ok());
        auto& data = result->value();
        CHECK_STEP(data.width == side && data.height == side &&
                   data.bytes.view().size() == side * side * 4);
        for (auto byte : data.bytes.view())
          CHECK_STEP(byte == std::byte{});
        read.reset();
      }
      if (pending)
        break;
      if (!retry.empty()) {
        auto receipt = queue.submit(retry);
        if (receipt.issue == gpu::submit_issue::capacity) {
          CHECK_STEP(receipt.status == gpu::submit_status::rejected_reusable);
          break;
        }
        CHECK_STEP(receipt.status == gpu::submit_status::accepted && receipt.download &&
                   retry.empty());
        reads.back() = receipt.download;
        sample(device);
        break;
      }
      state = stage::retire;
      break;
    }
    case stage::retire: {
      auto stats = device.memory_usage().value();
      for (auto account : {stats.resources, stats.readback, stats.staging})
        if (account.backing || account.in_flight || account.logical)
          return false;
      ++completed;
      if (completed % 256 == 0) {
        std::printf("stress batches=%u submissions=%u peak_resources=%llu peak_readback=%llu\n",
                    completed, completed * (capacity + 1),
                    static_cast<unsigned long long>(peak_resources),
                    static_cast<unsigned long long>(peak_readback));
        std::fflush(stdout);
      }
      state = stage::allocate;
      break;
    }
    }
    return false;
  }
};
