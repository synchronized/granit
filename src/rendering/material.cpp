// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include "../gpu/device_borrow.h"
#include "../gpu/sample_access.h"
#include "../material_layout/layout.h"
#include "../shared/reflected_entry.h"
#include "draw_access.h"
#include <algorithm>
#include <caors/containers/deque.h>
#include <caors/containers/string.h>
#include <caors/containers/vector.h>
#include <cmath>
#include <cstring>
#include <granit/rendering/material.h>
#include <string>
#include <utility>

namespace granit::rendering {
namespace {
using enum material_issue;
using detail::finite;
using detail::locate;
using detail::matrix_array;
using detail::pack_field;
using detail::same_type;
using gpu::detail::valid_name;
}
struct material_template::data : detail::layout_data {
  gpu::shader_library library;
  gpu::shader_program program;
  const gpu::shader_artifact* artifact{};
  const gpu::reflected_entry* entry{};
};
struct material_template::programs {
  caors::vector<std::pair<caors::string, material_template>> entries;
  const material_template* find(std::string_view usage) const {
    for (auto& [name, layout] : entries)
      if (name == usage)
        return &layout;
    return nullptr;
  }
};
material_result<material_template>
material_template::with_program(std::string_view usage, const material_template& layout) const {
  if (!valid_name(usage) || (programs_ && programs_->find(usage)) || layout.programs_)
    return caors::unexpected{invalid_definition};
  if (family() != layout.family())
    return caors::unexpected{incompatible};
  for (auto& field : layout.parameters()) {
    auto i = locate(parameters(), field.id);
    if (i == parameters().size() || !same_type(parameters()[i].initial, field.initial))
      return caors::unexpected{incompatible};
  }
  for (auto& field : layout.resource_parameters()) {
    auto* source = data_->resource(field.id);
    if (!source || source->kind != field.kind || source->sampling != field.sampling)
      return caors::unexpected{incompatible};
  }
  auto list = std::make_shared<programs>();
  if (programs_)
    list->entries = programs_->entries;
  list->entries.emplace_back(usage, layout);
  auto result = *this;
  result.programs_ = std::move(list);
  return result;
}
material_result<parameter_id> material_template::find_parameter(std::string_view name) const {
  for (const auto& field : parameters())
    if (field.name == name)
      return field.id;
  for (const auto& resource : resource_parameters())
    if (resource.name == name)
      return resource.id;
  return caors::unexpected{material_issue::invalid_parameter};
}

material_result<material_template> material_template::create(material_template_desc desc) {
  if (desc.library.has_programs())
    return caors::unexpected{invalid_definition};
  return create_impl({}, std::move(desc));
}
material_result<material_template> material_template::create(gpu::shader_program program,
                                                             material_template_desc desc) {
  if (!program || !program->vertex || !program->fragment || desc.library || !desc.shader.empty() ||
      !desc.entry.empty() || program->fragment->code.format() != gpu::target_shader_format())
    return caors::unexpected{invalid_definition};
  return create_impl(std::move(program), std::move(desc));
}
material_result<material_template> material_template::create_impl(gpu::shader_program program,
                                                                  material_template_desc desc) {
  auto& [family, library, shader, entry, binding, parameters, resources, alpha, group] = desc;
  if (!valid_name(family) || parameters.empty())
    return caors::unexpected{invalid_definition};
  auto d = std::make_shared<data>();
  d->library = std::move(library);
  d->program = std::move(program);
  d->artifact = d->program ? d->program->fragment : d->library.find(shader);
  if (!d->artifact)
    return caors::unexpected{invalid_definition};
  // GRSH 每阶段只编码一个实际入口，名称可能与源码入口不同。
  if (d->program)
    entry = d->artifact->reflection.entries().front().name;
  d->entry = d->artifact->reflection.find(entry, gpu::shader_stage::fragment);
  if (!d->entry)
    return caors::unexpected{incompatible};
  if (auto error = d->initialize(d->artifact->code.format(), *d->entry,
                                 {family, parameters, resources, alpha, group, binding}, false))
    return caors::unexpected{error->issue};
  return material_template(std::move(d));
}
const gpu::reflected_entry* detail::draw_access::reflection(const material_template& t) noexcept {
  return t.data_ ? t.data_->entry : nullptr;
}
material_layout material_template::layout() const noexcept { return material_layout(data_); }
std::uint32_t material_template::group_index() const noexcept { return data_->group; }
std::string_view material_template::family() const noexcept { return data_->family; }
std::span<const parameter_desc> material_template::parameters() const noexcept {
  return data_->parameters;
}
std::span<const resource_parameter_desc> material_template::resource_parameters() const noexcept {
  return data_->resources;
}
struct material_instance::selection {
  struct entry {
    material_resources input;
    // capture 会改写 input 的身份，另存原始引用，仅用于比较重复选择。
    std::optional<decltype(material_resources::resource)> original;
    gpu::detail::sample_access dependency;
  };
  caors::vector<entry> entries;

