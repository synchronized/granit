// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

struct recording_case {
  std::optional<gpu::frame_context> frames;
  gpu::buffer_request a, b, limited, large_request, over_budget;
  gpu::buffer large;
  std::optional<gpu::readback> tail;
  static constexpr std::size_t large_size = 68 * 1024;
  gpu::buffer restricted;
  gpu::buffer src, dst;
  gpu::command_buffer held;
  std::optional<gpu::submission> completed;
  void start(gpu::device& d, gpu::device& peer) {
    gpu::buffer_desc desc{256, gpu::buffer_usage::copy_src | gpu::buffer_usage::copy_dst};
    limited = peer.request_buffer(desc);
    over_budget = peer.request_buffer({2 * 1024 * 1024, desc.usage});
    large_request = d.request_buffer({large_size, desc.usage});
    desc.memory = gpu::memory_intent::upload;
    a = d.request_buffer(desc);
    desc.memory = gpu::memory_intent::device;
    b = d.request_buffer(desc);
  }
  bool run(gpu::device& d, gpu::device& peer) {
    if (!collect(a, src) || !collect(b, dst) || !collect(limited, restricted))
      return false;
    if (!collect(large_request, large))
      return false;
    auto denied = over_budget.try_take();
    if (!denied)
      return false;
    CHECK_STEP(denied->failed() && denied->error().issue == gpu::request_issue::budget_limit);
    CHECK_STEP(denied->error().required > denied->error().available);
    CHECK_STEP(peer.effective_budget().value().staging == 0);
    auto limited_encoder = peer.create_command_encoder().value();
    std::byte tiny[4]{};
    auto blocked = limited_encoder.upload_buffer(restricted.ref(), 0, tiny);
    CHECK_STEP(blocked.failed() &&
               blocked.error().code() == caors::make_error_code(caors::errc::out_of_memory));
    CHECK_STEP(limited_encoder.read_buffer(restricted.ref(), 0, 4).failed());
    CHECK_STEP(limited_encoder.clear_buffer(restricted.ref(), 0, 4).ok());
    auto clear = std::move(limited_encoder).finish().value();
    CHECK_STEP(peer.default_queue().submit(clear).status == gpu::submit_status::accepted);
    auto refused = peer.create_upload_batch().value();
    CHECK_STEP(refused.upload_buffer(restricted.ref(), 0, tiny).error().issue ==
               gpu::transfer_issue::budget_limit);
    auto big = d.create_upload_batch().value();
    static std::array<std::byte, large_size> payload{};
    payload.back() = std::byte{73};
    CHECK_STEP(big.upload_buffer(large.ref(), 0, payload).ok());
    payload.back() = std::byte{};
    auto upload = std::move(big).finish().value();
    CHECK_STEP(d.default_queue().submit(upload).status == gpu::submit_status::accepted);
    auto check = d.create_command_encoder().value();
    CHECK_STEP(check.read_buffer(large.ref(), large_size - 4, 4).ok());
    auto big_cmd = std::move(check).finish().value();
    tail = d.default_queue().submit(big_cmd).download;
    CHECK_STEP(tail && d.memory_usage().value().staging.in_flight >= large_size);
    large.reset();
    auto from = src.ref(), to = dst.ref();
    rg::builder builder;
    auto input = builder.import_buffer("input", 128, gpu::buffer_usage::copy_src).value();
    auto output = builder.import_buffer("output", 256, gpu::buffer_usage::copy_dst).value();
    auto copy = builder.add_pass("copy").value();
    CHECK_STEP(builder.read(copy, input.initial()).ok());
    auto written = builder.write(copy, output.initial(), rg::write_mode::discard);
    CHECK_STEP(written.ok());
    struct copy_data {
      rg::version source, target;
    };
    CHECK_STEP(builder
                   .record(copy, copy_data{input.initial(), written.value()},
                           [](const copy_data& data, rg::recorder& r) {
                             r.copy_buffer(data.source, {0, 128}, data.target, 0);
                           })
                   .ok());
    CHECK_STEP(builder.output(written.value()).ok());
    auto graph = std::move(builder).finish().value();
    auto plan = graph.compile().value();
    CHECK_STEP(plan.order().size() == 1 && plan.order().front() == "copy");
    CHECK_STEP(plan.validate_recording().ok());
    rg::binding imports[] = {{output, to}, {input, from}};
    CHECK_STEP(graph.validate_imports(d, imports).ok());
    CHECK_STEP(graph.validate_imports(peer, imports).error() == rg::issue::expired_resource);
    CHECK_STEP(graph.validate_imports(d, {}).error() == rg::issue::missing_binding);
    imports[0] = {input, to};
    CHECK_STEP(graph.validate_imports(d, imports).error() == rg::issue::duplicate_binding);
    imports[0] = {output, from};
    CHECK_STEP(graph.validate_imports(d, imports).error() == rg::issue::alias);
    imports[1] = {input, to};
    CHECK_STEP(graph.validate_imports(d, imports).ok());
    rg::builder other;
    auto bigger = other.import_buffer("input", 257, gpu::buffer_usage::copy_src).value();
    CHECK_STEP(other.read(other.add_pass("read").value(), bigger.initial()).ok());
    rg::binding too_small[] = {{bigger, from}};
    CHECK_STEP(graph.validate_imports(d, too_small).error() == rg::issue::invalid_resource);
    auto larger_graph = std::move(other).finish().value();
    CHECK_STEP(larger_graph.validate_imports(d, too_small).error() ==
               rg::issue::incompatible_resource);
    auto access = d.query_access(from).value();
    CHECK_STEP(access.direct == gpu::map_access::none && access.copy_src && access.copy_dst);
    CHECK_STEP(peer.query_access(from).failed());
    auto wrong = peer.create_command_encoder().value();
    CHECK_STEP(wrong.clear_buffer(from, 0, 4).failed());
    CHECK_STEP(std::move(wrong).finish().failed());
    frames.emplace(d.create_frame_context({1}).value());
    auto lease = frames->try_begin().value();
    auto left = lease.create_command_encoder().value();
    auto right = lease.create_command_encoder().value();
    lease.end();
    CHECK_STEP(lease.create_command_encoder().failed());
    CHECK_STEP(frames->try_begin().error().issue == gpu::frame_issue::busy);
    gpu::command_buffer first, second;
    auto record = [from, to](gpu::command_encoder encoder, gpu::command_buffer& output) {
      CHECK_STEP(encoder.copy_buffer(from, 0, to, 0, 0).failed());
      CHECK_STEP(encoder.clear_buffer(from, 2, 16).failed());
      CHECK_STEP(encoder.clear_buffer(from, 252, 8).failed());
      std::byte bytes[16]{};
      CHECK_STEP(encoder.upload_buffer(from, 64, bytes).ok());
      CHECK_STEP(encoder.clear_buffer(from, 0, 64).ok());
      CHECK_STEP(encoder.copy_buffer(from, 0, from, 0, 16).failed());
      CHECK_STEP(encoder.copy_buffer(from, 196, to, 0, 64).failed());
      CHECK_STEP(encoder.copy_buffer(from, 0, to, 0, 64).ok());
      output = std::move(encoder).finish().value();
      CHECK_STEP(std::move(encoder).finish().failed());
    };
#if !CAORS_PLATFORM_WEB
    std::thread worker([&] { record(std::move(left), first); });
    record(std::move(right), second);
    worker.join();
#else
    record(std::move(left), first);
    record(std::move(right), second);
#endif
    auto late = d.create_command_encoder().value();
    CHECK_STEP(late.copy_buffer(from, 0, to, 0, 64).ok());
    auto retry = std::move(late).finish().value();
    auto pending = d.create_command_encoder().value();
    CHECK_STEP(pending.clear_buffer(from, 0, 4).ok());
    src.reset();
    CHECK_STEP(graph.validate_imports(d, imports).error() == rg::issue::expired_resource);
    dst.reset();
    CHECK_STEP(pending.clear_buffer(from, 0, 4).failed());
    held = std::move(pending).finish().value();
    CHECK_STEP(frames->try_begin().error().issue == gpu::frame_issue::busy);
    auto rejected = peer.default_queue().submit(second);
    CHECK_STEP(rejected.status == gpu::submit_status::rejected_reusable && !second.empty());
    CHECK_STEP(rejected.issue == gpu::submit_issue::wrong_queue && rejected.reason.failed());
    auto q = d.default_queue();
    CHECK_STEP(q.submit(retry).issue == gpu::submit_issue::uninitialized_read && !retry.empty());
    auto success = q.submit(second);
    CHECK_STEP(success.status == gpu::submit_status::accepted && second.empty());
    CHECK_STEP(success.issue == gpu::submit_issue::none && success.reason.ok());
    auto empty = q.submit(second);
    CHECK_STEP(empty.status == gpu::submit_status::rejected_consumed &&
               empty.issue == gpu::submit_issue::empty_command);
    CHECK_STEP(q.submit(retry).status == gpu::submit_status::accepted);
    auto receipt = q.submit(first);
    CHECK_STEP(receipt.status == gpu::submit_status::accepted && receipt.observer && first.empty());
    auto stats = d.memory_usage().value();
    CHECK_STEP(stats.staging.logical >= 32 && stats.staging.in_flight > 0);
    CHECK_STEP(stats.resources.in_flight >= 512 && !stats.resources.actual_physical);
    completed = receipt.observer;
    return true;
  }
};
