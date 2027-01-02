// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include <array>
#include <caors/containers/string.h>
#include <caors/containers/vector.h>
#include <caors/core/unique_function.h>
#include <granit/gpu/device.h>
#include <memory>
#include <optional>
#include <span>
#include <string_view>
#include <variant>

namespace granit::render_graph {
namespace detail {
struct definition;
struct recording;
struct command;
struct plan;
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
  alias,
  invalid_range,
  uninitialized,
  invalid_output,
  cycle,
  undeclared_access,
  recording_failed,
  allocation_failed,
  budget_exceeded,
  invalid_execution
};
/** 可选的失败位置。每次调用清空，名称独立于图和计划。未定位的字段为空。
 * cycle 按依赖方向给出一条闭环，末尾重复起点。 */
struct diagnostic {
  caors::string pass_name, resource_name;
  caors::vector<caors::string> cycle;
};
/** 保留写依赖旧内容，丢弃写不保证完整初始化。 */
enum class write_mode { preserve, discard };

/** full 承诺完整写入声明范围，录制时复核。 */
enum class coverage { partial, full };
struct buffer_range {
  std::uint64_t offset{}, size{};
};
using access_range = std::variant<std::monostate, buffer_range, gpu::texture_view_desc>;
/** 图内逻辑版本，不保活图或 GPU 对象。 */
class version {
  friend class builder;
  friend class graph;
  friend class execution;
  friend class recorder;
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
  friend class execution;
  friend class graph;
  version input_;
  std::variant<gpu::buffer_ref, gpu::texture_ref> ref_;

public:
  binding(buffer_slot s, gpu::buffer_ref ref) : input_(s.initial()), ref_(ref) {}
  binding(texture_slot s, gpu::texture_ref ref) : input_(s.initial()), ref_(ref) {}
};

/** 按组号保存绘制输入的引用副本。资源仍由调用方保活至编码完成。 */
class draw_bindings {
  using group = gpu::bind_group_ref;
  // 单组和标准 Forward 双组在绘制记录内保存，避免逐批分配。
  struct local {
    std::array<group, 2> refs{};
    std::size_t size{};
  };
  using list = caors::vector<group>;
  std::variant<local, list> data_{local{}};

public:
  draw_bindings() = default;
  draw_bindings(group ref) noexcept : data_(local{{ref}, ref == group{} ? 0u : 1u}) {}
  draw_bindings(group first, group second) noexcept : data_(local{{first, second}, 2}) {}
  /** 复制全部槽位，空引用不会改变后续组号。 */
  explicit draw_bindings(std::span<const group> refs) {
    auto& small = std::get<local>(data_);
    if (refs.size() > small.refs.size()) {
      data_.emplace<list>(refs.begin(), refs.end());
      return;
    }
    for (auto ref : refs)
      small.refs[small.size++] = ref;
  }
  /** 借用至本对象被修改或销毁。 */
  [[nodiscard]] std::span<const group> groups() const noexcept {
    if (auto* small = std::get_if<local>(&data_))
      return std::span(small->refs).first(small->size);
    return std::get<list>(data_);
  }
};

struct opaque_draw {
  gpu::graphics_pipeline_ref pipeline;
  draw_bindings inputs;
  std::uint32_t vertices;
  caors::vector<gpu::vertex_source> streams{};
  std::optional<gpu::index_source> indices{};
  std::uint32_t first{}, count{}, instances = 1;
  std::optional<gpu::scissor_rect> clip{};
};
/** 仅在回调内可用。错误会使整批录制失败，后续操作无效。 */
class recorder {
  friend class compiled_plan;
  detail::recording& state_;
  bool check(const version&, access_range, bool write, bool sample = false);
  void record_opaque(std::optional<version>, version, std::span<const opaque_draw>);
  explicit recorder(detail::recording& state) : state_(state) {}

public:
  recorder(const recorder&) = delete;
  /** 清零本 Pass 产出的缓冲区版本。 */
  void clear_buffer(version dst, buffer_range range);
  /** 复制已声明的输入范围到输出版本。 */
  void copy_buffer(version src, buffer_range range, version dst, std::uint64_t offset);
  /** 由统一提交回执取得数据，每次执行最多一次。 */
  void read_buffer(version src, buffer_range range);
  /** 清除单层单级颜色附件。 */
  void clear_texture(version dst, std::uint32_t mip = 0, std::uint32_t layer = 0);
  /** 清除并绘制三角列表。组仅允许图外不可变输入，调用方保活管线和组至编码。 */
  void draw_color(version dst, gpu::graphics_pipeline_ref pipeline, gpu::render_bindings inputs,
                  std::uint32_t vertices, std::uint32_t mip = 0, std::uint32_t layer = 0);
  /** 清除并保存单层单级 Depth32。复制批次，借用纯深度管线和组至编码。 */
  void draw_depth(version depth, std::span<const opaque_draw> draws);
  /** 先清除并预写深度，再清除颜色并加载同一深度。两组绘制需使用一致的顶点变换。 */
  void draw_prepassed(version color, version depth, std::span<const opaque_draw> early,
                      std::span<const opaque_draw> draws);
  /** 终端窗口绘制。深度决定同尺寸输出，首次清除颜色，可选独立深度预写。 */
  void draw_surface(version depth, std::span<const opaque_draw> draws,
                    std::span<const opaque_draw> early = {});
  /** 清除并保留颜色和深度。复制绘制列表，组只允许图外不可变输入。 */
  void draw_opaque(version color, version depth, std::span<const opaque_draw> draws);
  /** 单层单级颜色绘制。若绑定深度，两附件须保留。复制批次并借用组和管线至编码。 */
  void draw_layer(version color, gpu::texture_format format, std::uint32_t width,
                  std::uint32_t height, std::span<const opaque_draw> draws,
                  std::optional<version> depth = {});
  /** 全屏三角形。组 0 绑定 0 读取同尺寸颜色版本，绑定 1 复制四个浮点数。
   *  调用方保活管线与布局至编码，图在执行准备时解析输入。 */
  void draw_fullscreen(version src, version dst, gpu::graphics_pipeline_ref pipeline,
                       gpu::bind_group_layout_ref layout, std::array<float, 4> constants);
  /** 在副作用通道中声明一次全屏输出。输入与 draw_fullscreen 相同。
   * 目标由宿主在提交时提供。output 默认为输入大小，指定时着色器负责缩放。 */
  void draw_to_surface(version src, gpu::graphics_pipeline_ref pipeline,
                       gpu::bind_group_layout_ref layout, std::array<float, 4> constants,
                       std::optional<gpu::pixel_extent> output = {});
  /** 回读单层单级颜色附件。 */
  void read_texture(version src, std::uint32_t mip = 0, std::uint32_t layer = 0);
  /** 主动放弃本次录制。 */
  void fail() noexcept;
};

/** 编译结果的检查视图，名称随计划失效。序号从零开始。 */
struct lifetime {
  std::string_view name;
  std::size_t first, last;
};
struct dependency {
  std::string_view before, after;
  bool data;
};
class execution;
/** 设备线程串行使用。副本共享最后一次实际接纳的提交，裁剪或拒绝不推进。 */
class pass_observer {
  friend class builder;
  friend class execution;
  std::shared_ptr<std::optional<gpu::submission>> last_ =
      std::make_shared<std::optional<gpu::submission>>();

public:
  /** 返回独立观察句柄，完成前不可发布本次输出。 */
  [[nodiscard]] std::optional<gpu::submission> latest() const noexcept {
    return last_ ? *last_ : std::nullopt;
  }
};
/** 最终输出与显式副作用优先于间接数据依赖。后三项表示被裁剪。 */
enum class pass_reason {
  output,
  side_effect,
  output_and_side_effect,
  data_dependency,
  unused,
  ordering_only,
  consumers_culled
};
struct pass_decision {
  std::string_view name;
  pass_reason reason;
};
enum class allocation_tracking { disabled, enabled };
/** 仅描述图声明的资源。allocated 不保证整批准备或提交成功。 */
enum class allocation_status {
  unused,
  imported,
  not_requested,
  budget_exceeded,
  pending,
  allocated,
  reused,
  failed,
  abandoned
};
/** 仅当尝试准备临时资源时记录该资源的复用判断。 */
enum class reuse_reason {
  not_checked,
  no_previous,
  incompatible_device,
  in_flight,
  previous_failed,
  previous_succeeded
};
struct allocation_decision {
  std::string_view name;
  allocation_status status{};
  reuse_reason reuse{};
  gpu::request_issue failure{};
  /** 逻辑预算超限或设备返回预算错误时的字节数。 */
  std::uint64_t required{}, available{};
};
/** 不可变计划，资源和 Pass 的检查结果仅借用至计划释放。 */
class compiled_plan {
  friend class graph;
  friend class execution;
  std::shared_ptr<const detail::plan> data_;
  caors::result<void, issue> record(caors::vector<detail::command>&, diagnostic*) const;
  explicit compiled_plan(std::shared_ptr<const detail::plan> p) : data_(std::move(p)) {}

public:
  [[nodiscard]] std::span<const std::string_view> order() const noexcept;
  [[nodiscard]] std::span<const std::string_view> culled() const noexcept;
  [[nodiscard]] std::span<const lifetime> lifetimes() const noexcept;
  [[nodiscard]] std::span<const dependency> dependencies() const noexcept;
  /** 按定义顺序列出全部通道及保留或裁剪原因。 */
  [[nodiscard]] std::span<const pass_decision> pass_decisions() const noexcept;
  /** 独立检查实际回调声明，执行时仍会重新录制。 */
  [[nodiscard]] caors::result<void, issue> validate_recording(diagnostic* where = nullptr) const;
};

/** 冻结的图定义，可共享，不存放执行资源。 */
class graph {
  friend class execution;
  friend class builder;
  std::shared_ptr<const detail::definition> data_;
  caors::result<void, issue> check_imports(const gpu::device&, std::span<const binding>,
                                           std::string_view* failed) const noexcept;
  explicit graph(std::shared_ptr<const detail::definition> data) : data_(std::move(data)) {}

public:
  /** 按资源版本建立依赖、检查循环并从输出和副作用裁剪。 */
  [[nodiscard]] caors::result<compiled_plan, issue> compile(diagnostic* where = nullptr) const;
  /** 设备线程检查完整绑定表，拒绝失效、描述不兼容及槽间别名。只借用至返回。 */
  [[nodiscard]] caors::result<void, issue>
  validate_imports(const gpu::device& device, std::span<const binding> inputs) const noexcept {
    return check_imports(device, inputs, nullptr);
  }
};

/** 设备线程执行对象。持有一次准备和至多一批可复用临时资源。 */
class execution {
  struct state;
  caors::result<gpu::submit_receipt, issue> submit_impl(const gpu::device&,
                                                        const gpu::acquired_image*);
  compiled_plan plan_;
  std::unique_ptr<state> state_;
  std::optional<caors::vector<allocation_decision>> decisions_;
  void abandon() noexcept;

public:
  explicit execution(compiled_plan, allocation_tracking = allocation_tracking::disabled);
  /** 设备线程按声明顺序读取最近通过导入和队列预检的批次。失败保留，reset 清空。
   * 数组借用至下次修改，名称借用自计划。未开启时返回空数组。 */
  [[nodiscard]] std::span<const allocation_decision> allocations() const noexcept;
  execution(execution&&) noexcept;
  execution& operator=(execution&&) noexcept;
  ~execution();
  /** 复制借用标识，宿主保活外部资源至提交完成接纳。预算以逻辑字节计。 */
  [[nodiscard]] caors::result<void, issue> begin(const gpu::device&,
                                                 std::span<const binding> inputs = {},
                                                 std::uint64_t budget = UINT64_MAX,
                                                 diagnostic* where = nullptr);
  /** 不推进实例。返回 false 时由宿主继续推进，失败丢弃本批工作。 */
  [[nodiscard]] caors::result<bool, issue> poll(const gpu::device&);
  /** 仅准备完成后可用。只有本地拒绝且命令仍有效时可重试。 */
  [[nodiscard]] caors::result<gpu::submit_receipt, issue> submit(const gpu::device&);
  /** 在 poll 就绪后借用与输入同尺寸、与管线同格式的取得图像。
   * 仅本地可重试拒绝允许用原图像重试。宿主负责按提交点呈现或取消。 */
  [[nodiscard]] caors::result<gpu::submit_receipt, issue> submit(const gpu::device&,
                                                                 const gpu::acquired_image&);
  /** 替换计划并放弃未提交的准备。仅同位置、同名、描述一致的临时资源可在下次
   * begin 时复用，仍须同设备且前批成功完成。清空诊断，不继承导入绑定或内容。 */
  void replace_plan(compiled_plan) noexcept;
  /** 放弃准备和缓存，不撤销已接纳的提交。 */
  void reset() noexcept;
  /** 当前批次从上轮成功提交中复用的资源数。 */
  [[nodiscard]] std::size_t reused() const noexcept;
};

/** 单线程定义图，复制名称。失败不修改已有定义。 */
class builder {
  std::shared_ptr<detail::definition> data_;
  caors::result<version, issue> access(pass, version, std::optional<write_mode>, access_range,
                                       coverage);
  caors::result<pass, issue> transfer(std::string_view, version&, access_range, bool clear);
  caors::result<void, issue> attach(pass, caors::unique_function<void(recorder&)>);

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
  /** 固定绑定到指定纹理。图保活至计划释放，执行时禁止重绑。 */
  [[nodiscard]] caors::result<texture_slot, issue>
      import_texture(std::string_view, gpu::texture_desc, std::shared_ptr<const gpu::texture>);
  /** 为一个 Pass 登记一个观察者，不影响裁剪。 */
  [[nodiscard]] caors::result<void, issue> observe(pass, const pass_observer&);
  /** 声明执行时分配的临时缓冲区，初始内容无效。 */
  [[nodiscard]] caors::result<version, issue>
  create_buffer(std::string_view name, std::uint64_t bytes, gpu::buffer_usage usage);
  /** 声明执行时分配的临时纹理，各层各级初始无效。 */
  [[nodiscard]] caors::result<version, issue> create_texture(std::string_view name,
                                                             gpu::texture_desc desc);
  /** 新增清零通道，返回覆盖指定字节范围的后继版本。偏移与长度须为 4 的倍数。 */
  [[nodiscard]] caors::result<version, issue> clear_buffer(std::string_view name, version dst,
                                                           buffer_range range);
  /** 新增清零通道，返回只覆盖指定颜色子资源的后继版本。 */
  [[nodiscard]] caors::result<version, issue>
  clear_texture(std::string_view name, version dst, std::uint32_t mip = 0, std::uint32_t layer = 0);
  /** 新增回读副作用通道。每批仅允许一次回读，从提交回执取数据。 */
  [[nodiscard]] caors::result<pass, issue> read_buffer(std::string_view name, version src,
                                                       buffer_range range);
  /** 回读指定层级与层，自动声明读取和副作用。与缓冲区回读共用一次额度。 */
  [[nodiscard]] caors::result<pass, issue>
  read_texture(std::string_view name, version src, std::uint32_t mip = 0, std::uint32_t layer = 0);
  /** 声明具有唯一名称的 Pass，尚未指定执行顺序。 */
  [[nodiscard]] caors::result<pass, issue> add_pass(std::string_view name);
  /** 可读任意已有版本，同一 Pass 对同一槽仅声明一次。 */
  [[nodiscard]] caors::result<void, issue> read(pass reader, version input,
                                                access_range range = {});
  /** 从当前末版派生唯一后继，读改写使用 preserve。 */
  [[nodiscard]] caors::result<version, issue> write(pass writer, version input, write_mode mode,
                                                    access_range range = {},
                                                    coverage extent = coverage::partial);
  /** 登记一次类型化录制。数据与函数按值拥有，回调串行调用且不得重入。 */
  template <class T, class F>
    requires std::invocable<const F&, const T&, recorder&>
  [[nodiscard]] caors::result<void, issue> record(pass p, T data, F fn) {
    if constexpr (std::is_pointer_v<F>)
      if (!fn)
        return caors::unexpected{issue::invalid_pass};
    return attach(
        p, caors::unique_function<void(recorder&)>([data = std::move(data), fn = std::move(fn)](
                                                       recorder& r) { std::invoke(fn, data, r); }));
  }
  /** 将末版设为保留根。 */
  [[nodiscard]] caors::result<void, issue> output(version);
  /** 保留具有外部副作用的 Pass。 */
  [[nodiscard]] caors::result<void, issue> side_effect(pass);
  /** 只约束先后关系，不使前驱免于裁剪。 */
  [[nodiscard]] caors::result<void, issue> after(pass current, pass predecessor);
  /** 拒绝空图或没有声明访问的 Pass。成功后构建器失效。 */
  [[nodiscard]] caors::result<graph, issue> finish(diagnostic* where = nullptr) &&;
  /** 一次性冻结并编译。冻结成功即消耗构建器，包含后续发现环的情况。 */
  [[nodiscard]] caors::result<compiled_plan, issue> compile(diagnostic* where = nullptr) &&;
};
} // namespace granit::render_graph
