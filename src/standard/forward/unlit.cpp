// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include <granit/standard/forward/unlit.h>
#include <granit/standard/material/surface.h>

namespace granit::rendering {
unlit_request::unlit_request(material m, draw_pipeline_request r, gpu::texture_format format)
    : surface_(std::move(m)), request_(std::move(r)), format_(format) {}
material_result<unlit_request> unlit_request::begin(const gpu::device& d, material m,
                                                    gpu::texture_format format) {
  if (!standard_surface::matches(m.definition()))
    return caors::unexpected{material_issue::incompatible};
  auto request = draw_pipeline_request::begin(d, m, format);
  if (request.failed())
    return caors::unexpected{request.error()};
  return unlit_request(std::move(m), std::move(request).value(), format);
}
material_result<unlit_request> unlit_request::begin(const gpu::device& d, material m,
                                                    gpu::shader_library library,
                                                    std::string_view vertex, std::string_view entry,
                                                    gpu::texture_format format) {
  if (!standard_surface::matches(m.definition()))
    return caors::unexpected{material_issue::incompatible};
  auto request = draw_pipeline_request::begin(d, m, std::move(library), vertex, entry, format);
  if (request.failed())
    return caors::unexpected{request.error()};
  return unlit_request(std::move(m), std::move(request).value(), format);
}
std::optional<material_result<unlit>> unlit_request::try_take(const gpu::device& d) {
  auto p = request_.try_take(d);
  if (!p)
    return std::nullopt;
  if (p->failed())
    return caors::unexpected{p->error()};
  return unlit(std::move(surface_), std::move(*p).value(), format_);
}
unlit::unlit(material m, gpu::graphics_pipeline p, gpu::texture_format format)
    : surface_(std::move(m)), pipeline_(std::make_shared<gpu::graphics_pipeline>(std::move(p))),
      format_(format) {}
readiness unlit::prepare(const feature_input& input) const noexcept {
  if (input.current.format != format_ || !input.device.contains(pipeline_->ref()) ||
      !input.device.contains(surface_.group()))
    return readiness::unavailable;
  return readiness::ready;
}
bool unlit::build(const feature_input& input, blackboard& board,
                  render_graph::builder& graph) const {
  namespace rg = render_graph;
  auto usage = gpu::texture_usage::render_attachment | gpu::texture_usage::copy_src;
  auto target = graph.create_texture(
      "unlit.color", {input.current.width, input.current.height, 1, 1, format_, usage});
  auto pass = graph.add_pass("unlit");
  if (target.failed() || pass.failed())
    return false;
  auto color =
      graph.write(pass.value(), target.value(), rg::write_mode::discard, {}, rg::coverage::full);
  if (color.failed())
    return false;
  return board.put(output_, color.value()) &&
         graph
             .record(pass.value(), color.value(),
                     [p = pipeline_, m = surface_](const rg::version& v, rg::recorder& recorder) {
                       recorder.draw_color(v, p->ref(), m.group(), 3);
                     })
             .ok();
}
} // namespace granit::rendering
