// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include <caors/containers/vector.h>
#include <granit/rendering/pipeline.h>

namespace granit::rendering {
namespace {
struct texture_readback {
  caors::string name;
  key<render_graph::version> input;
  std::uint32_t mip, layer;
  readiness prepare(const feature_input& ctx) const {
    return ctx.inputs.get(input) ? readiness::ready : readiness::missing_input;
  }
  bool build(const feature_input& ctx, blackboard&, render_graph::builder& graph) const {
    return graph.read_texture(name, *ctx.inputs.get(input), mip, layer).ok();
  }
};
}
void pipeline_definition::add_texture_readback(std::string_view name,
                                               key<render_graph::version> input, std::uint32_t mip,
                                               std::uint32_t layer) {
  add(requirement::required, [read = texture_readback{caors::string(name), std::move(input), mip,
                                                      layer}](const gpu::device&) { return read; });
}
pipeline_result<pipeline> pipeline_definition::instantiate(const gpu::device& d) {
  auto q = d.default_queue();
  if (q.check(d, gpu::queue_operation::graphics).failed())
    return caors::unexpected{pipeline_error{pipeline_issue::device}};
  pipeline instance(std::move(q));
  try {
    for (auto& [mode, create] : factories_)
      instance.features_.emplace_back(mode, create(d));
    return instance;
  } catch (const std::bad_alloc&) {
    return caors::unexpected{pipeline_error{pipeline_issue::allocation}};
  } catch (...) {
    return caors::unexpected{
        pipeline_error{pipeline_issue::initialization, instance.features_.size()}};
  }
}
pipeline_result<built_frame> pipeline::build(const gpu::device& d, const frame& next) {
  if (queue_.check(d, gpu::queue_operation::graphics).failed())
    return caors::unexpected{pipeline_error{pipeline_issue::device}};
  if (!next.width || !next.height || next.serial <= last_.serial ||
      (next.scene_view && (!next.scene_view->objects().source() ||
                           next.scene_view->area() != viewport{next.width, next.height})))
    return caors::unexpected{pipeline_error{pipeline_issue::invalid_frame}};
  // 新一轮准备开始后，旧提交即使晚到也不能重新安装已失效的历史。
  token_.reset();
  if (next.cut || next.serial != last_.serial + 1 || next.width != last_.width ||
      next.height != last_.height || next.format != last_.format || next.camera != last_.camera ||
      next.projection != last_.projection)
    history_.reset();
  std::size_t index = 0;
  try {
    render_graph::builder graph;
    blackboard board;
    feature_input input{d, next, board, {}};
    if (!history_.empty())
      input.history = history_.ref();
    caors::vector<skipped_feature> skipped;
    for (auto& [mode, run] : features_) {
      input.feature_index = index;
      auto status = run(input, board, graph);
      if (!status)
        return caors::unexpected{pipeline_error{pipeline_issue::build, index}};
      if (*status != readiness::ready) {
        if (mode == requirement::required)
          return caors::unexpected{
              pipeline_error{pipeline_issue::required_feature, index, *status}};
        skipped.push_back({index, *status});
      }
      ++index;
    }
    auto plan = std::move(graph).compile();
    if (plan.failed())
      return caors::unexpected{
          pipeline_error{pipeline_issue::graph, SIZE_MAX, readiness::ready, plan.error()}};
    token_ = std::make_shared<int>();
    last_ = next;
    last_.scene_view = nullptr;
    return built_frame(std::move(history_), token_, std::move(plan).value(), std::move(skipped));
  } catch (const std::bad_alloc&) {
    return caors::unexpected{pipeline_error{pipeline_issue::allocation}};
  } catch (...) {
    return caors::unexpected{pipeline_error{pipeline_issue::callback, index}};
  }
}
bool pipeline::publish_history(const gpu::device& d, const built_frame& built,
                               const gpu::submission& done, gpu::texture&& image) noexcept {
  if (!token_ || token_ != built.token_ || queue_.check(d, gpu::queue_operation::graphics).failed())
    return false;
  auto state = done.status();
  auto reached = queue_.reached(done.point());
  if (!state || state->failed() || reached.failed() || !reached.value())
    return false;
  auto desc = d.describe(image.ref());
  if (desc.failed())
    return false;
  auto& info = desc.value();
  if (info.width != last_.width || info.height != last_.height || info.format != last_.format ||
      info.layers != 1 || info.mip_levels != 1)
    return false;
  history_ = std::move(image);
  token_.reset();
  return true;
}
} // namespace granit::rendering
