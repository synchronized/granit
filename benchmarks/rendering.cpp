// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include "../tests/support/forward_scene.h"
#include "../tests/support/shaders/shaders.h"
#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <granit/render_graph/graph.h>
#include <granit/rendering/scene.h>
#include <granit/standard/forward/unlit.h>
#include <granit/standard/material/surface.h>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

namespace {
namespace gpu = granit::gpu;
namespace rg = granit::render_graph;
namespace rd = granit::rendering;
using clock_type = std::chrono::steady_clock;
using namespace std::chrono_literals;
constexpr unsigned warmup = 8, count = 101;
constexpr auto both = gpu::buffer_usage::copy_src | gpu::buffer_usage::copy_dst;

#define VERIFY(expr)                                                                               \
  do {                                                                                             \
    if (!(expr)) {                                                                                 \
      std::fprintf(stderr, "benchmark failed at %d: %s\n", __LINE__, #expr);                       \
      std::abort();                                                                                \
    }                                                                                              \
  } while (false)

// 保留采集顺序，在计时区间外按最近秩法计算分位数。
struct samples {
  std::array<long long, count> values{};
  void add(unsigned i, clock_type::time_point start, clock_type::time_point end) {
    if (i >= warmup)
      values[i - warmup] =
          std::chrono::duration_cast<std::chrono::nanoseconds>(end - start).count();
  }
  void report(const char* phase, unsigned bytes = 0) const {
    auto ordered = values;
    std::ranges::sort(ordered);
    auto percentile = [&](unsigned p) {
      return static_cast<double>(ordered[(count * p + 99) / 100 - 1]) / 1000.0;
    };
    const auto median = percentile(50);
    std::printf("%s n=%u p50_us=%.3f p95_us=%.3f p99_us=%.3f", phase, count, median, percentile(95),
                percentile(99));
    if (bytes) {
      VERIFY(median > 0);
      std::printf(" payload=%u MiB_s=%.2f", bytes, bytes * 1e6 / (1048576 * median));
    }
    std::printf(" warmup=%u samples_ns=", warmup);
    for (unsigned i = 0; i < count; ++i)
      std::printf("%s%lld", i ? "," : "", values[i]);
    std::puts("");
  }
};

template <class F> void advance(gpu::instance& root, F ready) {
  auto timeout = clock_type::now() + 10s;
  while (!ready()) {
    VERIFY(clock_type::now() < timeout);
    root.poll();
    std::this_thread::yield();
  }
}

template <class T> T take(gpu::instance& root, gpu::request<T> request) {
  std::optional<T> value;
  advance(root, [&] {
    auto result = request.try_take();
    if (!result)
      return false;
    VERIFY(result->ok());
    value.emplace(std::move(*result).value());
    return true;
  });
  return std::move(*value);
}

void complete(gpu::instance& root, const gpu::submit_receipt& receipt) {
  VERIFY(receipt.status == gpu::submit_status::accepted && receipt.observer);
  advance(root, [&] {
    auto state = receipt.observer->status();
    if (state)
      VERIFY(state->ok());
    return state.has_value();
  });
}

gpu::readback_data download(gpu::instance& root, const gpu::submit_receipt& receipt) {
  complete(root, receipt);
  VERIFY(receipt.download);
  advance(root, [&] { return receipt.download->status().has_value(); });
  return receipt.download->status()->value();
}

void graph(gpu::instance& root, gpu::device& device) {
  rg::builder builder;
  auto first = builder.create_buffer("buffer0", 4096, both).value();
  auto clear = builder.add_pass("clear").value();
  auto from = builder.write(clear, first, rg::write_mode::discard, {}, rg::coverage::full).value();
  VERIFY(
      builder
          .record(clear, from, [](const auto& v, rg::recorder& r) { r.clear_buffer(v, {0, 4096}); })
          .ok());
  for (unsigned i = 1; i < 16; ++i) {
    auto id = std::to_string(i);
    auto dst = builder.create_buffer("buffer" + id, 4096, both).value();
    auto pass = builder.add_pass("copy" + id).value();
    VERIFY(builder.read(pass, from).ok());
    auto to = builder.write(pass, dst, rg::write_mode::discard, {}, rg::coverage::full).value();
    VERIFY(builder
               .record(pass, std::pair{from, to},
                       [](const auto& pair, rg::recorder& r) {
                         r.copy_buffer(pair.first, {0, 4096}, pair.second, 0);
                       })
               .ok());
    from = to;
  }
  auto read = builder.add_pass("download").value();
  VERIFY(builder.read(read, from).ok() && builder.side_effect(read).ok());
  VERIFY(
      builder
          .record(read, from, [](const auto& v, rg::recorder& r) { r.read_buffer(v, {0, 4096}); })
          .ok());
  auto definition = std::move(builder).finish().value();
  samples compile, record, submit, ready;
  // 编译与热执行分开。复用同一计划，避免把首轮分配算入稳态。
  for (unsigned i = 0; i < warmup + count; ++i) {
    auto t = clock_type::now();
    auto plan = definition.compile().value();
    compile.add(i, t, clock_type::now());
    VERIFY(plan.order().size() == 17 && plan.order().back() == "download");
  }
  rg::execution run(definition.compile().value());
  for (unsigned i = 0; i < warmup + count; ++i) {
    auto t = clock_type::now();
    VERIFY(run.begin(device).ok());
    advance(root, [&] { return run.poll(device).value(); });
    auto recorded = clock_type::now();
    auto receipt = run.submit(device).value();
    auto accepted = clock_type::now();
    auto result = download(root, receipt);
    auto done = clock_type::now();
    record.add(i, t, recorded);
    submit.add(i, recorded, accepted);
    ready.add(i, recorded, done);
    VERIFY(i == 0 || run.reused() == 16);
    VERIFY(result.bytes.view().size() == 4096);
    for (auto b : result.bytes.view())
      VERIFY(b == std::byte{});
  }
  compile.report("graph.compile");
  record.report("graph.prepare_record");
  submit.report("graph.submit");
  ready.report("graph.submit_to_readback");
}

void mapped_material(gpu::instance& root, gpu::device& device) {
  using surface = rd::standard_surface;
  auto schema = surface::create(portable::standard(), rd::forward_inputs::mapped).value();
  auto create = [&](unsigned char color) {
    auto texture = take(
        root, device.request_texture({1, 1, 1, 1, gpu::texture_format::rgba8_unorm,
                                      gpu::texture_usage::sampled | gpu::texture_usage::copy_dst}));
    auto upload = device.create_upload_batch().value();
    const std::array<unsigned char, 4> pixel{color, color, 255, 255};
    VERIFY(upload
               .upload_texture(texture.ref(), {0, 0, 0, 0, 1, 1}, {0, 4},
                               std::as_bytes(std::span(pixel)))
               .ok());
    auto commands = std::move(upload).finish().value();
    complete(root, device.default_queue().submit(commands));
    return texture;
  };
  auto white = create(255);
  auto blue = create(128);
  auto first = take(root, device.request_texture_view(white.ref()));
  auto second = take(root, device.request_texture_view(blue.ref()));
  auto sampler = take(root, device.request_sampler());
  rd::surface_map a{first.ref(), sampler.ref()}, b{second.ref(), sampler.ref()};
  rd::surface_maps maps{a, a, a, a, a};
  std::vector<rd::material_instance> instances;
  instances.reserve(16);
  auto publish = [&](rd::material_instance& item, clock_type::time_point& requested) {
    auto pending = item.prepare(device).value();
    requested = clock_type::now();
    advance(root, [&] { return pending.poll(device).value(); });
    VERIFY(item.publish(device, std::move(pending)).ok());
  };
  // 先让全部实例持有已发布快照。冷启动单列，不混入稳态分位数。
  for (unsigned i = 0; i < 16; ++i) {
    auto& item = instances.emplace_back(schema);
    VERIFY(surface::apply_full(device, item, {}, maps, {}).ok());
    clock_type::time_point requested;
    auto start = clock_type::now();
    publish(item, requested);
    auto end = clock_type::now();
    if (!i)
      std::printf("mapped.first_publish_ns=%lld\n",
                  static_cast<long long>(
                      std::chrono::duration_cast<std::chrono::nanoseconds>(end - start).count()));
  }
  samples current;
  for (unsigned i = 0; i < warmup + count; ++i) {
    auto start = clock_type::now();
    auto snapshot = instances.front().current(device);
    current.add(i, start, clock_type::now());
    VERIFY(snapshot.ok() && snapshot->revision() == instances.front().revision());
  }
  current.report("mapped.current");
  auto run = [&](const char* name, unsigned instance_count, bool replace) {
    samples prepare, total;
    unsigned groups = 0, layouts = 0;
    for (unsigned i = 0; i < warmup + count; ++i) {
      auto& item = instances[i % instance_count];
      auto previous = item.current(device).value();
      if (replace) {
        maps.base_color = i % 2 ? a : b;
        VERIFY(surface::apply_full(device, item, {}, maps, {}).ok());
      }
      VERIFY(item.revision() == previous.revision() + (replace ? 1u : 0u));
      clock_type::time_point requested;
      auto start = clock_type::now();
      publish(item, requested);
      auto end = clock_type::now();
      prepare.add(i, start, requested);
      total.add(i, start, end);
      auto next = item.current(device).value();
      VERIFY(next.revision() == item.revision() && device.contains(previous.group()));
      if (i >= warmup) {
        groups += next.group() != previous.group();
        layouts += next.layout() != previous.layout();
      }
    }
    prepare.report((std::string(name) + ".prepare").c_str());
    total.report((std::string(name) + ".to_publish").c_str());
    std::printf("%s changed_groups=%u changed_layouts=%u n=%u\n", name, groups, layouts, count);
  };
  run("mapped.repeat", 1, false);
  run("mapped.shared", 16, false);
  run("mapped.replace", 1, true);
}

void material(gpu::instance& root, gpu::device& device) {
  using surface = rd::standard_surface;
  rd::material_instance instance(surface::create(granit_tests::library(), "unlit").value());
  samples prepare, ready, publish;
  for (unsigned i = 0; i < warmup + count; ++i) {
    VERIFY(instance.set(surface::base_color, caors::vec4{float(i % 2), 0, 0, 1}).ok());
    auto t = clock_type::now();
    auto pending = instance.prepare(device).value();
    auto requested = clock_type::now();
    advance(root, [&] { return pending.poll(device).value(); });
    auto available = clock_type::now();
    VERIFY(instance.publish(device, std::move(pending)).ok());
    auto end = clock_type::now();
    prepare.add(i, t, requested);
    ready.add(i, t, available);
    publish.add(i, available, end);
    VERIFY(instance.current(device).value().revision() == instance.revision());
  }
  prepare.report("material.prepare");
  ready.report("material.prepare_to_ready");
  publish.report("material.publish");

  // 固定同一着色器和材质版本，独立记录管线请求到就绪的耗时。
  samples pipeline;
  auto shaders = granit_tests::library();
  auto active = instance.current(device).value();
  for (unsigned i = 0; i < warmup + count; ++i) {
    auto t = clock_type::now();
    auto request = rd::unlit_request::begin(device, active, shaders, "triangle", "main",
                                            gpu::texture_format::rgba8_unorm)
                       .value();
    advance(root, [&] {
      auto result = request.try_take(device);
      if (!result)
        return false;
      VERIFY(result->ok());
      pipeline.add(i, t, clock_type::now());
      return true;
    });
  }
  pipeline.report("material.pipeline_request_to_ready");
  mapped_material(root, device);
}

void forward(gpu::instance& root, gpu::device& device) {
  using enum granit_tests::arrangement;
  const auto lights = rd::forward_lighting::pack({0, 0, 3}, {}).value();
  auto run = [&](const char* name, granit_tests::arrangement order) {
    auto list =
        granit_tests::forward_scene(device, order, [&](auto ready) { advance(root, ready); });
    auto batches = list.batches(UINT32_MAX).value();
    VERIFY(list.packets().size() == 32 && batches.size() == (order == grouped ? 2u : 32u));
    samples begin, total;
    // 保留上一帧，保证弱缓存中的管线在下一帧请求期间仍然存活。
    std::optional<rd::forward_opaque> previous;
    for (unsigned i = 0; i < warmup + count; ++i) {
      auto start = clock_type::now();
      auto request =
          rd::opaque_request::begin_scene(device, list, gpu::texture_format::rgba8_unorm, lights,
                                          caors::math::mat4_t<float>{1.f}, portable::standard())
              .value();
      auto requested = clock_type::now();
      std::optional<rd::forward_opaque> next;
      advance(root, [&] {
        auto ready = request.try_take(device);
        if (!ready)
          return false;
        next.emplace(std::move(*ready).value());
        return true;
      });
      auto end = clock_type::now();
      begin.add(i, start, requested);
      total.add(i, start, end);
      if (!i)
        std::printf("%s batches=%zu first_ready_ns=%lld\n", name, batches.size(),
                    static_cast<long long>(
                        std::chrono::duration_cast<std::chrono::nanoseconds>(end - start).count()));
      previous = std::move(next);
    }
    begin.report((std::string(name) + ".begin").c_str());
    total.report((std::string(name) + ".to_ready").c_str());
  };
  run("forward.grouped", grouped);
  run("forward.alternating", alternating);
  run("forward.mirrored", mirrored);
}

void scene() {
  rd::scene world(1);
  std::vector<rd::object> objects(1024);
  for (unsigned i = 0; i < objects.size(); ++i) {
    auto& obj = objects[i];
    float x = i % 2 ? 2.f : 0.f;
    obj.world[3][0] = x;
    obj.bounds = caors::math::sphere{{x, 0, 0}, .25f};
    obj.levels = {{0, {}}};
  }
  auto ids = world.replace({1, 0}, objects).value();
  std::vector<rd::change> changes;
  for (unsigned i = 0; i < 64; ++i)
    changes.push_back({rd::operation::update, ids[i], objects[i]});
  caors::math::frustum clip = {{{1, 0, 0}, 1},  {{-1, 0, 0}, 1}, {{0, 1, 0}, 1},
                               {{0, -1, 0}, 1}, {{0, 0, 1}, 1},  {{0, 0, -1}, 1}};
  samples update, snapshot, view, hold;
  for (unsigned i = 0; i < warmup + count; ++i) {
    float y = i % 2 ? .125f : -.125f;
    for (auto& c : changes) {
      c.value.world[3][1] = y;
      std::get<caors::math::sphere>(c.value.bounds).center.y = y;
    }
    auto t = clock_type::now();
    VERIFY(world.apply({1, i + 1}, changes).ok());
    auto applied = clock_type::now();
    {
      auto frame = world.publish().value();
      auto issued = clock_type::now();
      rd::visibility camera;
      VERIFY(camera.consume(frame, clip, {0, 0, 0}).ok());
      auto consumed = clock_type::now();
      update.add(i, t, applied);
      snapshot.add(i, applied, issued);
      view.add(i, issued, consumed);
      VERIFY(frame.objects().size() == 1024 && frame.objects()[0].value.world[3][1] == y);
      VERIFY(camera.visible().size() == 512 && camera.demands().size() == 512);
      VERIFY(frame.holders() == 2);
      hold.add(i, issued, clock_type::now());
    }
    VERIFY(world.stats().live == 0);
  }
  update.report("scene.apply64");
  snapshot.report("scene.snapshot1024");
  view.report("scene.view512");
  hold.report("scene.hold_until_release");
  std::printf("scene peak_snapshot_bytes=%zu\n", world.stats().peak_bytes);
}

void resources(gpu::instance& root, gpu::device& device) {
  constexpr unsigned size = 4096;
  const auto baseline = device.memory_usage().value().resources.backing;
  samples create, inspect, submit, release, retire;
  for (unsigned i = 0; i < warmup + count; ++i) {
    auto start = clock_type::now();
    auto buffer = take(root, device.request_buffer({size, both}));
    create.add(i, start, clock_type::now());
    std::array<gpu::resource_info, 1> output{};
    start = clock_type::now();
    auto info = device.inspect(buffer.ref(), output).value();
    inspect.add(i, start, clock_type::now());
    VERIFY(info.written == 1 && !info.truncated);
    auto encoder = device.create_command_encoder().value();
    VERIFY(encoder.clear_buffer(buffer.ref(), 0, size).ok());
    auto commands = std::move(encoder).finish().value();
    auto queue = device.default_queue();
    start = clock_type::now();
    auto receipt = queue.submit(commands);
    auto accepted = clock_type::now();
    submit.add(i, start, accepted);
    // 在途释放最后一个所有者。观察计数回落的区间包含主机推进与排队时间。
    buffer.reset();
    auto released = clock_type::now();
    release.add(i, accepted, released);
    complete(root, receipt);
    advance(root, [&] {
      auto stats = device.memory_usage().value().resources;
      return stats.in_flight == 0 && stats.backing == baseline;
    });
    retire.add(i, released, clock_type::now());
  }
  create.report("resource.create_to_ready");
  inspect.report("resource.inspect");
  submit.report("resource.submit");
  release.report("resource.release");
  retire.report("resource.release_to_retired");
}

void transfer(gpu::instance& root, gpu::device& device, unsigned size) {
  auto buffer = take(root, device.request_buffer({size, both}));
  std::vector<std::byte> data(size);
  for (unsigned j = 0; j < size; ++j)
    data[j] = std::byte(j % 251);
  samples encode, upload, read;
  const auto limits = device.effective_budget().value();
  VERIFY(limits.staging == limits.readback && limits.staging == 2 * 1024 * 1024);
  gpu::memory_stats writing{}, reading{};
  for (unsigned i = 0; i < warmup + count; ++i) {
    data[0] = std::byte(i);
    auto start = clock_type::now();
    auto writer = device.create_command_encoder().value();
    VERIFY(writer.upload_buffer(buffer.ref(), 0, data).ok());
    auto commands = std::move(writer).finish().value();
    auto recorded = clock_type::now();
    auto receipt = device.default_queue().submit(commands);
    // 仅在末次预热、提交后尚未推进时采样，避免把查询开销算入正式样本。
    if (i == warmup - 1)
      writing = device.memory_usage().value();
    complete(root, receipt);
    auto uploaded = clock_type::now();
    auto reader = device.create_command_encoder().value();
    VERIFY(reader.read_buffer(buffer.ref(), 0, size).ok());
    auto copy = std::move(reader).finish().value();
    auto submitted = device.default_queue().submit(copy);
    if (i == warmup - 1)
      reading = device.memory_usage().value();
    auto result = download(root, submitted);
    auto end = clock_type::now();
    encode.add(i, start, recorded);
    upload.add(i, start, uploaded);
    read.add(i, uploaded, end);
    VERIFY(std::ranges::equal(result.bytes.view(), data));
    advance(root, [&] {
      auto stats = device.memory_usage().value();
      return !stats.resources.in_flight && !stats.staging.in_flight && !stats.readback.backing;
    });
  }
  encode.report("transfer.record", size);
  upload.report("transfer.upload", size);
  read.report("transfer.readback", size);
  VERIFY(writing.staging.in_flight >= size && writing.staging.backing <= limits.staging.value());
  VERIFY(reading.readback.in_flight >= size && reading.readback.backing <= limits.readback.value());
  std::printf("transfer payload=%u staging_bytes=%llu readback_bytes=%llu budget_each=%llu\n", size,
              static_cast<unsigned long long>(writing.staging.backing),
              static_cast<unsigned long long>(reading.readback.backing),
              static_cast<unsigned long long>(limits.staging.value()));
}
}

int main(int argc, char** argv) {
  std::string_view module = argc == 2 ? argv[1] : "";
  std::printf("config=%s backend=%s\n", GRANIT_BENCH_CONFIG, module == "scene" ? "CPU" : "Vulkan");
  if (module == "scene") {
    scene();
    return 0;
  }
  if (module != "graph" && module != "material" && module != "transfer" && module != "forward") {
    std::fprintf(stderr, "usage: granit_benchmarks graph|material|scene|transfer|forward\n");
    return 2;
  }
  auto root = gpu::create_instance().value();
  gpu::device_desc desc{};
  if (module == "transfer") {
    desc.budget.staging = 2 * 1024 * 1024;
    desc.budget.readback = 2 * 1024 * 1024;
  }
  auto device = take(root, root.request_device(desc));
  if (module == "graph")
    graph(root, device);
  else if (module == "material")
    material(root, device);
  else if (module == "forward")
    forward(root, device);
  else {
    resources(root, device);
    transfer(root, device, 4096);
    transfer(root, device, 1048576);
  }
  root.request_close();
  advance(root, [&] { return root.close_status().drained(); });
  VERIFY(root.close_status().error().ok() && device.close_status().drained());
}