  bool valid_for(const gpu::device& d) const {
    return std::ranges::all_of(entries, [&](const entry& e) {
      return !e.original || std::visit([&](auto ref) { return d.contains(ref); }, e.input.resource);
    });
  }
};
material_instance::material_instance(material_instance&&) noexcept = default;
material_instance& material_instance::operator=(material_instance&&) noexcept = default;
material_instance::~material_instance() = default;
material_instance::material_instance(material_template d)
    : definition_(std::move(d)), overrides_(definition_.parameters().size()) {}
material_result<void> material_instance::set_sidedness(surface_sidedness value) {
  if (value < surface_sidedness::unchanged || value > surface_sidedness::double_sided)
    return caors::unexpected{invalid_parameter};
  if (value == sidedness_)
    return {};
  if (revision_ == UINT64_MAX)
    return caors::unexpected{invalid_parameter};
  sidedness_ = value;
  ++revision_;
  pending_.reset();
  return {};
}
material_result<void> material_instance::set_alpha_mode(alpha_mode mode) {
  if (!definition_.data_->alpha || mode < alpha_mode::opaque || mode > alpha_mode::blend ||
      revision_ == UINT64_MAX)
    return caors::unexpected{invalid_parameter};
  if (mode != alpha_) {
    alpha_ = mode;
    ++revision_;
    pending_.reset();
  }
  return {};
}
material_result<void> detail::draw_access::edit(material_instance& instance, alpha_mode alpha,
                                                surface_sidedness sides,
                                                std::span<const parameter_edit> parameters,
                                                const gpu::device* device,
                                                std::span<const material_resources> resources,
                                                std::span<const parameter_id> clears) {
  if (!instance.definition_.data_->alpha || alpha < alpha_mode::opaque ||
      alpha > alpha_mode::blend || sides < surface_sidedness::unchanged ||
      sides > surface_sidedness::double_sided ||
      (!device && (!resources.empty() || !clears.empty())))
    return caors::unexpected{invalid_parameter};
  const auto before = instance.revision_;
  const bool changed = alpha != instance.alpha_ || sides != instance.sidedness_;
  if (changed && before == UINT64_MAX)
    return caors::unexpected{invalid_parameter};

  // 单控制线程内，所有可能失败的操作都在原有编辑中完成。其后仅写枚举，
  // 仅状态改变时才需要自行推进修订并撤回候选。
  auto result =
      device ? instance.edit(*device, resources, parameters, clears) : instance.edit(parameters);
  if (result.failed() || !changed)
    return result;
  instance.alpha_ = alpha;
  instance.sidedness_ = sides;
  if (instance.revision_ == before) {
    ++instance.revision_;
    instance.pending_.reset();
  }
  return {};
}
material_result<void> material_instance::set(parameter_id id, parameter_value value) {
  const parameter_edit item{id, std::move(value)};
  return edit({&item, 1});
}
material_result<bool> material_instance::has_override(parameter_id id) const {
  if (definition_.data_->resource(id))
    return selected_ &&
           std::ranges::any_of(selected_->entries, [&](const auto& e) { return e.input.id == id; });
  auto i = locate(definition_.parameters(), id);
  if (i == overrides_.size())
    return caors::unexpected{invalid_parameter};
  return overrides_[i].has_value();
}
material_result<void> material_instance::clear_override(parameter_id id) {
  const parameter_edit item{id, std::nullopt};
  return edit({&item, 1});
}
material_result<parameter_value> material_instance::get(parameter_id id) const {
  auto params = definition_.parameters();
  auto i = locate(params, id);
  if (i == params.size())
    return caors::unexpected{invalid_parameter};
  return overrides_[i].value_or(params[i].initial);
}
material_result<bool>
material_instance::validate_edits(std::span<const parameter_edit> parameters) const {
  const auto fields = definition_.parameters();
  if (parameters.size() > fields.size())
    return caors::unexpected{invalid_parameter};
  bool changed = false;
  for (std::size_t i = 0; i < parameters.size(); ++i) {
    const auto& item = parameters[i];
    auto index = locate(fields, item.id);
    auto before = parameters.first(i);
    if (index == fields.size() ||
        std::ranges::find(before, item.id, &parameter_edit::id) != before.end() ||
        (item.value && (!same_type(*item.value, fields[index].initial) || !finite(*item.value))))
      return caors::unexpected{invalid_parameter};
    // 比较覆盖本身，不能把首次显式写入默认值误判为无变化。
    changed |= overrides_[index] != item.value;
  }
  if (changed && revision_ == UINT64_MAX)
    return caors::unexpected{invalid_parameter};
  return changed;
}
void material_instance::commit_edits(std::span<const parameter_edit> parameters) {
  auto fields = definition_.parameters();
  // 矩阵数组复制可能分配，先完成全部复制，再用不抛异常的移动提交。
  // 不同资源间的容器移动赋值可能再分配。原位移动构造只接管已准备的存储。
  static_assert(std::is_nothrow_move_constructible_v<parameter_value>);
  auto commit = [&](parameter_id id, std::optional<parameter_value>& value) noexcept {
    auto& target = overrides_[locate(fields, id)];
    if (value)
      target.emplace(std::move(*value));
    else
      target.reset();
  };
  auto needs_copy = [](const auto& item) {
    return item.value && std::visit([]<class T>(const T&) { return matrix_array<T>; }, *item.value);
  };
  if (!std::ranges::any_of(parameters, needs_copy)) {
    for (const auto& item : parameters)
      overrides_[locate(fields, item.id)] = item.value;
  } else if (parameters.size() == 1) {
    auto value = parameters.front().value;
    commit(parameters.front().id, value);
  } else {
    caors::vector<parameter_edit> staged(parameters.begin(), parameters.end());
    for (auto& item : staged)
      commit(item.id, item.value);
  }
  ++revision_;
  pending_.reset();
}
material_result<void> material_instance::edit(std::span<const parameter_edit> parameters) {
  auto changed = validate_edits(parameters);
  if (changed.failed())
    return caors::unexpected{changed.error()};
  if (changed.value())
    commit_edits(parameters);
  return {};
}
material_result<void> material_instance::edit(const gpu::device& d,
                                              std::span<const material_resources> resources,
                                              std::span<const parameter_edit> parameters,
                                              std::span<const parameter_id> clears) {
  if (selected_ && !selected_->valid_for(d))
    return caors::unexpected{device_mismatch};
  if (resources.empty() && clears.empty())
    return edit(parameters);
  if (resources.size() > definition_.resource_parameters().size() ||
      clears.size() > definition_.resource_parameters().size() - resources.size())
    return caors::unexpected{invalid_resource};
  auto changed = validate_edits(parameters);
  if (changed.failed())
    return caors::unexpected{changed.error()};
  // 在副本中取得所有新依赖。失败时只释放临时身份，旧选择及候选仍有效。
  std::unique_ptr<selection> next;
  for (std::size_t i = 0; i < clears.size(); ++i) {
    auto id = clears[i];
    auto before = clears.first(i);
    if (!definition_.data_->resource(id) || std::ranges::find(before, id) != before.end() ||
        std::ranges::find(resources, id, &material_resources::id) != resources.end())
      return caors::unexpected{invalid_resource};
    auto matches = [&](const auto& e) { return e.input.id == id; };
    if (!selected_ || !std::ranges::any_of(selected_->entries, matches))
      continue;
    if (revision_ == UINT64_MAX)
      return caors::unexpected{invalid_parameter};
    if (!next)
      next = std::make_unique<selection>(*selected_);
    std::erase_if(next->entries, matches);
  }
  for (std::size_t i = 0; i < resources.size(); ++i) {
    const auto& input = resources[i];
    auto before = resources.first(i);
    auto* field = definition_.data_->resource(input.id);
    if (!field || std::ranges::find(before, input.id, &material_resources::id) != before.end() ||
        std::holds_alternative<gpu::texture_view_ref>(input.resource) !=
            (field->kind == gpu::binding_kind::texture))
      return caors::unexpected{invalid_resource};
    auto matches = [&](const auto& old) { return old.input.id == input.id; };
    if (selected_) {
      auto old = std::ranges::find_if(selected_->entries, matches);
      if (old != selected_->entries.end() && old->original == input.resource) {
        // 内部仍保活的资源，其公开引用可能已失效。
        if (!std::visit([&](auto ref) { return d.contains(ref); }, input.resource))
          return caors::unexpected{invalid_resource};
        continue;
      }
    }
    if (revision_ == UINT64_MAX)
      return caors::unexpected{invalid_parameter};
    if (!next)
      next = selected_ ? std::make_unique<selection>(*selected_) : std::make_unique<selection>();
    selection::entry item{input, input.resource, {}};
    auto code =
        std::visit([&](auto& ref) { return item.dependency.capture(d, ref, field->sampling); },
                   item.input.resource);
    if (code != caors::errc::success)
      return caors::unexpected{code == caors::errc::out_of_memory ? allocation_failed
                                                                  : invalid_resource};
    auto slot = std::ranges::find_if(next->entries, matches);
    if (slot == next->entries.end())
      next->entries.push_back(std::move(item));
    else
      *slot = std::move(item);
  }
  // 首次重绑必须一次解决全部待恢复项，避免把半套资源安装为新设备选择。
  if (next && !resources.empty() &&
      std::ranges::any_of(next->entries, [](const auto& item) { return !item.original; }))
    return caors::unexpected{invalid_resource};
  if (!next && !changed.value())
    return {};
  commit_edits(parameters);
  if (next)
    selected_ = next->entries.empty() ? nullptr : std::move(next);
  return {};
}
void material_instance::detach_device() noexcept {
  pending_.reset();
  current_.reset();
  if (selected_)
    for (auto& item : selected_->entries) {
      item.original.reset();
      item.input.resource = {};
      item.dependency = {};
    }
}
caors::vector<parameter_id> material_instance::pending_resources() const {
  caors::vector<parameter_id> ids;
  if (selected_)
    for (const auto& item : selected_->entries)
      if (!item.original)
        ids.push_back(item.input.id);
  return ids;
}
material_result<void> material_instance::clear_resource(parameter_id id) {
  if (!definition_.data_->resource(id))
    return caors::unexpected{invalid_resource};
  if (!selected_)
    return {};
  auto& entries = selected_->entries;
  auto it = std::ranges::find_if(entries, [&](const auto& e) { return e.input.id == id; });
  if (it == entries.end())
    return {};
  if (revision_ == UINT64_MAX)
    return caors::unexpected{invalid_parameter};
  entries.erase(it);
  if (entries.empty())
    selected_.reset();
  ++revision_;
  pending_.reset();
  return {};
}
material_result<caors::shared_byte_buffer> material_instance::pack() const {
  return pack_layout(definition_);
}
material_result<caors::shared_byte_buffer> material_instance::pack(std::string_view usage) const {
  auto* layout = definition_.programs_ ? definition_.programs_->find(usage) : nullptr;
  if (!layout)
    return caors::unexpected{invalid_definition};
  return pack_layout(*layout);
}
material_result<caors::shared_byte_buffer>
material_instance::pack_layout(const material_template& layout) const {
  auto& d = *layout.data_;
  caors::byte_buffer bytes;
  if (!bytes.try_reserve(d.bytes))
    return caors::unexpected{allocation_failed};
  bytes.resize(d.bytes);
  std::memset(bytes.data(), 0, d.bytes);
  for (std::size_t i = 0; i < d.parameters.size(); ++i) {
    auto index = &layout == &definition_ ? i : locate(definition_.parameters(), d.parameters[i].id);
    auto& value = overrides_[index] ? *overrides_[index] : definition_.parameters()[index].initial;
    pack_field(bytes.data() + d.fields[i].offset, d.fields[i], value);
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
    if (next.data_->resource(id))
      report.incompatible.push_back(id);
    else if (j == fields.size())
      report.removed.push_back(id);
    else if (!same_type(fields[j].initial, *overrides_[i]))
      report.incompatible.push_back(id);
    else {
      updated[j] = overrides_[i];
      report.retained.push_back(id);
    }
  }
  if (selected_) {
    for (const auto& entry : selected_->entries) {
      auto id = entry.input.id;
      auto* dst = next.data_->resource(id);
      if (!dst && locate(fields, id) == fields.size())
        report.removed.push_back(id);
      else if (!dst || dst->kind != definition_.data_->resource(id)->kind ||
               dst->sampling != definition_.data_->resource(id)->sampling)
        report.incompatible.push_back(id);
      else
        report.retained.push_back(id);
    }
  }
  if (policy == migration_policy::preserve_all &&
      (!report.incompatible.empty() || !report.removed.empty()))
    return report;
  if (alpha_ != alpha_mode::opaque && !next.data_->alpha)
    return caors::unexpected{incompatible};
  if (selected_) {
    std::erase_if(selected_->entries, [&](const auto& entry) {
      return std::ranges::find(report.retained, entry.input.id) == report.retained.end();
    });
    if (selected_->entries.empty())
      selected_.reset();
  }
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
  surface_sidedness sidedness;
  bool discarded;
  caors::shared_byte_buffer constants;
  caors::vector<material> projections;
};
std::span<const std::byte> detail::draw_access::constants(const material& m) noexcept {
  auto view = m.data_->constants.view();
  return {view.data(), view.size()};
}
material_result<material> material::program(std::string_view usage) const {
  auto& list = data_->definition.programs_;
  if (list) {
    for (std::size_t i = 0; i < list->entries.size(); ++i)
      if (list->entries[i].first == usage)
        return data_->projections[i];
  }
  return caors::unexpected{invalid_definition};
}
surface_sidedness material::sidedness() const noexcept { return data_->sidedness; }
alpha_mode material::alpha() const noexcept { return data_->alpha; }
bool material::discarded() const noexcept { return data_->discarded; }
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
  struct resolved_resource {
    std::uint32_t binding;
    decltype(material_resources::resource) resource;
  };
  caors::vector<resolved_resource> resources;
  caors::shared_byte_buffer bytes;
  std::uint32_t binding{};
  gpu::bind_group_layout_request layout_request;
  gpu::buffer_request buffer_request;
  std::optional<gpu::bind_group_request> group_request;
  gpu::bind_group_layout layout;
  gpu::buffer buffer;
  gpu::bind_group group;
  std::optional<gpu::submission> submission;
  caors::vector<std::unique_ptr<state>> projections;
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
      caors::vector<gpu::binding> entries;
      entries.reserve(1 + resources.size());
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
      if (receipt.retry_after_poll())
        return false;
      if (!receipt.accepted())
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
std::optional<caors::result<prepared_material, material_issue>> prepared_material::advance_async() {
  gpu::detail::device_borrow borrow(state_ ? state_->queue : gpu::queue{});
  auto ready = poll(borrow.get());
  if (!ready)
    return material_result<prepared_material>{caors::unexpected{ready.error()}};
  if (!ready.value())
    return std::nullopt;
  return std::move(*this);
}

void prepared_material::watch(gpu::detail::notification& node, bool attach) noexcept {
  // poll 按主用途、附加用途顺序推进，只等待首个未就绪用途当前停留的步骤。
  auto* part = state_.get();
  if (part->ready) {
    for (auto& projection : part->projections)
      if (!projection->ready) {
        part = projection.get();
        break;
      }
  }
  using gpu::detail::async_access;
  auto* waiter = attach ? &node : nullptr;
  if (part->layout.empty())
    async_access::attach(part->layout_request, waiter);
  else if (part->buffer.empty())
    async_access::attach(part->buffer_request, waiter);
  else if (part->group.empty())
    async_access::attach(*part->group_request, waiter);
  else
    async_access::watch_upload(part->queue, part->submission, node, attach);
}
material_result<bool> prepared_material::poll(const gpu::device& device) {
  if (!state_)
    return caors::unexpected{stale};
  auto result = state_->advance(device);
  for (auto& projection : state_->projections) {
    if (result.failed() || !result.value())
      break;
    result = projection->advance(device);
  }
  if (result.failed())
    state_.reset();
  return result;
}
material_result<prepared_material>
material_instance::prepare(const gpu::device& d, std::span<const material_resources> inputs) {
  if (selected_ && !selected_->valid_for(d))
    return caors::unexpected{device_mismatch};
  auto& schema = *definition_.data_;
  auto count = selected_ ? selected_->entries.size() : 0;
  if (inputs.size() != schema.resources.size() - count)
    return caors::unexpected{invalid_resource};
  caors::vector<const material_resources*> sources;
  sources.reserve(schema.resources.size());
  for (const auto& field : schema.resources) {
    const material_resources* source = nullptr;
    if (selected_) {
      auto it = std::ranges::find_if(selected_->entries,
                                     [&](const auto& e) { return e.input.id == field.id; });
      if (it != selected_->entries.end()) {
        if (!it->original)
          return caors::unexpected{invalid_resource};
        source = &it->input;
      }
    }
    if (!source) {
      auto it = std::ranges::find(inputs, field.id, &material_resources::id);
      if (it == inputs.end() ||
          std::holds_alternative<gpu::texture_view_ref>(it->resource) !=
              (field.kind == gpu::binding_kind::texture) ||
          !std::visit([&](auto ref) { return d.contains(ref); }, it->resource))
        return caors::unexpected{invalid_resource};
      source = &*it;
    }
    sources.push_back(source);
  }
  // 先校验所有逻辑输入。各用途复用同一票据，整批成功接纳后才替换旧候选。
  auto ticket = std::make_shared<const int>(0);
  using pending = prepared_material::state;
  auto build = [&](const material_template& target) -> material_result<std::unique_ptr<pending>> {
    auto& program = *target.data_;
    if (program.bytes > d.binding_limits().max_uniform_binding_size)
      return caors::unexpected{incompatible};
    auto bytes = pack_layout(target);
    if (bytes.failed())
      return caors::unexpected{bytes.error()};
    auto part = std::make_unique<pending>();
    part->ticket = ticket;
    part->revision = revision_;
    part->queue = d.default_queue();
    part->binding = program.binding;
    part->bytes = std::move(bytes).value();
    // 一个逻辑资源可能对应多个绑定槽，各用途按自己的物理布局预留。
    std::size_t slots = 0;
    for (const auto& field : program.resources)
      slots += field.bindings.size();
    part->resources.reserve(slots);
    for (const auto& field : program.resources) {
      auto src = schema.resource(field.id);
      auto& resource = sources[static_cast<std::size_t>(src - schema.resources.data())]->resource;
      for (auto slot : field.bindings)
        part->resources.push_back({slot, resource});
    }
    caors::vector<gpu::binding_layout> layout;
    layout.reserve(1 + slots);
    for (const auto& b : program.entry->bindings)
      if (b.group == program.group)
        layout.push_back({b.binding, b.kind, b.visibility, b.min_size, false, b.sampling});
    part->layout_request = d.request_bind_group_layout(layout);
    part->buffer_request =
        d.request_buffer({program.bytes, gpu::buffer_usage::uniform | gpu::buffer_usage::copy_dst});
    return part;
  };
  auto main = build(definition_);
  if (main.failed())
    return caors::unexpected{main.error()};
  auto state = std::move(main).value();
  if (definition_.programs_) {
    for (auto& entry : definition_.programs_->entries) {
      auto part = build(entry.second);
      if (part.failed())
        return caors::unexpected{part.error()};
      state->projections.push_back(std::move(part).value());
    }
  }
  pending_ = std::move(ticket);
  return prepared_material(std::move(state));
}
material_result<void> material_instance::publish(const gpu::device& d,
                                                 prepared_material&& candidate) {
  return publish_impl(d, candidate, false);
}
std::optional<material_result<material>>
material_instance::try_publish(const gpu::device& d, prepared_material& candidate) {
  auto result = publish_impl(d, candidate, true);
  if (result.failed()) {
    if (result.error() == not_ready)
      return std::nullopt;
    return material_result<material>{caors::unexpected{result.error()}};
  }
  return *current_;
}
material_result<void> material_instance::publish_impl(const gpu::device& d,
                                                      prepared_material& candidate, bool advance) {
  auto& s = candidate.state_;
  if (!s || !pending_ || s->ticket.lock() != pending_ || s->revision != revision_)
    return caors::unexpected{stale};
  if (!advance &&
      (!s->ready || std::ranges::any_of(s->projections, [](auto& p) { return !p->ready; })))
    return caors::unexpected{not_ready};
  auto valid = candidate.poll(d);
  if (valid.failed())
    return caors::unexpected{valid.error()};
  if (!valid.value())
    return caors::unexpected{not_ready};
  // 绑定组已保活实际参数区间和纹理，发布后不再暴露可写缓冲区。
  bool discarded = false;
  if (alpha_ == alpha_mode::mask && !definition_.data_->alpha->sampled) {
    auto color = std::get<caors::vec4>(get(definition_.data_->alpha->opacity).value());
    auto factors = std::get<caors::vec4>(get(definition_.data_->alpha->cutoff).value());
    discarded = std::clamp(color[3], 0.f, 1.f) < std::clamp(factors[3], 0.f, 1.f);
  }
  auto snapshot = [&](const material_template& target, prepared_material::state& part) {
    return std::make_shared<material::data>(material::data{
        target,
        revision_,
        std::move(part.layout),
        std::move(part.group),
        std::move(part.buffer),
        alpha_,
        sidedness_,
        discarded,
        // 复用上传数据，让贴图通道能按已发布的常量选择顶点输入。
        target.resource_parameters().empty() ? caors::shared_byte_buffer{} : std::move(part.bytes),
        {}});
  };
  auto next = snapshot(definition_, *s);
  for (std::size_t i = 0; i < s->projections.size(); ++i)
    next->projections.push_back(
        material(snapshot(definition_.programs_->entries[i].second, *s->projections[i])));
  current_ = material(std::move(next));
  pending_.reset();
  s.reset();
  return {};
}
struct draw_pipeline_request::state {
  gpu::queue queue;
  std::optional<material> snapshot;
  caors::string vertex_entry, fragment_entry;
  caors::vector<gpu::pipeline_constant> vertex_constants, fragment_constants;
  caors::vector<gpu::vertex_stream_layout> streams;
  caors::vector<gpu::vertex_attribute> attributes;
  gpu::texture_format format;
  gpu::depth_state depth;
  gpu::blend_mode blend{};
  gpu::raster_state raster{};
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
std::optional<caors::result<gpu::graphics_pipeline, material_issue>>
draw_pipeline_request::advance_async() {
  gpu::detail::device_borrow borrow(state_ ? state_->queue : gpu::queue{});
  return try_take(borrow.get());
}

// 只在 try_take 返回等待后订阅。再次取值前先解除所有分支，期间请求不移动。
void draw_pipeline_request::watch(gpu::detail::notification* waiter) noexcept {
  auto& s = *state_;
  using gpu::detail::async_access;
  if (s.pipeline) {
    async_access::attach(*s.pipeline, waiter);
    return;
  }
  if (s.owner.empty())
    async_access::attach(s.layout, waiter);
  if (s.vertex.empty())
    async_access::attach(s.vs, waiter);
  if (s.fragment.empty())
    async_access::attach(s.fs, waiter);
}

material_result<draw_pipeline_request> draw_pipeline_request::begin(
    const gpu::device& d, material m, gpu::texture_format format, gpu::depth_state depth,
    std::span<const gpu::bind_group_layout_ref> groups, gpu::vertex_layout vertices,
    gpu::graphics_specialization specialization) {
  auto& fragment = *m.definition().data_;
  if (!fragment.program ||
      (groups.empty() ? fragment.group != 0
                      : (fragment.group >= groups.size() || groups[fragment.group] != m.layout())))
    return caors::unexpected{incompatible};
  auto* vertex = fragment.program->vertex;
  return detail::draw_access::prepare(d, m, vertex, vertex->reflection.entries().front().name,
                                      format, depth, m.layout(), *fragment.artifact,
                                      *fragment.entry, vertices, {}, groups, specialization);
}
material_result<draw_pipeline_request> draw_pipeline_request::begin(
    const gpu::device& d, material m, gpu::shader_library library, std::string_view vertex,
    std::string_view entry, gpu::texture_format format, gpu::depth_state depth,
    std::span<const gpu::bind_group_layout_ref> groups, gpu::vertex_layout vertices,
    gpu::graphics_specialization specialization) {
  auto& fragment = *m.definition().data_;
  if (fragment.program || library.has_programs() ||
      (groups.empty() ? fragment.group != 0
                      : (fragment.group >= groups.size() || groups[fragment.group] != m.layout())))
    return caors::unexpected{incompatible};
  return detail::draw_access::prepare(d, m, library.find(vertex), entry, format, depth, m.layout(),
                                      *fragment.artifact, *fragment.entry, vertices, {}, groups,
                                      specialization);
}
material_result<draw_pipeline_request> detail::draw_access::prepare(
    const gpu::device& d, std::optional<material> m, const gpu::shader_artifact* shader,
    std::string_view entry, gpu::texture_format format, gpu::depth_state depth,
    gpu::bind_group_layout_ref layout, const gpu::shader_artifact& fragment,
    const gpu::reflected_entry& fs, gpu::vertex_layout vertices, gpu::blend_mode blend,
    std::span<const gpu::bind_group_layout_ref> groups, gpu::graphics_specialization specialization,
    gpu::raster_state raster) {
  if (m && !d.contains(m->group()))
    return caors::unexpected{device_mismatch};
  if (!shader ||
      (format == gpu::texture_format::none
           ? depth.compare == gpu::compare_mode::disabled || blend != gpu::blend_mode::replace
           : !gpu::is_color_format(format)))
    return caors::unexpected{incompatible};
  auto* info = shader->reflection.find(entry, gpu::shader_stage::vertex);
  if (!info || (groups.empty() && !info->bindings.empty()))
    return caors::unexpected{incompatible};
  const gpu::reflected_entry stages[] = {*info, fs};
  if (d.check_shader_bindings(stages).failed())
    return caors::unexpected{incompatible};
  auto s = std::make_unique<draw_pipeline_request::state>(m, entry, format);
  s->queue = d.default_queue();
  s->streams.assign(vertices.streams.begin(), vertices.streams.end());
  s->attributes.assign(vertices.attributes.begin(), vertices.attributes.end());
  s->depth = depth;
  s->blend = blend;
  s->raster = raster;
  s->fragment_entry = fs.name;
  s->vertex_constants.assign(specialization.vertex.begin(), specialization.vertex.end());
  s->fragment_constants.assign(specialization.fragment.begin(), specialization.fragment.end());
  if (groups.empty()) {
    s->layout = d.request_pipeline_layout({&layout, fs.bindings.empty() ? 0u : 1u}, fs.bindings);
  } else {
    // 同一槽可能被两个阶段读取，分别核对阶段可见性和最小范围。
    caors::vector<gpu::shader_binding> required(info->bindings.begin(), info->bindings.end());
    required.insert(required.end(), fs.bindings.begin(), fs.bindings.end());
    s->layout = d.request_pipeline_layout(groups, required);
  }
  // 具体布局可能缺槽或可见性不足。立即失败时无需再请求模块，等待中则并行推进。
  if (auto ready = s->layout.try_take()) {
    if (ready->failed()) {
      const auto reason = ready->error().reason.code();
      if (reason == caors::make_error_code(caors::errc::invalid_argument) ||
          reason == caors::make_error_code(caors::errc::unsupported))
        return caors::unexpected{incompatible};
      return caors::unexpected{allocation_failed};
    }
    s->owner = std::move(*ready).value();
  }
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
                                              s.blend,
                                              {s.vertex_constants, s.fragment_constants},
                                              s.raster});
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
