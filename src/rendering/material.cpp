// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include <algorithm>
#include <cmath>
#include <cstring>
#include <deque>
#include <granit/rendering/material.h>
#include <string>

namespace granit::rendering {
namespace {
using enum material_issue;
bool valid_name(std::string_view s) { return !s.empty() && s.find(char{}) == s.npos; }
bool finite(const parameter_value& v) {
  return std::visit(
      [](auto& x) {
        if constexpr (std::is_arithmetic_v<std::decay_t<decltype(x)>>)
          return std::isfinite(x);
        else
          return std::ranges::all_of(x, [](float n) { return std::isfinite(n); });
      },
      v);
}
std::size_t locate(std::span<const parameter_desc> params, parameter_id id) {
  auto it = std::ranges::find(params, id, &parameter_desc::id);
  return static_cast<std::size_t>(it - params.begin());
}
}
struct material_template::data {
  std::string family;
  gpu::shader_library library;
  const gpu::shader_artifact* artifact{};
  const gpu::reflected_entry* entry{};
  std::uint32_t binding{};
  std::size_t bytes{};
  std::deque<std::string> names;
  std::vector<parameter_desc> parameters;
  std::vector<std::size_t> offsets;
};
material_result<material_template>
material_template::create(std::string_view family, gpu::shader_library library,
                          std::string_view shader, std::string_view entry, std::uint32_t binding,
                          std::span<const parameter_desc> parameters) {
  if (!valid_name(family) || parameters.empty())
    return caors::unexpected{invalid_definition};
  auto d = std::make_shared<data>();
  d->family = family;
  d->library = std::move(library);
  d->artifact = d->library.find(shader, gpu::target_shader_format());
  if (!d->artifact)
    return caors::unexpected{invalid_definition};
  d->entry = d->artifact->reflection.find(entry, gpu::shader_stage::fragment);
  if (!d->entry || d->entry->members.size() != parameters.size())
    return caors::unexpected{incompatible};
  d->binding = binding;
  for (auto& b : d->entry->bindings) {
    if (b.group)
      return caors::unexpected{incompatible};
    if (b.binding == binding) {
      if (b.kind != gpu::binding_kind::uniform_buffer || !b.min_size || b.min_size % 4 ||
          b.min_size > SIZE_MAX)
        return caors::unexpected{incompatible};
      d->bytes = static_cast<std::size_t>(b.min_size);
    } else if (b.kind != gpu::binding_kind::texture_2d && b.kind != gpu::binding_kind::sampler)
      return caors::unexpected{incompatible};
  }
  if (!d->bytes)
    return caors::unexpected{incompatible};
  for (auto p : parameters) {
    if (!p.id || !valid_name(p.name) || !finite(p.initial) ||
        std::ranges::any_of(d->parameters, [&](auto& prev) {
          return prev.id == p.id || prev.name == p.name || prev.member == p.member;
        }))
      return caors::unexpected{invalid_parameter};
    auto fields = d->entry->members;
    auto f = std::ranges::find(fields, p.member, &gpu::shader_member::name);
    auto bytes = std::visit([](auto& x) { return sizeof(x); }, p.initial);
    auto align = bytes == 12 ? 16u : bytes;
    if (f == fields.end() || f->binding != binding || f->count != 1 || f->size != bytes ||
        f->offset % align || f->alignment < align)
      return caors::unexpected{incompatible};
    p.name = d->names.emplace_back(p.name);
    p.member = f->name;
    d->parameters.push_back(p);
    d->offsets.push_back(static_cast<std::size_t>(f->offset));
  }
  return material_template(std::move(d));
}
namespace {
const parameter_desc surface_fields[] = {
    {standard_surface::base_color, "base_color", "base_color", float4{1, 1, 1, 1}},
    {standard_surface::emission_metallic, "emission_metallic", "emission_metallic", float4{}},
    {standard_surface::surface_factors, "surface_factors", "surface_factors",
     float4{1, 1, 1, 0.5f}}};

bool surface_layout(const gpu::reflected_entry* info) noexcept {
  if (!info || info->bindings.size() != 1 || info->members.size() != 3)
    return false;
  auto& binding = info->bindings.front();
  if (binding.group || binding.binding || binding.kind != gpu::binding_kind::uniform_buffer ||
      binding.min_size != 48 || binding.visibility != gpu::shader_stage::fragment)
    return false;
  for (std::size_t i = 0; i < std::size(surface_fields); ++i) {
    auto f = std::ranges::find(info->members, surface_fields[i].member, &gpu::shader_member::name);
    if (f == info->members.end() || f->size != 16 || f->count != 1 || f->offset != 16 * i ||
        f->alignment != 16 || f->stride)
      return false;
  }

  return true;
}
}
bool standard_surface::matches(const material_template& t) noexcept {
  if (!t.data_ || !surface_layout(t.data_->entry))
    return false;
  for (auto& p : surface_fields) {
    auto i = locate(t.parameters(), p.id);
    if (i == t.parameters().size() || t.parameters()[i].member != p.member ||
        !std::holds_alternative<float4>(t.parameters()[i].initial))
      return false;
  }
  return true;
}
material_result<material_template> standard_surface::create(gpu::shader_library library,
                                                            std::string_view shader,
                                                            std::string_view entry) {
  auto* artifact = library.find(shader, gpu::target_shader_format());
  if (!artifact)
    return caors::unexpected{material_issue::invalid_definition};
  auto* info = artifact->reflection.find(entry, gpu::shader_stage::fragment);
  if (!surface_layout(info))
    return caors::unexpected{material_issue::incompatible};
  return material_template::create("granit.standard_surface", std::move(library), shader, entry, 0,
                                   surface_fields);
}
std::string_view material_template::family() const noexcept { return data_->family; }
std::span<const parameter_desc> material_template::parameters() const noexcept {
  return data_->parameters;
}
material_instance::material_instance(material_template d)
    : definition_(std::move(d)), overrides_(definition_.parameters().size()) {}
material_result<void> material_instance::set_alpha_mode(alpha_mode mode) {
  if (!standard_surface::matches(definition_) || mode < alpha_mode::opaque ||
      mode > alpha_mode::blend || revision_ == UINT64_MAX)
    return caors::unexpected{invalid_parameter};
  if (mode != alpha_) {
    alpha_ = mode;
    ++revision_;
    pending_.reset();
  }
  return {};
}
material_result<void> material_instance::set(parameter_id id, parameter_value value) {
  auto params = definition_.parameters();
  auto i = locate(params, id);
  if (i == params.size() || params[i].initial.index() != value.index() || !finite(value) ||
      revision_ == UINT64_MAX)
    return caors::unexpected{invalid_parameter};
  overrides_[i] = value;
  ++revision_;
  pending_.reset();
  return {};
}
material_result<parameter_value> material_instance::get(parameter_id id) const {
  auto params = definition_.parameters();
  auto i = locate(params, id);
  if (i == params.size())
    return caors::unexpected{invalid_parameter};
  return overrides_[i].value_or(params[i].initial);
}
material_result<caors::shared_byte_buffer> material_instance::pack() const {
  auto& d = *definition_.data_;
  caors::byte_buffer bytes;
  if (!bytes.try_reserve(d.bytes))
    return caors::unexpected{allocation_failed};
  bytes.resize(d.bytes);
  for (std::size_t i = 0; i < overrides_.size(); ++i) {
    auto& value = overrides_[i] ? *overrides_[i] : d.parameters[i].initial;
    std::visit([&](auto& x) { std::memcpy(bytes.data() + d.offsets[i], &x, sizeof x); }, value);
  }
  auto frozen = std::move(bytes).freeze();
  if (frozen.failed())
    return caors::unexpected{allocation_failed};
  return std::move(frozen).value();
}
material_result<migration_report> material_instance::migrate(material_template next,
                                                             migration_policy policy) {
  if (next.family() != definition_.family() || revision_ == UINT64_MAX ||
      (policy != migration_policy::preserve_all && policy != migration_policy::drop_incompatible))
    return caors::unexpected{incompatible};
  migration_report report;
  auto fields = next.parameters();
  decltype(overrides_) updated(fields.size());
  for (std::size_t i = 0; i < overrides_.size(); ++i) {
    if (!overrides_[i])
      continue;
    auto id = definition_.parameters()[i].id;
    auto j = locate(fields, id);
    if (j == fields.size())
      report.removed.push_back(id);
    else if (fields[j].initial.index() != overrides_[i]->index())
      report.incompatible.push_back(id);
    else {
      updated[j] = overrides_[i];
      report.retained.push_back(id);
    }
  }
  if (policy == migration_policy::preserve_all &&
      (!report.incompatible.empty() || !report.removed.empty()))
    return report;
  if (alpha_ != alpha_mode::opaque && !standard_surface::matches(next))
    return caors::unexpected{incompatible};
  overrides_ = std::move(updated);
  definition_ = std::move(next);
  ++revision_;
  pending_.reset();
  report.applied = true;
  return report;
}

struct material::data {
  material_template definition;
  std::uint64_t revision;
  gpu::bind_group_layout layout;
  gpu::bind_group group;
  gpu::buffer parameters;
  alpha_mode alpha;
  bool discarded;
};
alpha_mode material::alpha() const noexcept { return data_->alpha; }
bool material::discarded() const noexcept { return data_->discarded; }
gpu::buffer_ref material::parameters() const noexcept { return data_->parameters.ref(); }
gpu::bind_group_ref material::group() const noexcept { return data_->group.ref(); }
gpu::bind_group_layout_ref material::layout() const noexcept { return data_->layout.ref(); }
std::uint64_t material::revision() const noexcept { return data_->revision; }
material_template material::definition() const noexcept { return data_->definition; }
material_result<material> material_instance::current(const gpu::device& d) const {
  if (!current_)
    return caors::unexpected{not_ready};
  if (!d.contains(current_->group()))
    return caors::unexpected{device_mismatch};
  return *current_;
}
namespace {
template <class T> material_result<bool> collect(gpu::request<T>& request, T& owner) {
  if (!owner.empty())
    return true;
  auto ready = request.try_take();
  if (!ready)
    return false;
  if (ready->failed())
    return caors::unexpected{allocation_failed};
  owner = std::move(*ready).value();
  return true;
}
}
struct prepared_material::state {
  std::weak_ptr<const int> ticket;
  std::uint64_t revision{};
  gpu::queue queue;
  std::vector<material_resources> resources;
  caors::shared_byte_buffer bytes;
  std::uint32_t binding{};
  gpu::bind_group_layout_request layout_request;
  gpu::buffer_request buffer_request;
  std::optional<gpu::bind_group_request> group_request;
  gpu::bind_group_layout layout;
  gpu::buffer buffer;
  gpu::bind_group group;
  std::optional<gpu::submission> submission;
  bool ready{};
  material_result<bool> advance(const gpu::device& d) {
    if (ticket.expired())
      return caors::unexpected{stale};
    if (queue.check(d, gpu::queue_operation::graphics).failed())
      return caors::unexpected{device_mismatch};
    for (auto& r : resources)
      if (!std::visit([&](auto ref) { return d.contains(ref); }, r.resource))
        return caors::unexpected{invalid_resource};
    if (ready)
      return true;
    auto a = collect(layout_request, layout);
    if (a.failed() || !a.value())
      return a;
    auto b = collect(buffer_request, buffer);
    if (b.failed() || !b.value())
      return b;
    if (!group_request) {
      std::vector<gpu::binding> entries;
      entries.emplace_back(binding, buffer.ref(), 0, bytes.view().size());
      for (auto& r : resources)
        std::visit([&](auto ref) { entries.emplace_back(r.binding, ref); }, r.resource);
      group_request = d.request_bind_group(layout.ref(), entries);
    }
    auto g = collect(*group_request, group);
    if (g.failed() || !g.value())
      return g;
    if (!submission) {
      auto encoder = d.create_command_encoder();
      if (encoder.failed() || encoder.value().upload_buffer(buffer.ref(), 0, bytes).failed())
        return caors::unexpected{upload_failed};
      auto command = std::move(encoder).value().finish();
      if (command.failed())
        return caors::unexpected{upload_failed};
      auto receipt = queue.submit(command.value());
      if (receipt.status == gpu::submit_status::rejected_reusable &&
          receipt.issue == gpu::submit_issue::capacity)
        return false;
      if (receipt.status != gpu::submit_status::accepted)
        return caors::unexpected{upload_failed};
      submission = receipt.observer;
    }
    auto result = submission->status();
    if (!result)
      return false;
    if (result->failed())
      return caors::unexpected{upload_failed};
    ready = true;
    return true;
  }
};
prepared_material::prepared_material(std::unique_ptr<state> s) : state_(std::move(s)) {}
prepared_material::prepared_material(prepared_material&&) noexcept = default;
prepared_material& prepared_material::operator=(prepared_material&&) noexcept = default;
prepared_material::~prepared_material() = default;
material_result<bool> prepared_material::poll(const gpu::device& device) {
  if (!state_)
    return caors::unexpected{stale};
  auto result = state_->advance(device);
  if (result.failed())
    state_.reset();
  return result;
}
material_result<prepared_material>
material_instance::prepare(const gpu::device& d, std::span<const material_resources> inputs) {
  // 新资源选择撤销旧候选的发布资格，既有组合继续由快照持有。
  pending_.reset();
  auto& schema = *definition_.data_;
  if (schema.bytes > d.binding_limits().max_uniform_binding_size)
    return caors::unexpected{incompatible};
  if (inputs.size() + 1 != schema.entry->bindings.size())
    return caors::unexpected{invalid_resource};
  std::vector<gpu::binding_layout> layout;
  for (auto& b : schema.entry->bindings) {
    layout.push_back({b.binding, b.kind, b.visibility, b.min_size});
    if (b.binding == schema.binding)
      continue;
    auto it = std::ranges::find(inputs, b.binding, &material_resources::binding);
    if (it == inputs.end() ||
        std::holds_alternative<gpu::texture_view_ref>(it->resource) !=
            (b.kind == gpu::binding_kind::texture_2d) ||
        !std::visit([&](auto ref) { return d.contains(ref); }, it->resource))
      return caors::unexpected{invalid_resource};
  }
  auto bytes = pack();
  if (bytes.failed())
    return caors::unexpected{bytes.error()};
  auto state = std::make_unique<prepared_material::state>();
  pending_ = std::make_shared<const int>(0);
  state->ticket = pending_;
  state->revision = revision_;
  state->queue = d.default_queue();
  state->binding = schema.binding;
  state->bytes = std::move(bytes).value();
  state->resources.assign(inputs.begin(), inputs.end());
  state->layout_request = d.request_bind_group_layout(layout);
  state->buffer_request =
      d.request_buffer({schema.bytes, gpu::buffer_usage::uniform | gpu::buffer_usage::copy_dst});
  return prepared_material(std::move(state));
}
material_result<void> material_instance::publish(const gpu::device& d,
                                                 prepared_material&& candidate) {
  auto& s = candidate.state_;
  if (!s || !pending_ || s->ticket.lock() != pending_ || s->revision != revision_)
    return caors::unexpected{stale};
  if (!s->ready)
    return caors::unexpected{not_ready};
  auto valid = candidate.poll(d);
  if (valid.failed())
    return caors::unexpected{valid.error()};
  // 绑定组已保活实际参数区间和纹理，发布后不再暴露可写缓冲区。
  bool discarded = false;
  if (alpha_ == alpha_mode::mask) {
    auto color = std::get<float4>(get(standard_surface::base_color).value());
    auto factors = std::get<float4>(get(standard_surface::surface_factors).value());
    discarded = std::clamp(color[3], 0.f, 1.f) < std::clamp(factors[3], 0.f, 1.f);
  }
  auto next = std::make_shared<material::data>(
      material::data{definition_, revision_, std::move(s->layout), std::move(s->group),
                     std::move(s->buffer), alpha_, discarded});
  current_ = material(std::move(next));
  pending_.reset();
  s.reset();
  return {};
}
struct draw_pipeline_request::state {
  std::optional<material> snapshot;
  std::string vertex_entry, fragment_entry;
  std::vector<gpu::vertex_stream_layout> streams;
  std::vector<gpu::vertex_attribute> attributes;
  gpu::texture_format format;
  gpu::depth_state depth;
  gpu::blend_mode blend{};
  gpu::pipeline_layout_request layout;
  gpu::shader_module_request vs, fs;
  gpu::pipeline_layout owner;
  gpu::shader_module vertex, fragment;
  std::optional<gpu::graphics_pipeline_request> pipeline;
  state(std::optional<material> m, std::string_view name, gpu::texture_format color)
      : snapshot(std::move(m)), vertex_entry(name), format(color) {}
};
draw_pipeline_request::draw_pipeline_request(std::unique_ptr<state> s) : state_(std::move(s)) {}
draw_pipeline_request::draw_pipeline_request(draw_pipeline_request&&) noexcept = default;
draw_pipeline_request& draw_pipeline_request::operator=(draw_pipeline_request&&) noexcept = default;
draw_pipeline_request::~draw_pipeline_request() = default;
material_result<draw_pipeline_request>
draw_pipeline_request::begin(const gpu::device& d, material m, gpu::shader_library library,
                             std::string_view vertex, std::string_view entry,
                             gpu::texture_format format, gpu::depth_state depth) {
  auto& fragment = *m.definition().data_;
  return prepare(d, m, library, vertex, entry, format, depth, m.layout(), *fragment.artifact,
                 *fragment.entry);
}
material_result<draw_pipeline_request> draw_pipeline_request::prepare(
    const gpu::device& d, std::optional<material> m, const gpu::shader_library& library,
    std::string_view vertex, std::string_view entry, gpu::texture_format format,
    gpu::depth_state depth, gpu::bind_group_layout_ref layout, const gpu::shader_artifact& fragment,
    const gpu::reflected_entry& fs, gpu::vertex_layout vertices, gpu::blend_mode blend) {
  if (m && !d.contains(m->group()))
    return caors::unexpected{device_mismatch};
  auto* shader = library.find(vertex, gpu::target_shader_format());
  if (!shader || format > gpu::texture_format::bgra8_unorm)
    return caors::unexpected{incompatible};
  auto* info = shader->reflection.find(entry, gpu::shader_stage::vertex);
  if (!info || !info->bindings.empty())
    return caors::unexpected{incompatible};
  auto s = std::make_unique<state>(m, entry, format);
  s->streams.assign(vertices.streams.begin(), vertices.streams.end());
  s->attributes.assign(vertices.attributes.begin(), vertices.attributes.end());
  s->depth = depth;
  s->blend = blend;
  s->fragment_entry = fs.name;
  gpu::bind_group_layout_ref groups[] = {layout};
  s->layout = d.request_pipeline_layout(std::span(groups).first(fs.bindings.empty() ? 0u : 1u),
                                        fs.bindings);
  s->vs = d.request_shader_module(shader->code);
  s->fs = d.request_shader_module(fragment.code);
  return draw_pipeline_request(std::move(s));
}
std::optional<material_result<gpu::graphics_pipeline>>
draw_pipeline_request::try_take(const gpu::device& d) {
  auto fail = [&](material_issue reason) -> material_result<gpu::graphics_pipeline> {
    state_.reset();
    return caors::unexpected{reason};
  };
  if (!state_)
    return fail(stale);
  auto& s = *state_;
  if (s.snapshot && !d.contains(s.snapshot->group()))
    return fail(device_mismatch);
  if (!s.pipeline) {
    bool waiting = false;
    for (auto r :
         {collect(s.layout, s.owner), collect(s.vs, s.vertex), collect(s.fs, s.fragment)}) {
      if (r.failed())
        return fail(r.error());
      waiting |= !r.value();
    }
    if (waiting)
      return std::nullopt;
    s.pipeline = d.request_graphics_pipeline({s.owner.ref(),
                                              {s.vertex.ref(), s.vertex_entry},
                                              {s.fragment.ref(), s.fragment_entry},
                                              s.format,
                                              1,
                                              s.depth,
                                              {s.streams, s.attributes},
                                              s.blend});
  }
  auto result = s.pipeline->try_take();
  if (!result)
    return std::nullopt;
  if (result->failed())
    return fail(incompatible);
  state_.reset();
  return std::move(*result).value();
}
} // namespace granit::rendering
