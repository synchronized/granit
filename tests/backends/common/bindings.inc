// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

struct binding_case {
  gpu::sampler_request compare_request;
  gpu::sampler comparison;
  gpu::texture_view_request view_request;
  gpu::texture_view view;
  gpu::sampler_request sampler_request;
  gpu::sampler sampler;
  gpu::buffer_request buffer_request;
  gpu::buffer buffer;
  gpu::bind_group_layout_request first_request, second_request;
  gpu::bind_group_layout first, second;
  gpu::bind_group_request graphics_request, compute_request;
  gpu::bind_group graphics, compute;
  gpu::pipeline_layout_request pipeline_request;
  gpu::pipeline_layout pipeline;
  std::uint64_t uniform_offset{};
  void start(gpu::device& device) {
    auto limits = device.binding_limits();
    CHECK_STEP(limits.max_groups >= 2 && limits.max_bindings_per_group > 3);
    CHECK_STEP(limits.max_uniform_binding_size >= 64 && limits.max_storage_binding_size >= 512);
    CHECK_STEP(limits.uniform_offset_alignment && limits.storage_offset_alignment);
    uniform_offset = limits.uniform_offset_alignment;
    gpu::binding_layout fields[] = {
        {3, gpu::binding_kind::texture_2d, gpu::shader_stage::fragment},
        {0, gpu::binding_kind::uniform_buffer, gpu::shader_stage::vertex, 64, true},
        {1, gpu::binding_kind::sampler, gpu::shader_stage::fragment}};
    first_request = device.request_bind_group_layout(fields);
    fields[0].binding = 0;
    auto duplicate = device.request_bind_group_layout(fields).try_take();
    CHECK_STEP(duplicate && duplicate->failed());
    gpu::binding_layout storage[] = {
        {0, gpu::binding_kind::storage_buffer, gpu::shader_stage::compute, 16}};
    second_request = device.request_bind_group_layout(storage);
    sampler_request = device.request_sampler();
    compare_request = device.request_sampler({.compare = gpu::compare_mode::less_equal});
    CHECK_STEP(device.request_sampler({.compare = static_cast<gpu::compare_mode>(255)})
                   .try_take()
                   ->failed());
    buffer_request = device.request_buffer(
        {512 + uniform_offset, gpu::buffer_usage::uniform | gpu::buffer_usage::storage});
  }
  bool bind(gpu::device& device, gpu::device& peer) {
    if (!collect(compare_request, comparison) || !collect(first_request, first) ||
        !collect(second_request, second) || !collect(sampler_request, sampler) ||
        !collect(buffer_request, buffer) || !collect(view_request, view))
      return false;
    gpu::binding entries[] = {
        {1, sampler.ref()}, {3, view.ref()}, {0, buffer.ref(), uniform_offset, 64}};
    CHECK_STEP(peer.request_bind_group(first.ref(), entries).try_take()->failed());
    CHECK_STEP(device.request_bind_group(first.ref(), {}).try_take()->failed());
    entries[0] = {1, comparison.ref()};
    CHECK_STEP(device.request_bind_group(first.ref(), entries).try_take()->failed());
    comparison.reset();
    entries[0] = {1, sampler.ref()};
    graphics_request = device.request_bind_group(first.ref(), entries);
    if (uniform_offset > 1) {
      entries[2] = {0, buffer.ref(), uniform_offset - 1, 64};
      CHECK_STEP(device.request_bind_group(first.ref(), entries).try_take()->failed());
    }
    entries[2] = {0, buffer.ref(), 0, 32};
    CHECK_STEP(device.request_bind_group(first.ref(), entries).try_take()->failed());
    gpu::binding storage[] = {{0, buffer.ref(), 0, 512}};
    compute_request = device.request_bind_group(second.ref(), storage);
    gpu::bind_group_layout_ref groups[] = {first.ref(), second.ref()};
    gpu::shader_binding required[] = {
        {1, 0, gpu::binding_kind::storage_buffer, gpu::shader_stage::compute, 16}};
    pipeline_request = device.request_pipeline_layout(groups, required);
    std::swap(groups[0], groups[1]);
    auto wrong = device.request_pipeline_layout(groups, required).try_take();
    CHECK_STEP(wrong && wrong->failed() &&
               wrong->error().stage == gpu::request_stage::pipeline_layout);
    buffer.reset();
    CHECK_STEP(device.request_bind_group(second.ref(), storage).try_take()->failed());
    sampler.reset();
    view.reset();
    first.reset();
    second.reset();
    return true;
  }
  bool done(gpu::device& device, gpu::device& peer) {
    if (!collect(graphics_request, graphics) || !collect(compute_request, compute) ||
        !collect(pipeline_request, pipeline))
      return false;
    CHECK_STEP(device.contains(graphics.ref()) && !peer.contains(graphics.ref()));
    CHECK_STEP(device.contains(compute.ref()) && !peer.contains(pipeline.ref()));
    graphics.reset();
    compute.reset();
    CHECK_STEP(device.contains(pipeline.ref()));
    pipeline.reset();
    return true;
  }
};
