// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

struct pipeline_case {
  std::optional<gpu::capture_id> capture;
  bool measured(gpu::device& d) {
    if (!capture)
      return true;
    auto stats = d.profiling_statistics();
    if (stats.pending_scopes)
      return false;
    CHECK_STEP(!stats.capturing && !stats.invalid_samples && !stats.discarded_samples);
    CHECK_STEP(d.collect_profiles({}).has_more);
    gpu::profile_sample out[16];
    auto batch = d.collect_profiles(out);
    CHECK_STEP(!batch.has_more && batch.count == stats.accepted_scopes);
    unsigned render_count{}, compute_count{};
    for (std::size_t i = 0; i < batch.count; ++i) {
      auto& s = out[i];
      CHECK_STEP(s.capture == *capture && s.duration && s.submission);
#ifdef CAORS_PROFILE_TRACY
      // 横轴是发布时刻。每个真实通道只发布一次，不对无效样本补零。
      if (s.kind == gpu::profile_kind::render) {
        CAORS_PROFILE_PLOT("GPU Render (ns)", s.duration->count());
      } else if (s.kind == gpu::profile_kind::compute) {
        CAORS_PROFILE_PLOT("GPU Compute (ns)", s.duration->count());
      }
#endif
      if (s.kind == gpu::profile_kind::render)
        ++render_count;
      if (s.kind == gpu::profile_kind::compute)
        ++compute_count;
      std::printf("gpu-duration %s %lld ns\n", s.name.data(),
                  static_cast<long long>(s.duration->count()));
    }
    CHECK_STEP(render_count == 5 && compute_count == 1);
    CHECK_STEP(!d.collect_profiles(out).count);
    std::puts("gpu-timestamps-ok");
    capture.reset();
    return true;
  }
  std::optional<gpu::readback> pixels, values, sampled;
  gpu::buffer_request tint_request;
  gpu::buffer tint;
  gpu::sampler_request filter_request;
  gpu::sampler filter;
  gpu::bind_group_layout_request inputs_request, reordered_request;
  gpu::bind_group_layout inputs, reordered;
  gpu::pipeline_layout_request equivalent_request;
  gpu::pipeline_layout equivalent;
  gpu::bind_group_request sampling_requests[2];
  gpu::bind_group sampling[2];
  caors::shared_byte_buffer saved;
  bool verified() {
    auto image = pixels->status();
    auto result = values->status();
    auto second = sampled->status();
    if (!image || !result || !second)
      return false;
    CHECK_STEP(image->ok() && result->ok());
    auto& data = image->value();
    CHECK_STEP(data.width == 32 && data.height == 16 && data.bytes.view().size() == 32 * 16 * 4);
    auto pixel = [&](unsigned x, unsigned y) {
      std::array<std::byte, 4> color{};
      std::memcpy(color.data(), data.bytes.view().data() + 4 * (y * 32 + x), 4);
      return color;
    };
    std::array<std::byte, 4> red{std::byte{255}, {}, {}, std::byte{255}}, black{};
    if (format == gpu::texture_format::bgra8_unorm)
      std::swap(red[0], red[2]);
    CHECK_STEP(pixel(8, 12) == red && pixel(8, 3) == black && pixel(31, 15) == black);
    // 镜像斜面只覆盖右侧采样点。深度斜率为 1/32，偏移 4 倍后从第 20 列通过，
    // 钳制在 1/32 后从第 23 列通过。两次均不写深度，与清除值 0.75 比较。
    auto blue = red;
    std::swap(blue[0], blue[2]);
    CHECK_STEP(pixel(18, 8) == black && pixel(21, 8) == blue);
    CHECK_STEP(pixel(23, 8) == (has_clamp ? red : blue));
    std::puts(has_clamp ? "raster-slope-clamp-ok" : "raster-slope-ok");
    CHECK_STEP(second->ok() && second->value().bytes.view().size() == 32 * 16 * 4);
    auto green = second->value().bytes.view().subspan(4 * (12 * 32 + 8), 4);
    CHECK_STEP(green[0] == std::byte{} && green[1] == std::byte{255} && green[2] == std::byte{} &&
               green[3] == std::byte{255});
    sampled.reset();
    saved = result->value().bytes;
    CHECK_STEP(saved.view().size() == 48);
    std::uint32_t words[12]{};
    std::memcpy(words, saved.view().data(), sizeof words);
    for (unsigned i = 0; i < 8; ++i)
      CHECK_STEP(words[i] == (i + 7) * 3 + i % 4 + (i / 4) * 2);
    for (unsigned i = 8; i < 12; ++i)
      CHECK_STEP(words[i] == i + 7);
    visible.reset();
    hidden.reset();
    pixels.reset();
    values.reset();
    return true;
  }
  gpu::buffer_request allocating;
  gpu::buffer storage;
  gpu::bind_group_request binding_request;
  gpu::bind_group binding;
  gpu::texture_view_request colors[2];
  gpu::texture_view targets[2];
  gpu::shader_reflection reflected;
  gpu::shader_module_request vs, fs, cs, peer_cs;
  gpu::shader_module peer_compute;
  gpu::shader_module vertex, fragment, compute;
  gpu::bind_group_layout_request group_requests[2];
  gpu::bind_group_layout groups[2];
  gpu::pipeline_layout_request layouts[3];
  gpu::pipeline_layout owners[3];
  gpu::compute_pipeline_request valid, duplicate, rejected[5];
  gpu::texture_format format{};
  gpu::graphics_pipeline_request draw, duplicate_draw, wrong_draw;
  gpu::texture_request depth_request;
  gpu::texture depth;
  gpu::texture_view_request depth_view_request;
  gpu::texture_view depth_view;
  gpu::graphics_pipeline_request visible_request, hidden_request, bias_request;
  gpu::graphics_pipeline visible, hidden, biased;
  gpu::shader_module_request mirrored_request;
  gpu::shader_module mirrored;
  gpu::graphics_pipeline_request slope_request, clamp_request;
  gpu::graphics_pipeline slope, clamped;
  bool has_clamp{};
  gpu::graphics_pipeline mismatch;
  gpu::graphics_pipeline graphics, extra_graphics;
  gpu::compute_pipeline kernel, extra_kernel, empty_kernel;
  gpu::shader_module_request simple;
  gpu::shader_module simple_shader;
  std::uint32_t tint_offset[1]{}, storage_offset{};
  gpu::bind_group_layout_request dynamic_request;
  gpu::bind_group_layout dynamic_group;
  gpu::pipeline_layout_request extra[3];
  gpu::pipeline_layout additional[3];
  gpu::compute_pipeline_request unbound;
  unsigned checked{};
  void start(gpu::device& d, gpu::device& peer) {
    depth_request = d.request_texture(
        {32, 16, 1, 1, gpu::texture_format::depth32_float, gpu::texture_usage::render_attachment});
    auto draw_program = portable::program("distant");
    simple = d.request_shader_module(portable::program("empty")->compute->code);
    mirrored_request = d.request_shader_module(portable::program("mirrored_slope")->vertex->code);
    vs = d.request_shader_module(draw_program->vertex->code);
    fs = d.request_shader_module(draw_program->fragment->code);
    auto* selected = portable::program("dynamic")->compute;
    CHECK_STEP(selected);
    reflected = selected->reflection;
    CHECK_STEP(d.check_shader_bindings(reflected.entries()).ok());
    cs = d.request_shader_module(selected->code);
    CHECK_STEP(peer.check_shader_bindings(reflected.entries()).ok());
    peer_cs = peer.request_shader_module(selected->code);
    gpu::binding_layout field[] = {
        {0, gpu::binding_kind::uniform_buffer, gpu::shader_stage::compute, 16, true}};
    dynamic_request = d.request_bind_group_layout(field);
    auto limits = d.binding_limits();
    tint_offset[0] = static_cast<std::uint32_t>(limits.uniform_offset_alignment) * 16;
    storage_offset = static_cast<std::uint32_t>(limits.storage_offset_alignment) * 16;
    tint_request = d.request_buffer(
        {tint_offset[0] + 16, gpu::buffer_usage::uniform | gpu::buffer_usage::copy_dst});
    filter_request = d.request_sampler();
    gpu::binding_layout fields[] = {
        {0, gpu::binding_kind::uniform_buffer, gpu::shader_stage::fragment, 16, true},
        {1, gpu::binding_kind::texture_2d, gpu::shader_stage::fragment},
        {2, gpu::binding_kind::sampler, gpu::shader_stage::fragment}};
    auto abandoned = d.request_bind_group_layout(fields);
    inputs_request = d.request_bind_group_layout(fields);
    std::swap(fields[0], fields[2]);
    reordered_request = d.request_bind_group_layout(fields);
    abandoned.cancel();
    allocating = d.request_buffer({storage_offset + 48, gpu::buffer_usage::storage |
                                                            gpu::buffer_usage::copy_dst |
                                                            gpu::buffer_usage::copy_src});
    for (unsigned i = 0; i < 2; ++i) {
      gpu::binding_layout fields[] = {
          {3, gpu::binding_kind::uniform_buffer, gpu::shader_stage::compute, 16, true},
          {0, gpu::binding_kind::storage_buffer, gpu::shader_stage::compute, 16u >> i, true}};
      group_requests[i] = d.request_bind_group_layout(fields);
    }
  }
  bool prepare(gpu::device& d) {
    for (unsigned i = 0; i < 2; ++i)
      if (!collect(group_requests[i], groups[i]))
        return false;
    if (!collect(inputs_request, inputs) || !collect(reordered_request, reordered) ||
        !collect(tint_request, tint) || !collect(filter_request, filter) ||
        !collect(colors[0], targets[0]) || !collect(colors[1], targets[1]))
      return false;
    if (!collect(dynamic_request, dynamic_group) || !collect(allocating, storage))
      return false;
    if (!collect(depth_request, depth))
      return false;
    depth_view_request = d.request_texture_view(depth.ref());
    gpu::binding entries[] = {{3, tint.ref(), tint_offset[0], 16}, {0, storage.ref(), 0, 32}};
    gpu::bind_group_layout_ref two[] = {groups[0].ref(), groups[1].ref()},
                               dyn[] = {dynamic_group.ref()};
    extra[0] = d.request_pipeline_layout({});
    extra[1] = d.request_pipeline_layout(two);
    extra[2] = d.request_pipeline_layout(dyn);
    dynamic_group.reset();
    binding_request = d.request_bind_group(groups[0].ref(), entries);
    for (unsigned i = 0; i < 2; ++i) {
      gpu::bind_group_layout_ref refs[] = {groups[i].ref()};
      auto* entry = reflected.find("main", gpu::shader_stage::compute);
      CHECK_STEP(entry && entry->members.front().stride == 16 && !entry->members.front().count);
      if (i == 1)
        CHECK_STEP(d.request_pipeline_layout(refs, entry->bindings).try_take()->failed());
      layouts[i] = i == 0 ? d.request_pipeline_layout(refs, entry->bindings)
                          : d.request_pipeline_layout(refs);
      groups[i].reset();
    }
    for (unsigned i = 0; i < 2; ++i) {
      gpu::binding declared[] = {
          {0, tint.ref(), 0, 16}, {1, targets[1 - i].ref()}, {2, filter.ref()}};
      sampling_requests[i] = d.request_bind_group(inputs.ref(), declared);
    }
    filter.reset();
    // 绑定组与实际绘制的管线分别使用顺序不同的等价布局。
    gpu::bind_group_layout_ref refs[] = {inputs.ref(), inputs.ref()};
    equivalent_request = d.request_pipeline_layout(refs);
    auto stale = inputs.ref();
    CHECK_STEP(stale != reordered.ref());
    inputs.reset();
    CHECK_STEP(!d.contains(stale) && d.contains(reordered.ref()));
    CHECK_STEP(d.request_pipeline_layout(refs).try_take()->failed());
    refs[0] = refs[1] = reordered.ref();
    layouts[2] = d.request_pipeline_layout(refs);
    reordered.reset();
    return true;
  }
  bool create(gpu::device& d, gpu::device& peer) {
    if (!collect(mirrored_request, mirrored))
      return false;
    if (!collect(vs, vertex) || !collect(fs, fragment) || !collect(cs, compute))
      return false;
    for (unsigned i = 0; i < 3; ++i)
      if (!collect(layouts[i], owners[i]))
        return false;
    if (!collect(simple, simple_shader))
      return false;
    for (unsigned i = 0; i < 3; ++i)
      if (!collect(extra[i], additional[i]))
        return false;
    if (!collect(equivalent_request, equivalent))
      return false;
    if (!collect(peer_cs, peer_compute))
      return false;
    // 两个请求共享已释放的 CPU 库输入，模块身份和释放仍各自归属设备。
    const auto peer_id = peer_compute.ref();
    CHECK_STEP(peer.contains(peer_id) && !d.contains(peer_id));
    CHECK_STEP(d.contains(compute.ref()) && !peer.contains(compute.ref()));
    peer_compute.reset();
    CHECK_STEP(!peer.contains(peer_id) && d.contains(compute.ref()));
    auto stale = equivalent.ref();
    CHECK_STEP(stale != owners[2].ref());
    equivalent.reset();
    CHECK_STEP(!d.contains(stale) && d.contains(owners[2].ref()));
    auto layout = owners[0].ref();
    std::string name = "main";
    gpu::shader_entry entry{compute.ref(), name};
    CHECK_STEP(peer.request_compute_pipeline(layout, entry).try_take()->failed());
    CHECK_STEP(d.request_compute_pipeline(layout, {compute.ref(), std::string_view("main\0x", 6)})
                   .try_take()
                   ->failed());
    rejected[0] = d.request_compute_pipeline(layout, {vertex.ref(), name});
    rejected[1] = d.request_compute_pipeline(layout, {compute.ref(), "missing"});
    rejected[2] = d.request_compute_pipeline(owners[1].ref(), entry);
    rejected[3] = d.request_compute_pipeline(additional[0].ref(), entry);
    rejected[4] = d.request_compute_pipeline(additional[2].ref(), entry);
    for (auto ref : {additional[1].ref(), owners[2].ref()}) {
      auto bad = d.request_compute_pipeline(ref, entry).try_take();
      CHECK_STEP(bad && bad->failed() &&
                 bad->error().reason.code() == caors::make_error_code(caors::errc::unsupported));
    }
    unbound = d.request_compute_pipeline(additional[0].ref(), {simple_shader.ref(), name});
    for (auto& item : additional)
      item.reset();
    simple_shader.reset();
    auto cancelled = d.request_compute_pipeline(layout, entry);
    cancelled.cancel();
    CHECK_STEP(cancelled.try_take()->failed());
    valid = d.request_compute_pipeline(layout, entry, gpu::pipeline_use::warmup);
    duplicate = d.request_compute_pipeline(layout, entry);
    gpu::graphics_pipeline_desc desc{owners[2].ref(), {vertex.ref(), name}, {fragment.ref(), name}};
    auto writable = desc;
    writable.layout = layout;
    auto bad_graphics = d.request_graphics_pipeline(writable).try_take();
    CHECK_STEP(bad_graphics && bad_graphics->failed() &&
               bad_graphics->error().reason.code() ==
                   caors::make_error_code(caors::errc::unsupported));
    desc.color = format == gpu::texture_format::rgba8_unorm ? gpu::texture_format::bgra8_unorm
                                                            : gpu::texture_format::rgba8_unorm;
    wrong_draw = d.request_graphics_pipeline(desc);
    desc.color = format;
    draw = d.request_graphics_pipeline(desc, gpu::pipeline_use::normal, "Viewer triangle");
    duplicate_draw = d.request_graphics_pipeline(desc, gpu::pipeline_use::warmup, "Alias");
    desc.raster.cull = gpu::cull_mode::back;
    visible_request = d.request_graphics_pipeline(desc);
    desc.raster.front = gpu::front_face::clockwise;
    hidden_request = d.request_graphics_pipeline(desc);
    desc.raster.bias = {1, 1.5f, 0};
    auto no_depth = d.request_graphics_pipeline(desc).try_take();
    CHECK_STEP(no_depth && no_depth->failed() &&
               no_depth->error().reason.code() ==
                   caors::make_error_code(caors::errc::invalid_argument));
    desc.raster.front = gpu::front_face::counter_clockwise;
    desc.depth = {gpu::compare_mode::less_equal, true};
    if (d.pipeline_limits().depth_bias_clamp)
      desc.raster.bias.clamp = 0.25f;
    bias_request = d.request_graphics_pipeline(desc);
    desc.vertex.module = mirrored.ref();
    desc.depth = {gpu::compare_mode::greater, false};
    desc.raster.front = gpu::front_face::clockwise;
    desc.raster.bias = {0, 4, 0};
    slope_request = d.request_graphics_pipeline(desc);
    has_clamp = d.pipeline_limits().depth_bias_clamp;
    if (has_clamp) {
      desc.raster.bias.clamp = 1.0f / 32;
      clamp_request = d.request_graphics_pipeline(desc);
    }
    desc.samples = 4;
    CHECK_STEP(d.request_graphics_pipeline(desc).try_take()->failed());
    mirrored.reset();
    name[0] = 'X';
    for (auto& owner : owners)
      owner.reset();
    vertex.reset();
    fragment.reset();
    compute.reset();
    return true;
  }
  bool done(gpu::device& d, gpu::device& peer) {
    while (checked < 5) {
      auto value = rejected[checked].try_take();
      if (!value)
        return false;
      CHECK_STEP(value->failed() && value->error().stage == gpu::request_stage::compute_pipeline);
      ++checked;
    }
    if (!collect(sampling_requests[0], sampling[0]) ||
        !collect(sampling_requests[1], sampling[1]) || !collect(binding_request, binding))
      return false;
    if (!collect(slope_request, slope) || (has_clamp && !collect(clamp_request, clamped)))
      return false;
    if (!collect(depth_view_request, depth_view))
      return false;
    if (!collect(visible_request, visible) || !collect(hidden_request, hidden) ||
        !collect(bias_request, biased))
      return false;
    if (!collect(unbound, empty_kernel) || !collect(valid, kernel) || !collect(draw, graphics) ||
        !collect(wrong_draw, mismatch) || !collect(duplicate, extra_kernel) ||
        !collect(duplicate_draw, extra_graphics))
      return false;
    if (d.pipeline_limits().driver_cache) {
      auto snapshot = d.export_driver_cache();
      CHECK_STEP(snapshot.ok());
      auto bytes = snapshot.value().view();
      CHECK_STEP(!bytes.empty() && d.import_driver_cache(bytes).ok());
      if (peer.pipeline_limits().driver_cache) {
        // 两次适配器选择可能落在不同物理设备上。
        auto merged = peer.import_driver_cache(bytes);
        CHECK_STEP(merged.ok() ||
                   merged.error().code() == caors::make_error_code(caors::errc::invalid_argument));
        if (merged.ok())
          std::puts("driver-cache-peer-ok");
      }
      std::puts("driver-cache-ok");
    } else {
      auto unavailable = d.export_driver_cache();
      CHECK_STEP(unavailable.failed() &&
                 unavailable.error().code() == caors::make_error_code(caors::errc::unsupported));
      std::puts("driver-cache-unavailable");
    }
    auto stale_kernel = extra_kernel.ref();
    auto stale_graphics = extra_graphics.ref();
    CHECK_STEP(stale_kernel != kernel.ref() && stale_graphics != graphics.ref());
    extra_kernel.reset();
    extra_graphics.reset();
    CHECK_STEP(!d.contains(stale_kernel) && !d.contains(stale_graphics));
    CHECK_STEP(d.contains(kernel.ref()) && !peer.contains(kernel.ref()));
    CHECK_STEP(d.contains(graphics.ref()) && !peer.contains(graphics.ref()));
    auto q = d.default_queue();
    auto target = targets[0].ref();
    auto bad = peer.create_command_encoder().value();
    CHECK_STEP(bad.begin_render_pass(target).failed());
    auto incomplete = d.create_command_encoder().value();
    CHECK_STEP(incomplete.begin_render_pass(target).ok());
    CHECK_STEP(std::move(incomplete).finish().failed());
    auto capabilities = d.profiling_capabilities();
    auto started = d.start_profiling();
    if (capabilities.render && capabilities.compute) {
      CHECK_STEP(started.ok());
      capture = started.value();
      CHECK_STEP(d.start_profiling().failed());
      CHECK_STEP(!peer.stop_profiling(*capture));
    } else {
      CHECK_STEP(started.failed());
      std::puts("gpu-timestamps-unsupported");
    }
    auto render = [&](gpu::texture_view_ref view, gpu::attachment_load load) {
      auto encoder = d.create_command_encoder().value();
      CHECK_STEP(encoder.draw(graphics.ref(), 3).failed());
      auto i = view == target ? 0 : 1;
      CHECK_STEP(encoder.begin_render_pass(view, load, sampling[1 - i].ref()).failed());
      {
        GRANIT_GPU_SCOPE(encoder, "draw group");
        CHECK_STEP(encoder.insert_debug_marker("prepare").ok());
        // 第二组也必须排除附件别名。合法时两组复用同一视图，只转换一次。
        gpu::bind_group_ref groups[] = {sampling[i].ref(), sampling[1 - i].ref()};
        CHECK_STEP(encoder.begin_render_pass(view, load, groups).failed());
        groups[1] = sampling[i].ref();
        CHECK_STEP(encoder.begin_render_pass(view, load, groups).ok());
        CHECK_STEP(encoder.insert_debug_marker("draw").ok());
        CHECK_STEP(encoder.begin_compute_pass().failed());
        CHECK_STEP(encoder.clear_buffer(storage.ref(), 0, 16).failed());
        CHECK_STEP(encoder.dispatch(kernel.ref(), binding.ref(), 1).failed());
        CHECK_STEP(encoder.draw(mismatch.ref(), 3, tint_offset).failed());
        CHECK_STEP(encoder.draw(graphics.ref(), 3).failed());
        CHECK_STEP(encoder.draw(graphics.ref(), 3, tint_offset).failed());
        std::uint32_t offsets[]{0, tint_offset[0] * 2};
        CHECK_STEP(encoder.draw(graphics.ref(), 3, offsets).failed());
        offsets[1] = 0;
        offsets[0] = tint_offset[0] * 2;
        CHECK_STEP(encoder.draw(graphics.ref(), 3, offsets).failed());
        offsets[0] = 0;
        CHECK_STEP(encoder.draw(graphics.ref(), 3, offsets).ok());
        // 逆时针三角形覆盖红色。只改变正面绕序后，蓝色绘制必须被剔除。
        offsets[0] = tint_offset[0];
        CHECK_STEP(encoder.draw(visible.ref(), 3, offsets).ok());
        offsets[0] = 0;
        CHECK_STEP(encoder.draw(hidden.ref(), 3, offsets).ok());
        CHECK_STEP(encoder.end_pass().ok());
        CHECK_STEP(encoder.end_pass().failed());
        if (load == gpu::attachment_load::load) {
          // distant 的深度恰为 0.75。正偏移使蓝色片元无法通过小于等于测试。
          CHECK_STEP(encoder
                         .begin_render_pass(view, load, groups,
                                            {depth_view.ref(), gpu::attachment_load::clear, 0.75f})
                         .ok());
          CHECK_STEP(encoder.draw(biased.ref(), 3, offsets).ok());
          CHECK_STEP(encoder.draw(slope.ref(), 3, offsets).ok());
          if (has_clamp) {
            offsets[0] = tint_offset[0];
            CHECK_STEP(encoder.draw(clamped.ref(), 3, offsets).ok());
          }
          CHECK_STEP(encoder.end_pass().ok());
        }
      }
      CHECK_STEP(encoder.draw(graphics.ref(), 3).failed());
      CHECK_STEP(encoder.read_texture(view).ok());
      CHECK_STEP(encoder.read_texture(view).failed());
      return std::move(encoder).finish().value();
    };
    auto read = render(target, gpu::attachment_load::load);
    biased.reset();
    slope.reset();
    clamped.reset();
    depth_view.reset();
    depth.reset();
    auto init = d.create_command_encoder().value();
    const float red[]{1, 0, 0, 1};
    CHECK_STEP(init.upload_buffer(tint.ref(), tint_offset[0], std::as_bytes(std::span(red))).ok());
    auto fill = d.create_command_encoder().value();
    const float blue[]{0, 0, 1, 1};
    CHECK_STEP(fill.upload_buffer(tint.ref(), 0, std::as_bytes(std::span(blue))).ok());
    auto first_slice = std::move(fill).finish().value();
    tint.reset();
    CHECK_STEP(init.begin_render_pass(targets[1].ref()).ok());
    CHECK_STEP(init.draw(graphics.ref(), 3).failed());
    CHECK_STEP(init.end_pass().ok());
    auto unrelated = std::move(init).finish().value();
    auto sample = render(targets[1].ref(), gpu::attachment_load::clear);
    auto write = render(target, gpu::attachment_load::clear);
    if (format == gpu::texture_format::rgba8_unorm)
      sampling[0].reset();
    sampling[1].reset();
    targets[0].reset();
    targets[1].reset();
    if (format == gpu::texture_format::rgba8_unorm)
      graphics.reset();
    CHECK_STEP(q.submit(write).issue == gpu::submit_issue::uninitialized_read);
    CHECK_STEP(q.submit(unrelated).status == gpu::submit_status::accepted);
    // 第二次绘制已可读，第一次仍缺少基址处的蓝色常量。补写后重试同一命令。
    CHECK_STEP(q.submit(write).issue == gpu::submit_issue::uninitialized_read && !write.empty());
    CHECK_STEP(q.submit(first_slice).status == gpu::submit_status::accepted);
    CHECK_STEP(q.submit(read).issue == gpu::submit_issue::uninitialized_read && !read.empty());
    CHECK_STEP(q.submit(write).status == gpu::submit_status::accepted);
    pixels = q.submit(read).download;
    sampled = q.submit(sample).download;
    CHECK_STEP(sampled);
    CHECK_STEP(pixels && !pixels->status());
    auto encoder = d.create_command_encoder().value();
    CHECK_STEP(encoder.begin_compute_pass().ok());
    CHECK_STEP(encoder.insert_debug_marker("dispatch").ok());
    CHECK_STEP(encoder.begin_compute_pass().failed());
    auto caps = d.pipeline_limits();
    CHECK_STEP(caps.graphics && caps.max_bind_groups >= 4 && caps.dynamic_offsets);
    CHECK_STEP(encoder.dispatch(kernel.ref(), 1).failed());
    CHECK_STEP(encoder.dispatch(empty_kernel.ref(), binding.ref(), 1).failed());
    for (unsigned i = 0; i < 3; ++i) {
      CHECK_STEP(caps.max_workgroups[i] > 0);
      if (caps.max_workgroups[i] == UINT32_MAX)
        continue;
      unsigned counts[] = {1, 1, 1};
      counts[i] = caps.max_workgroups[i] + 1;
      CHECK_STEP(encoder.dispatch(empty_kernel.ref(), counts[0], counts[1], counts[2]).failed());
    }
    CHECK_STEP(encoder.dispatch(empty_kernel.ref(), 1).ok());
    empty_kernel.reset();
    CHECK_STEP(encoder.dispatch(kernel.ref(), binding.ref(), 1).failed());
    std::uint32_t offsets[]{0, storage_offset};
    CHECK_STEP(encoder.dispatch(kernel.ref(), binding.ref(), 1, 1, 1, offsets).failed());
    offsets[1] = 0;
    if (d.binding_limits().storage_offset_alignment > 1) {
      offsets[0] = 1;
      CHECK_STEP(encoder.dispatch(kernel.ref(), binding.ref(), 1, 1, 1, offsets).failed());
    }
    offsets[0] = storage_offset;
    CHECK_STEP(encoder.dispatch(kernel.ref(), binding.ref(), 1, 1, 1, offsets).ok());
    offsets[0] = 0;
    CHECK_STEP(encoder.end_pass().ok());
    CHECK_STEP(encoder.dispatch(kernel.ref(), binding.ref(), 1).failed());
    CHECK_STEP(encoder.read_buffer(storage.ref(), 2, 16).failed());
    CHECK_STEP(encoder.read_buffer(storage.ref(), storage_offset, 48).ok());
    auto dispatch = std::move(encoder).finish().value();
    binding.reset();
    kernel.reset();
    auto initialize = [&](unsigned base) {
      auto c = d.create_command_encoder().value();
      std::uint32_t input[]{7 + base / 4, 8 + base / 4};
      auto bytes = std::as_bytes(std::span(input));
      CHECK_STEP(c.upload_buffer(storage.ref(), storage_offset + base, bytes.first(7)).failed());
      if (base)
        CHECK_STEP(c.upload_buffer(storage.ref(), storage_offset + base,
                                   caors::shared_byte_buffer::copy(bytes))
                       .ok());
      else
        CHECK_STEP(c.upload_buffer(storage.ref(), storage_offset + base, bytes).ok());
      std::memset(input, 0, sizeof input);
      auto cmd = std::move(c).finish().value();
      CHECK_STEP(q.submit(cmd).status == gpu::submit_status::accepted);
    };
    // 前两个向量属于绑定，第三个向量紧邻范围末尾，用于检测越界写入。
    for (unsigned base = 40; base > 0; base -= 8)
      initialize(base);
    CHECK_STEP(q.submit(dispatch).issue == gpu::submit_issue::uninitialized_read);
    initialize(0);
    storage.reset();
    if (capture) {
      CHECK_STEP(d.stop_profiling(*capture));
      auto next = d.start_profiling();
      CHECK_STEP(next.ok() && !d.stop_profiling(*capture) && d.capturing());
      CHECK_STEP(d.stop_profiling(next.value()));
    }
    values = q.submit(dispatch).download;
    CHECK_STEP(values && !values->status());
    return true;
  }
};
