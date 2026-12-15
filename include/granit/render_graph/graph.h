// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include <granit/gpu/device.h>
#include <memory>
#include <variant>

namespace granit::render_graph {
namespace detail {
struct definition;
}
/** 定义或本次导入校验的失败原因。 */
enum class issue {
  invalid_definition,
  invalid_resource,
  invalid_pass,
  conflicting_access,
  stale_version,
  missing_binding,
  duplicate_binding,
  expired_resource,
  incompatible_resource,
  alias
};
/** 保留写依赖旧内容，丢弃写不保证完整初始化。 */
enum class write_mode { preserve, discard };

/** 图内逻辑版本，不保活图或 GPU 对象。 */
class version {
  friend class builder;
  friend class graph;
  std::weak_ptr<const detail::definition> owner_;
  std::size_t index_{}, revision_{};
  version(const std::shared_ptr<detail::definition>& owner, std::size_t index)
      : owner_(owner), index_(index) {}

public:
  version() = default;
};

/** 外部资源的类型化槽，初始版本代表本次执行输入。 */
template <class Ref> class slot {
  friend class builder;
  version input_;
  explicit slot(version input) : input_(input) {}

public:
  slot() = default;
  [[nodiscard]] version initial() const noexcept { return input_; }
};
using buffer_slot = slot<gpu::buffer_ref>;
using texture_slot = slot<gpu::texture_ref>;

/** Pass 标识只供同一个构建器使用。 */
class pass {
  friend class builder;
  std::weak_ptr<const detail::definition> owner_;
  std::size_t index_{};
  pass(const std::shared_ptr<detail::definition>& owner, std::size_t index)
      : owner_(owner), index_(index) {}

public:
  pass() = default;
};

/** 单次执行的外部借用，调用者保活资源。 */
class binding {
  friend class graph;
  version input_;
  std::variant<gpu::buffer_ref, gpu::texture_ref> ref_;

public:
  binding(buffer_slot s, gpu::buffer_ref ref) : input_(s.initial()), ref_(ref) {}
  binding(texture_slot s, gpu::texture_ref ref) : input_(s.initial()), ref_(ref) {}
};

/** 冻结的图定义，可共享，不存放执行资源。 */
class graph {
  friend class builder;
  std::shared_ptr<const detail::definition> data_;
  explicit graph(std::shared_ptr<const detail::definition> data) : data_(std::move(data)) {}

public:
  /** 设备线程检查完整绑定表，拒绝失效、描述不兼容及槽间别名。只借用至返回。 */
  [[nodiscard]] caors::result<void, issue>
  validate_imports(const gpu::device& device, std::span<const binding> inputs) const noexcept;
};

/** 单线程定义图，复制名称。失败不修改已有定义。 */
class builder {
  std::shared_ptr<detail::definition> data_;
  caors::result<version, issue> access(pass, version, std::optional<write_mode>);

public:
  builder();
  builder(builder&&) noexcept = default;
  builder& operator=(builder&&) noexcept = default;
  /** 声明容量下限与必需用途。 */
  [[nodiscard]] caors::result<buffer_slot, issue>
  import_buffer(std::string_view name, std::uint64_t bytes, gpu::buffer_usage usage);
  /** 声明精确纹理形状和格式，用途允许超集。 */
  [[nodiscard]] caors::result<texture_slot, issue> import_texture(std::string_view name,
                                                                  gpu::texture_desc desc);
  /** 声明具有唯一名称的 Pass，尚未指定执行顺序。 */
  [[nodiscard]] caors::result<pass, issue> add_pass(std::string_view name);
  /** 可读任意已有版本，同一 Pass 对同一槽仅声明一次。 */
  [[nodiscard]] caors::result<void, issue> read(pass reader, version input);
  /** 从当前末版派生唯一后继，读改写使用 preserve。 */
  [[nodiscard]] caors::result<version, issue> write(pass writer, version input, write_mode mode);
  /** 拒绝空图或没有声明访问的 Pass。成功后构建器失效。 */
  [[nodiscard]] caors::result<graph, issue> finish() &&;
};
} // namespace granit::render_graph
