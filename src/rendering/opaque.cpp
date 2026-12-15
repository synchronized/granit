// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include <granit/rendering/opaque.h>
namespace granit::rendering {
namespace rg = render_graph;
struct forward_opaque::data {
  gpu::queue queue;
  gpu::texture_format format{};
  key<rg::version> color, depth;
  std::vector<material> materials;
  std::vector<gpu::graphics_pipeline> pipelines;
  std::vector<rg::opaque_draw> draws;
};
material_result<opaque_request> opaque_request::begin(const gpu::device& device,
                                                      std::span<const opaque_item> items,
                                                      gpu::texture_format format) {
  if (format > gpu::texture_format::bgra8_unorm ||
      device.default_queue().check(device, gpu::queue_operation::graphics).failed())
    return caors::unexpected{material_issue::incompatible};
  opaque_request result;
  result.data_ = std::make_shared<forward_opaque::data>();
  auto& data = *result.data_;
  data.format = format;
  data.queue = device.default_queue();
  data.pipelines.reserve(items.size());
  for (auto& item : items) {
    if (!standard_surface::matches(item.surface.definition()) || !item.vertices ||
        item.vertices % 3)
      return caors::unexpected{material_issue::incompatible};
    auto request =
        draw_pipeline_request::begin(device, item.surface, item.library, item.vertex, item.entry,
                                     format, {gpu::compare_mode::less, true});
    if (request.failed())
      return caors::unexpected{request.error()};
    result.requests_.push_back(std::move(request).value());
    data.materials.push_back(item.surface);
    data.draws.push_back({{}, item.surface.group(), item.vertices});
  }
  return result;
}
std::optional<material_result<forward_opaque>> opaque_request::try_take(const gpu::device& d) {
  if (!data_)
    return caors::unexpected{material_issue::stale};
  if (data_->queue.check(d, gpu::queue_operation::graphics).failed()) {
    requests_.clear();
    data_.reset();
    return caors::unexpected{material_issue::device_mismatch};
  }
  while (data_->pipelines.size() < requests_.size()) {
    auto i = data_->pipelines.size();
    auto pipeline = requests_[i].try_take(d);
    if (!pipeline)
      return std::nullopt;
    if (pipeline->failed()) {
      requests_.clear();
      data_.reset();
      return caors::unexpected{pipeline->error()};
    }
    data_->draws[i].pipeline = pipeline->value().ref();
    data_->pipelines.push_back(std::move(*pipeline).value());
  }
  requests_.clear();
  return forward_opaque(std::move(data_));
}
key<rg::version> forward_opaque::color() const noexcept { return data_->color; }
key<rg::version> forward_opaque::depth() const noexcept { return data_->depth; }
readiness forward_opaque::prepare(const feature_input& input) const noexcept {
  return input.current.format == data_->format &&
                 data_->queue.check(input.device, gpu::queue_operation::graphics).ok()
             ? readiness::ready
             : readiness::unavailable;
}
bool forward_opaque::build(const feature_input& ctx, blackboard& board, rg::builder& graph) const {
  auto pass = graph.add_pass("opaque");
  if (pass.failed())
    return false;
  auto output = [&](std::string_view name, gpu::texture_format format,
                    gpu::texture_usage usage) -> caors::result<rg::version, rg::issue> {
    auto target =
        graph.create_texture(name, {ctx.current.width, ctx.current.height, 1, 1, format, usage});
    if (target.failed())
      return caors::unexpected{target.error()};
    return graph.write(pass.value(), target.value(), rg::write_mode::discard, {},
                       rg::coverage::full);
  };
  auto c = output("opaque.color", data_->format,
                  gpu::texture_usage::render_attachment | gpu::texture_usage::copy_src);
  auto z = output("opaque.depth", gpu::texture_format::depth32_float,
                  gpu::texture_usage::render_attachment);
  if (c.failed() || z.failed() || !board.put(color(), c.value()) || !board.put(depth(), z.value()))
    return false;
  return graph
      .record(pass.value(), std::pair{c.value(), z.value()},
              [data = data_](const auto& outputs, rg::recorder& r) {
                r.draw_opaque(outputs.first, outputs.second, data->draws);
              })
      .ok();
}
} // namespace granit::rendering
