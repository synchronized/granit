// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include <algorithm>
#include <caors/profiling/profiling.h>
#include <cstdio>
#include <granit/gpu/device.h>
#include <thread>

namespace {
namespace gpu = granit::gpu;
using timer = std::chrono::steady_clock;
using namespace std::chrono_literals;
constexpr unsigned warmup = 8, frames = 101;
template <class F> bool advance(gpu::instance& root, F done) {
  auto until = timer::now() + 10s;
  do {
    root.poll();
    if (done())
      return true;
    std::this_thread::yield();
  } while (timer::now() < until);
  return false;
}
template <class T> std::optional<T> take(gpu::instance& root, gpu::request<T> pending) {
  std::optional<T> out;
  advance(root, [&] {
    auto value = pending.try_take();
    if (!value)
      return false;
    if (value->ok())
      out = std::move(*value).value();
    return true;
  });
  return out;
}
enum class outcome { complete, incomplete, unsupported, failed };
outcome run(gpu::instance& root, bool measure, bool disable, bool duplicate) {
  gpu::device_desc desc;
  desc.request_timestamps = !disable;
  auto d = take(root, root.request_device(desc));
  if (!d)
    return outcome::failed;
  if (measure && !d->profiling_capabilities().render)
    return outcome::unsupported;
  auto image = take(root, d->request_texture({256, 256, 1, 1, gpu::texture_format::rgba8_unorm,
                                              gpu::texture_usage::render_attachment},
                                             "benchmark"));
  if (!image)
    return outcome::failed;
  auto view = take(root, d->request_texture_view(image->ref()));
  if (!view)
    return outcome::failed;
  auto q = d->default_queue();
  std::array<double, frames> latency{};
  std::array<gpu::profile_sample, 2> out;
  std::optional<gpu::capture_id> capture;
  std::uint64_t last{};
  unsigned received{};
  bool clean = true;
  auto initial = d->profiling_statistics();
  timer::time_point begin;
  for (unsigned i = 0; i < warmup + frames; ++i) {
    if (i == warmup) {
      if (measure) {
        auto id = d->start_profiling({true, false, false});
        if (id.failed())
          return outcome::failed;
        capture = id.value();
      }
      begin = timer::now();
    }
    auto start = timer::now();
    auto result = d->create_command_encoder();
    if (result.failed())
      return outcome::failed;
    auto& encoder = result.value();
    {
      GRANIT_GPU_SCOPE(encoder, "batch");
      if (encoder.begin_render_pass(view->ref(), gpu::attachment_load::clear, {}, {}, "clear")
              .failed())
        return outcome::failed;
      GRANIT_GPU_MARKER(encoder, "clear recorded");
      if (encoder.end_pass().failed())
        return outcome::failed;
    }
    auto cmd = std::move(encoder).finish();
    if (cmd.failed())
      return outcome::failed;
    auto receipt = q.submit(cmd.value());
    if (!receipt.observer)
      return outcome::failed;
    if (capture && i + 1 == warmup + frames && !d->stop_profiling(*capture))
      return outcome::failed;
    if (!advance(root,
                 [&] {
                   return receipt.observer->status().has_value() &&
                          !d->profiling_statistics().pending_scopes;
                 }) ||
        receipt.observer->status()->failed())
      return outcome::failed;
    if (i < warmup)
      continue;
    auto batch = d->collect_profiles(out);
    if (capture) {
      auto& s = out[0];
      // 保持计数和提交位置不变，仅替换区间身份，验证严格基准能拒绝缺样。
      if (duplicate && i == warmup + 1)
        s.scope = last;
      if (batch.count != 1 || batch.has_more || s.capture != *capture ||
          s.submission != receipt.observer->point() || s.kind != gpu::profile_kind::render ||
          s.scope <= last || !s.duration || std::string_view(s.name.data()) != "clear")
        clean = false;
      else {
        ++received;
        last = s.scope;
        CAORS_PROFILE_PLOT("GPU Render (ns)", s.duration->count());
      }
    } else if (batch.count || batch.has_more)
      clean = false;
    latency[i - warmup] = std::chrono::duration<double, std::micro>(timer::now() - start).count();
    CAORS_PROFILE_FRAME_MARK();
  }
  auto elapsed = std::chrono::duration<double>(timer::now() - begin).count();
  auto stats = d->profiling_statistics();
  unsigned expected = measure ? frames : 0;
  if (!clean || stats.saturated || stats.capturing || stats.pending_scopes || stats.ready_samples ||
      stats.skipped_scopes != initial.skipped_scopes ||
      stats.invalid_samples != initial.invalid_samples ||
      stats.discarded_samples != initial.discarded_samples ||
      stats.accepted_scopes - initial.accepted_scopes != expected || received != expected)
    return outcome::incomplete;
  std::sort(latency.begin(), latency.end());
  std::printf("n=%u samples=%u labels=%d gpu=%d rate=%.2f/s p50=%.3fus p95=%.3fus "
              "peak_queries=%llu losses=0\n",
              frames, received, GRANIT_ENABLE_GPU_DEBUG_LABELS, int(measure), frames / elapsed,
              latency[50], latency[95], static_cast<unsigned long long>(stats.peak_pending * 2));
  return outcome::complete;
}
}
int main(int argc, char** argv) {
  auto mode = argc == 2 ? std::string_view(argv[1]) : "baseline";
  if (mode != "baseline" && mode != "gpu" && mode != "unsupported" && mode != "duplicate")
    return 2;
#ifdef CAORS_PROFILE_TRACY
  auto until = timer::now() + 10s;
  while (!TracyIsConnected && timer::now() < until)
    std::this_thread::sleep_for(10ms);
  if (!TracyIsConnected)
    return 3;
  std::this_thread::sleep_for(300ms);
#endif
  auto instance = gpu::create_instance();
  if (instance.failed())
    return 1;
  auto& root = instance.value();
  auto status = run(root, mode != "baseline", mode == "unsupported", mode == "duplicate");
  root.request_close();
  if (!advance(root, [&] { return root.close_status().drained(); }) ||
      !root.close_status().error().ok())
    status = outcome::failed;
  constexpr const char* labels[] = {"complete", "incomplete", "unsupported", "failed"};
  std::puts(labels[static_cast<unsigned>(status)]);
  const auto expected = mode == "unsupported" ? outcome::unsupported
                        : mode == "duplicate" ? outcome::incomplete
                                              : outcome::complete;
  return status == expected ? 0 : 1;
}
