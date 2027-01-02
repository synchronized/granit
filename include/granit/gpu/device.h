// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once

#include <array>
#include <bit>
#include <caors/base/result.h>
#include <caors/core/byte_buffer.h>
#include <chrono>
#include <granit/gpu/export.h>
#include <granit/gpu/format.h>
#include <granit/gpu/options.h>
#include <granit/gpu/shader/artifact.h>
#include <granit/gpu/shader/binding.h>

#include <cstdint>
#include <optional>
#include <span>
#include <string_view>
#include <utility>

namespace granit::gpu {

/** 缓冲区字节数、二维纹理单边纹素数和物理层数上限。请求值为零表示使用后端默认值。 */
struct device_limits {
  std::uint64_t max_buffer_size{};
  std::uint32_t max_texture_dimension_2d{}, max_texture_array_layers{};
};
class surface_ref;
struct reflected_entry;
enum class surface_kind : std::uint8_t { win32, xcb, wayland, canvas };
/** 宿主对象只借用。平台工厂见 surface_source.h，选择器只借用到创建返回。 */
class surface_source;
/** 预期访问方式不增加复制许可，也不保证物理位置。 */
enum class memory_intent : std::uint8_t { automatic, device, upload, readback };
enum class map_access : std::uint8_t { none, write, read };
struct buffer_access {
  map_access direct{};
  bool copy_src{}, copy_dst{};
};
/** 库管理的分配容量上限，单位字节。空值选择设备策略，零禁止新增。 */
struct memory_limits {
  std::optional<std::uint64_t> resources, staging, readback;
};
/** 逻辑、底层、可复用和在途字节存在重叠。物理数据未知时为空。 */
struct allocation_stats {
  std::uint64_t logical{}, backing{}, reusable{}, in_flight{};
  std::optional<std::uint64_t> estimated_physical, actual_physical;
};
struct memory_stats {
  allocation_stats resources, staging, readback;
};
struct device_desc {
  device_limits required_limits{};
  /** 发起时复制引用，选择的同一队列必须支持全部目标。 */
  std::span<const surface_ref> required_surfaces{};
  /** 默认队列的提交槽数，取值 1–32，独立于帧槽和交换链。
   * 大于一时，纯上传和回读合计最多占用总数减一的槽。 */
  std::uint32_t submission_capacity{32};
  memory_limits budget{};
  /** 未取值的管线预热请求上限，零禁用。取消后须推进至排空。 */
  std::uint32_t warmup_capacity{8};
  /** 允许在设备创建时启用可选时间戳。仍需显式开始采集。 */
  bool request_timestamps{true};
};
/** 可选的宿主唤醒提示。上下文借用至实例排空。回调只可安排后续推进，
 * 不得阻塞、重入 Granit 或直接运行协程。可合并多次通知。 */
struct progress_callback {
  void* context{};
  void (*wake)(void*) noexcept {};
};
struct instance_desc {
  /** 仅声明宿主平台，空列表保留离屏路径。 */
  std::span<const surface_kind> presentation_sources{};
  /** 当前由单线程 WebGPU 的队列和校验回调在设备线程触发。其他后端仍须轮询。 */
  progress_callback progress{};
};
/** 传输许可，可按位组合。 */
enum class buffer_usage : std::uint32_t {
  copy_src = 1,
  copy_dst = 2,
  uniform = 4,
  storage = 8,
  vertex = 16,
  index = 32
};
constexpr buffer_usage operator|(buffer_usage a, buffer_usage b) noexcept {
  return static_cast<buffer_usage>(static_cast<std::uint32_t>(a) | static_cast<std::uint32_t>(b));
}
/** 容量以字节计，大小和用途均不得为零。 */
struct buffer_desc {
  std::uint64_t size{};
  buffer_usage usage{};
  memory_intent memory{memory_intent::automatic};
  /** 仅供上传或读回请求。不能交付直接映射时创建失败。 */
  bool require_mapping{};
  friend bool operator==(const buffer_desc&, const buffer_desc&) = default;
};

struct pixel_extent {
  std::uint32_t width{}, height{};
};
enum class present_mode : std::uint8_t { fifo, mailbox, immediate };
enum class color_space : std::uint8_t { srgb_nonlinear };
struct surface_format {
  texture_format format{};
  color_space space{};
};
struct swapchain_desc {
  surface_format color{};
  pixel_extent pixels{};
  present_mode mode{};
};
enum class target_state : std::uint8_t {
  ready,
  paused,
  reconfiguring,
  outdated,
  lost,
  closing,
  failed
};
namespace detail {
struct caps_builder;
}
/** 可用格式和模式的值快照。视图借用至快照销毁或被覆盖。 */
class surface_caps {
public:
  /** 按首选格式和 FIFO 推荐，零尺寸表示暂停。 */
  [[nodiscard]] caors::result<swapchain_desc> recommend(pixel_extent pixels) const noexcept {
    if (!nf_)
      return caors::unexpected{caors::error{caors::errc::unsupported}};
    return swapchain_desc{formats_[0], pixels, present_mode::fifo};
  }
  [[nodiscard]] std::span<const surface_format> formats() const noexcept { return {formats_, nf_}; }
  [[nodiscard]] std::span<const present_mode> modes() const noexcept { return {modes_, nm_}; }

private:
  friend struct detail::caps_builder;
  constexpr surface_caps(bool rgba, bool bgra, bool mailbox, bool immediate) noexcept {
    if (rgba)
      formats_[nf_++] = {texture_format::rgba8_unorm};
    if (bgra)
      formats_[nf_++] = {texture_format::bgra8_unorm};
    modes_[nm_++] = present_mode::fifo;
    if (mailbox)
      modes_[nm_++] = present_mode::mailbox;
    if (immediate)
      modes_[nm_++] = present_mode::immediate;
  }

  surface_format formats_[2]{};
  present_mode modes_[3]{};
  unsigned nf_{}, nm_{};
};
enum class texture_usage : std::uint32_t {
  render_attachment = 1,
  copy_src = 2,
  copy_dst = 4,
  sampled = 8
};
constexpr texture_usage operator|(texture_usage a, texture_usage b) noexcept {
  return static_cast<texture_usage>(static_cast<std::uint32_t>(a) | static_cast<std::uint32_t>(b));
}
/** 当前设备可用的单项用途。组合限制另用 check_texture 检查。 */
struct texture_format_caps {
  texture_usage usage{};
  bool filterable{}, comparison{}, blendable{};
  std::uint32_t sample_counts{};
  [[nodiscard]] constexpr bool supports_samples(std::uint32_t count) const noexcept {
    return count && !(count & (count - 1)) && (sample_counts & count);
  }
};
/** 二维单采样纹理。depth32_float 支持附件和比较采样，不支持复制。 */
struct texture_desc {
  std::uint32_t width{}, height{}, layers{1}, mip_levels{1};
  texture_format format{};
  texture_usage usage{};
  /** 允许创建立方体视图，要求方形颜色纹理且至少六层。 */
  bool cube_compatible{};
  friend bool operator==(const texture_desc&, const texture_desc&) = default;
};
/** 沿用纹理格式。计数为零表示从起点到末尾。 */
struct texture_view_desc {
  std::uint32_t base_mip{}, mip_count{}, base_layer{}, layer_count{};
  /** 省略时按展开后的层数选择二维或二维数组。立方体须显式指定。 */
  std::optional<view_dimension> dimension{};
  friend bool operator==(const texture_view_desc&, const texture_view_desc&) = default;
};
/** 单个颜色附件的起始操作。清除为透明黑，保留要求该子资源已初始化。 */
enum class attachment_load : std::uint8_t { clear, load };
enum class filter_mode : std::uint8_t { nearest, linear };
enum class address_mode : std::uint8_t { clamp_to_edge, repeat, mirror_repeat };
enum class compare_mode : std::uint8_t {
  disabled,
  never,
  less,
  equal,
  less_equal,
  greater,
  not_equal,
  greater_equal,
  always
};
/** 默认最近点过滤并钳制到边缘。启用比较的采样器不能用于普通颜色绑定。 */
struct sampler_desc {
  filter_mode min_filter{}, mag_filter{}, mip_filter{};
  address_mode address_u{}, address_v{}, address_w{};
  compare_mode compare{};
  /** 相对纹理视图基础级的 LOD 钳制范围。两端须有限且 0 <= min_lod <= max_lod。 */
  float min_lod{0.0f}, max_lod{32.0f};
};
enum class request_stage : std::uint8_t {
  instance,
  adapter,
  device,
  queue,
  delivery,
  buffer,
  texture,
  texture_view,
  sampler,
  shader_module,
  bind_group_layout,
  bind_group,
  pipeline_layout,
  compute_pipeline,
  graphics_pipeline,
  swapchain,
  mapping
};
/** 一条实际保活路径中的资源。纯值副本，不延长 GPU 寿命。
 * id 仅供同一运行库内关联，不能用于操作资源。同一记录可经不同路径重复出现。
 * retained_by 是本次输出中直接持有者的下标，空值表示查询根直接持有。
 * public_ids 只计表内身份。字节为本记录在资源预算中的直接计费，不包含依赖。
 */
struct resource_info {
  std::uint64_t id{};
  request_stage kind{};
  std::optional<std::size_t> retained_by;
  std::size_t public_ids{};
  std::uint64_t logical_bytes{}, backing_bytes{};
  /** 物理对象首次创建时复制的名称，空串表示未命名或已裁剪。 */
  std::array<char, 256> debug_name{};
};
/** 写入调用方数组的前 written 项。truncated 表示仍有路径未输出。 */
struct inspection {
  std::size_t written{};
  bool truncated{};
};
namespace detail {
class link;
struct binding_access;
struct sample_access;
struct resource_id {
  std::uint64_t data[2]{};
  friend bool operator==(resource_id, resource_id) noexcept = default;
};
}
/** 借用不延长资源寿命。移动所有者不改变借用，重置后不能建立新依赖。 */
template <request_stage Kind> class resource_ref {
  friend struct binding;
  friend class command_encoder;
  friend class upload_batch;
  friend class acquired_image;
  friend struct detail::binding_access;
  friend struct detail::sample_access;
  friend class device;
  template <class> friend class resource;
  friend class detail::link;
  detail::resource_id id_{};
  explicit resource_ref(detail::resource_id id) noexcept : id_(id) {}

public:
  resource_ref() noexcept = default;
  friend bool operator==(resource_ref, resource_ref) noexcept = default;
};
using bind_group_layout_ref = resource_ref<request_stage::bind_group_layout>;
using bind_group_ref = resource_ref<request_stage::bind_group>;
/** 通道只读输入，按组号从零连续排列。空布局也需提供对应的空组。
 * 多组数组借用至开始通道调用返回，成功后命令保活所有组及其资源。
 */
class render_bindings {
  bind_group_ref single_{};
  std::span<const bind_group_ref> groups_{};

public:
  render_bindings() = default;
  render_bindings(bind_group_ref group) noexcept : single_(group) {}
  render_bindings(std::span<const bind_group_ref> groups) noexcept : groups_(groups) {}
  template <std::size_t N>
  render_bindings(const bind_group_ref (&groups)[N]) noexcept : groups_(groups) {}
  [[nodiscard]] std::span<const bind_group_ref> groups() const noexcept {
    if (single_ == bind_group_ref{})
      return groups_;
    return {&single_, 1};
  }
};
using compute_pipeline_ref = resource_ref<request_stage::compute_pipeline>;
using graphics_pipeline_ref = resource_ref<request_stage::graphics_pipeline>;
using pipeline_layout_ref = resource_ref<request_stage::pipeline_layout>;
using shader_module_ref = resource_ref<request_stage::shader_module>;
using sampler_ref = resource_ref<request_stage::sampler>;
using buffer_ref = resource_ref<request_stage::buffer>;
using texture_ref = resource_ref<request_stage::texture>;
using texture_view_ref = resource_ref<request_stage::texture_view>;
/** 指定模块中的实际入口。名称只借用到请求返回。 */
struct shader_entry {
  shader_module_ref module{};
  std::string_view name{};
};
/** 启用比较时要求 depth32_float。比较禁用时不可写入。 */
struct depth_state {
  compare_mode compare{};
  bool write{};
  friend bool operator==(depth_state, depth_state) noexcept = default;
};
/** 借用单层单级视图至录制。清除值范围 [0,1]。 */
struct depth_attachment {
  texture_view_ref view{};
  attachment_load load{};
  float clear = 1;
};
struct vertex_source {
  buffer_ref buffer;
  std::uint64_t offset{};
};
struct index_source {
  buffer_ref buffer;
  std::uint64_t offset{};
  index_format format{};
};
/** 左上原点像素范围，尺寸非零且不得越过颜色附件。 */
struct scissor_rect {
  std::uint32_t x{}, y{}, width{}, height{};
};
/** first 和 count 按顶点或索引计。实际索引值由上传方保证小于 vertex_count。 */
struct geometry_input {
  std::span<const vertex_source> streams;
  std::optional<index_source> indices{};
  std::uint32_t vertex_count{}, first{}, count{}, instances = 1;
  /** 仅作用于本次绘制，省略时使用整个附件。 */
  std::optional<scissor_rect> clip{};
};
/** 直通或预乘源颜色叠加到预乘目标。 */
enum class blend_mode : std::uint8_t { replace, source_over, premultiplied_over };
/** 数组借用至请求返回。阶段内 ID 唯一，省略项沿用默认值。
 * 调用方保证声明为 i32，值合法，且不改变资源接口、数据布局或阶段接口。 */
struct graphics_specialization {
  std::span<const pipeline_constant> vertex{}, fragment{};
};
/** 剔除画面正面或背面的三角形。 */
enum class cull_mode : std::uint8_t { none, front, back };
enum class front_face : std::uint8_t { counter_clockwise, clockwise };
/** 光栅深度偏移。非零值要求深度比较。零钳制表示无限制。 */
struct depth_bias {
  std::int32_t constant{};
  float slope_scale{}, clamp{};
  friend bool operator==(depth_bias, depth_bias) noexcept = default;
};
/** 从画面正面判断绕序。默认双面且无偏移。 */
struct raster_state {
  cull_mode cull{};
  front_face front{};
  depth_bias bias{};
  friend bool operator==(raster_state, raster_state) noexcept = default;
};
/** 三角列表。color 为 none 时只使用深度附件，须启用深度比较，片元入口无颜色输出。 */
struct graphics_pipeline_desc {
  pipeline_layout_ref layout{};
  shader_entry vertex{}, fragment{};
  texture_format color = texture_format::rgba8_unorm;
  std::uint32_t samples = 1;
  depth_state depth{};
  vertex_layout vertices{};
  blend_mode blend{};
  graphics_specialization specialization{};
  raster_state raster{};
};
/** 当前逻辑设备可用的绑定范围和偏移对齐，大小均以字节计。 */
struct binding_limits {
  std::uint32_t max_groups{};
  std::uint32_t max_bindings_per_group{};
  std::uint64_t uniform_offset_alignment{};
  std::uint64_t storage_offset_alignment{};
  std::uint64_t max_uniform_binding_size{};
  std::uint64_t max_storage_binding_size{};
  std::uint32_t max_dynamic_uniform_buffers{};
  std::uint32_t max_dynamic_storage_buffers{};
};
/** 录制器当前可用的管线能力。工作组上限按 X、Y、Z 排列，区别于着色器局部大小。 */
struct pipeline_limits {
  /** 图形管线支持的组数上限。计算管线最多使用第零组。 */
  std::uint32_t max_bind_groups{};
  bool dynamic_offsets{};
  bool graphics{};
  std::uint32_t max_workgroups[3]{};
  /** 是否可显式合并和导出驱动快照。 */
  bool driver_cache{};
  /** 是否支持非零深度偏移钳制。 */
  bool depth_bias_clamp{};
};
/** 单个绑定。仅缓冲区接受最小字节数和动态偏移。 */
struct binding_layout {
  std::uint32_t binding{};
  binding_kind kind{};
  shader_stage_flags visibility{};
  std::uint64_t min_size{};
  bool dynamic{};
  sampling_layout sampling{};
  friend bool operator==(const binding_layout&, const binding_layout&) noexcept = default;
};
/** 显式绑定。缓冲区范围非空，以字节计。 */
struct binding {
  std::uint32_t number;
  std::uint64_t offset{}, size{};
  binding(std::uint32_t n, buffer_ref ref, std::uint64_t start, std::uint64_t bytes) noexcept
      : number(n), offset(start), size(bytes), id_(ref.id_), type_(request_stage::buffer) {}
  binding(std::uint32_t n, texture_view_ref ref) noexcept
      : number(n), id_(ref.id_), type_(request_stage::texture_view) {}
  binding(std::uint32_t n, sampler_ref ref) noexcept
      : number(n), id_(ref.id_), type_(request_stage::sampler) {}

private:
  friend struct detail::binding_access;
  detail::resource_id id_;
  request_stage type_;
};
/** 预热走同一创建路径。取值后持有管线以驻留，仅预热驱动时释放。 */
enum class pipeline_use : std::uint8_t { normal, warmup };
/** 补充通用错误码，区分需要重新选择、重新创建实例和修正调用顺序的情况。 */
enum class request_issue : std::uint8_t {
  none,
  closed,
  empty,
  already_taken,
  adapter_consumed,
  wrong_shader_target,
  invalid_shader,
  /** 所需分配超过设备预算，required 和 available 均以字节计。 */
  budget_limit,
  /** 预热额度已满，本项未排队。 */
  warmup_full,
  texture_dimension_limit,
  texture_layer_limit
};
struct request_error {
  caors::error reason;
  request_stage stage{};
  std::uint64_t required{};
  std::uint64_t available{};
  request_issue issue{};
  /** 目标代码首个编译错误的位置，零表示后端未提供。 */
  std::uint64_t line{}, column{};
  /** 输出请求阶段、原因、限制及源码位置。返回值借用缓冲区，不追加终止符。
   * 容量不足时不写入并返回空视图。 */
  [[nodiscard]] GRANIT_GPU_API std::string_view
  format_fault(std::span<char> storage) const noexcept;
};
/** 超时不取消工作，设备丢失后仍须排空。 */
enum class wait_status : std::uint8_t { completed, timeout, device_lost };
enum class queue_operation : std::uint8_t { graphics, compute, transfer };
enum class close_blocker : std::uint8_t {
  none,
  initialization,
  callback,
  execution,
  cleanup,
  safety,
  recording,
  frame_lease,
  mapping_lease
};

class instance;
class device;
class adapter;
class queue;
struct point_wait;
template <class T> class request;
using device_request = request<device>;
using adapter_request = request<adapter>;

/** 首个故障。接纳不明时命令可能已执行，禁止直接重试。 */
enum class close_fault : std::uint8_t {
  none,
  backend_failure,
  admission_unknown,
  device_lost,
  completion_failed
};

/** 关闭快照。失败与排空独立，只有 drained 为真才可撤销相应设施。 */
class close_progress {
public:
  constexpr close_progress(bool done, caors::errc code, close_blocker blocker,
                           close_fault first = close_fault::none, bool lost = false) noexcept
      : done_(done), code_(code), blocker_(blocker), first_(first), lost_(lost) {}
  /** 将首错和当前关闭事实写入调用方缓冲区，不追加终止符。返回值借用缓冲区。
   * 无首错或容量不足时不写入并返回空视图。独立快照可跨线程使用，无需设备或日志。 */
  [[nodiscard]] GRANIT_GPU_API std::string_view
  format_fault(std::span<char> storage) const noexcept;
  [[nodiscard]] close_fault first_fault() const noexcept { return first_; }
  /** 首个故障之后发生的设备丢失也保留。实例范围覆盖全部子设备。 */
  [[nodiscard]] bool device_lost() const noexcept { return lost_; }
  [[nodiscard]] bool drained() const noexcept { return done_; }
  [[nodiscard]] caors::error error() const noexcept { return code_; }
  [[nodiscard]] close_blocker blocked_on() const noexcept { return blocker_; }

private:
  bool done_;
  caors::errc code_;
  close_blocker blocker_;
  close_fault first_;
  bool lost_;
};

/** 同一队列内的完成位置。不拥有设备，不能跨设备或重建后复用。 */
class completion_point {
public:
  friend bool operator==(completion_point, completion_point) noexcept = default;

private:
  friend class queue;
  friend class detail::link;
  friend class submission;
  completion_point(std::uint64_t domain, std::uint64_t serial) noexcept
      : domain_(domain), serial_(serial) {}
  std::uint64_t domain_;
  std::uint64_t serial_;
};

/** 设备内一次采集的身份。仅用于校验 stop 和区分迟到的样本。 */
struct capture_id {
  std::uint64_t domain{}, generation{};
  friend bool operator==(capture_id, capture_id) noexcept = default;
};
enum class profile_kind : std::uint8_t { render, compute, custom_scope, execution };
struct profile_options {
  bool passes{true}, custom{true}, executions{true};
};
struct profile_capabilities {
  bool compiled{}, render{}, compute{}, encoder_scope{}, inside_pass{};
};
/** 只持有 CPU 值。空耗时表示无效，零纳秒是有效结果。 */
struct profile_sample {
  capture_id capture{};
  std::optional<completion_point> submission;
  std::uint64_t scope{}, parent{}, execution{};
  profile_kind kind{};
  std::array<char, 256> name{};
  std::optional<std::chrono::nanoseconds> duration;
};
struct profile_statistics {
  std::uint64_t accepted_scopes{}, skipped_scopes{}, valid_samples{}, invalid_samples{},
      discarded_samples{}, pending_scopes{}, ready_samples{}, peak_pending{};
  bool saturated{}, capturing{};
};
struct profile_batch {
  std::size_t count{};
  bool has_more{};
};

enum class acquire_issue : std::uint8_t {
  not_ready,
  paused,
  outdated,
  surface_lost,
  device_lost,
  closed,
  failed
};
struct acquire_options {
  /** 包括待取得图像，允许保活一份或两份视图。仅 Vulkan 即时模式支持两份。 */
  std::uint32_t max_presented_frames{1};
};
struct acquire_error {
  acquire_issue issue{};
  caors::error reason{};
};
enum class present_disposition : std::uint8_t { retained, queued, consumed, indeterminate };
struct present_receipt {
  present_disposition disposition{};
  target_state state{};
  caors::error error{};
};
class acquired_image;
struct frame_context_desc {
  /** 同时存活的帧代次上限，必须非零。 */
  std::uint32_t slots{};
};
enum class frame_issue : std::uint8_t { busy, closed, device_lost, failed };
struct frame_error {
  frame_issue issue{};
  caors::error reason{};
};
namespace detail {
struct frame_key {
  std::uint32_t index{};
  std::uint64_t incarnation{};
};
} // namespace detail
/** 上传接纳结果。只有 busy 建议等待在途工作后重试。 */
enum class transfer_issue : std::uint8_t {
  invalid,
  unsupported,
  batch_limit,
  budget_limit,
  busy,
  closed,
  device_lost,
  failed
};
struct transfer_error {
  transfer_issue issue;
  caors::error reason;
};
/** 单个 mip 和数组层内的逻辑纹素区域。压缩区域起点按块对齐，末端可达边缘。 */
struct texture_region {
  std::uint32_t mip{}, layer{}, x{}, y{}, width{}, height{};
};
/** 源字节偏移和行距。压缩格式按块行计，零表示紧密排列。 */
struct data_layout {
  std::uint64_t offset{}, bytes_per_row{};
};
/** 行数按存储块计，最小源长度包含偏移但不含末行尾部填充。 */
struct texture_copy_layout {
  std::uint64_t row_bytes, rows, row_pitch, required_bytes;
};

/** 无设备检查单层区域和源布局。坐标为逻辑纹素，行距为字节。 */
[[nodiscard]] inline caors::result<texture_copy_layout>
compute_texture_layout(const texture_desc& desc, texture_region region,
                       data_layout source = {}) noexcept {
  const auto invalid = caors::unexpected{caors::error{caors::errc::invalid_argument}};
  if (!is_color_format(desc.format) || !desc.width || !desc.height ||
      desc.mip_levels > static_cast<unsigned>(std::bit_width(desc.width | desc.height)) ||
      region.mip >= desc.mip_levels || region.layer >= desc.layers)
    return invalid;
  auto blocks = [](std::uint32_t base, std::uint32_t mip, std::uint32_t start, std::uint32_t length,
                   std::uint32_t block) -> std::uint64_t {
    auto extent = base >> mip;
    if (!extent)
      extent = 1;
    if (!length || start >= extent || length > extent - start || start % block ||
        (length % block && length != extent - start))
      return 0;
    return 1 + (length - 1) / block;
  };
  const auto info = detail::format_info(desc.format);
  auto row = blocks(desc.width, region.mip, region.x, region.width, info.block_width) *
             info.bytes_per_block;
  auto rows = blocks(desc.height, region.mip, region.y, region.height, info.block_height);
  auto pitch = source.bytes_per_row ? source.bytes_per_row : row;
  if (!row || !rows || pitch < row || source.offset > UINT64_MAX - row ||
      rows - 1 > (UINT64_MAX - source.offset - row) / pitch)
    return invalid;
  return texture_copy_layout{row, rows, pitch, source.offset + (rows - 1) * pitch + row};
}

struct upload_limits {
  std::uint64_t bytes{};
  std::uint32_t operations{};
};

namespace detail {
struct state;
struct recording;
GRANIT_GPU_API transfer_error append_upload(recording*, resource_id, std::uint64_t,
                                            const texture_region*, data_layout,
                                            std::span<const std::byte>, upload_limits&) noexcept;
GRANIT_GPU_API void abandon(recording*) noexcept;
GRANIT_GPU_API void name_commands(recording*, std::string_view, bool) noexcept;
GRANIT_GPU_API caors::errc transfer(recording*, const resource_id*, std::uint64_t, resource_id,
                                    std::uint64_t, std::uint64_t) noexcept;
GRANIT_GPU_API caors::errc stage_bytes(recording*, resource_id, std::uint64_t, std::uint64_t,
                                       const std::byte*, bool) noexcept;
GRANIT_GPU_API caors::errc record_marker(recording*, std::string_view) noexcept;
enum class pass_action : std::uint8_t { clear, load, compute, draw, dispatch, end };
GRANIT_GPU_API caors::errc record_pass(recording*, pass_action, resource_id = {}, resource_id = {},
                                       std::uint32_t = 1, std::uint32_t = 1, std::uint32_t = 1,
                                       std::span<const std::uint32_t> = {}, resource_id depth = {},
                                       attachment_load depth_load = {}, float depth_clear = 1,
                                       const geometry_input* geometry = nullptr,
                                       std::string_view name = {},
                                       std::span<const bind_group_ref> inputs = {}) noexcept;
GRANIT_GPU_API caors::errc end_recording(recording*) noexcept;
struct timeline;
struct observation;
struct compound_async;
struct async_access;
struct device_borrow;
// 仅传递一次性通知。分配和释放均在消费方，GPU 库无需依赖协程运行时。
struct notification {
  // 同一提交或设备可有多个等待者。恢复前通知可能已摘除节点，取消时也可单独解绑。
  void watch(notification*& head, bool attach) noexcept {
    if (attach) {
      next = head;
      head = this;
      return;
    }
    for (auto** slot = &head; *slot; slot = &(*slot)->next) {
      if (*slot == this) {
        *slot = next;
        next = nullptr;
        return;
      }
    }
  }
  notification* next{};
  void (*publish)(notification*) noexcept;
  static void send(notification*& head) noexcept {
    while (head) {
      auto* current = head;
      head = current->next;
      current->publish(current);
    }
  }
};
// 导出边界只传递不透明状态和固定宽度值。结果容器在调用方构造。
struct resource_params {
  buffer_desc buffer{};
  texture_desc image{};
  resource_id parent{};
  texture_view_desc view{};
  sampler_desc sampling{};
  shader_code shader{};
  const binding_layout* fields{};
  const binding* entries{};
  const bind_group_layout_ref* groups{};
  std::uint64_t count{};
  const shader_binding* requirements{};
  std::uint64_t requirement_count{};
  pipeline_layout_ref layout{};
  shader_entry entry{}, fragment{};
  pipeline_use use{};
  texture_format color{};
  std::uint32_t samples{1};
  depth_state depth{};
  vertex_layout vertices{};
  blend_mode blend{};
  graphics_specialization specialization{};
  raster_state raster{};
};
class GRANIT_GPU_API link {
public:
  profile_capabilities profile_caps() const noexcept;
  caors::result<capture_id> start_profile(profile_options) const noexcept;
  bool stop_profile(capture_id) const noexcept;
  profile_statistics stats() const noexcept;
  profile_batch collect(std::span<profile_sample>) const noexcept;
  link() noexcept = default;
  link(const link&) noexcept;
  link& operator=(const link&) noexcept;
  link(link&&) noexcept;
  link& operator=(link&&) noexcept;
  ~link();
  static link create(instance_desc) noexcept;
  link attach(const surface_source&) const noexcept;
  void mark_lost() noexcept;
  link configure(const link&, swapchain_desc) const noexcept;
  target_state phase() const noexcept;
  acquire_error acquire(resource_id&, bool overlap) const noexcept;
  bool current(resource_id) const noexcept;
  void discard(resource_id) noexcept;
  present_receipt present(const link&, resource_id, completion_point) noexcept;
  caors::result<swapchain_desc> configuration() const noexcept;
  caors::errc reconfigure(swapchain_desc) noexcept;
  caors::result<surface_caps> query(const link&) const noexcept;
  [[nodiscard]] bool valid() const noexcept { return ptr_ != nullptr; }
  caors::errc begin_recording(recording*&) const noexcept;
  link create_frames(frame_context_desc) const noexcept;
  frame_error begin_frame(frame_key&) const noexcept;
  caors::errc frame_recording(frame_key, recording*&) const noexcept;
  void end_frame(frame_key) noexcept;
  bool owns(const recording*) const noexcept;
  link allocate(request_stage, const resource_params&, std::string_view = {}) const noexcept;
  resource_id identity() const noexcept;
  bool contains(resource_id, request_stage) const noexcept;
  bool buffer_idle(buffer_ref) const noexcept;
  bool texture_idle(texture_ref) const noexcept;
  bool group_idle(bind_group_ref) const noexcept;
  caors::result<inspection> inspect(resource_id, request_stage,
                                    std::span<resource_info>) const noexcept;
  caors::result<inspection> inspect_submission(completion_point,
                                               std::span<resource_info>) const noexcept;
  caors::result<buffer_desc> describe_buffer(resource_id) const noexcept;
  caors::result<texture_desc> describe_texture(resource_id) const noexcept;
  caors::result<buffer_access> access(resource_id) const noexcept;
  link map(resource_id, map_access, std::uint64_t, std::uint64_t) const noexcept;
  std::span<std::byte> mapped(map_access) const noexcept;
  caors::errc unmap(bool) noexcept;
  caors::result<memory_limits> budget() const noexcept;
  caors::result<memory_stats> usage() const noexcept;
  void release_resource() noexcept;
  link start(device_desc, bool) const noexcept;
  bool pending_wakeup() const noexcept;
  void poll() noexcept;
  void stop() noexcept;
  void cancel() noexcept;
  void subscribe(notification*) noexcept;
  void watch_progress(notification&, bool) const noexcept;
  void watch_point(completion_point, notification&, bool) const noexcept;
  bool take(link& output, request_error& error) noexcept;
  caors::result<texture_format_caps> query_format(texture_format) const noexcept;
  caors::result<void> check_texture(texture_desc) const noexcept;
  device_limits limits() const noexcept;
  binding_limits binding_caps() const noexcept;
  caors::result<void> check_shader_bindings(std::span<const reflected_entry>) const noexcept;
  pipeline_limits pipeline_caps() const noexcept;
  caors::result<void> import_cache(std::span<const std::byte>) const noexcept;
  caors::result<caors::byte_buffer> export_cache() const noexcept;
  caors::errc error() const noexcept;
  close_progress status() const noexcept;
  caors::result<wait_status> wait_for(std::uint64_t, std::uint64_t,
                                      std::chrono::nanoseconds) const noexcept;
  caors::errc reached(std::uint64_t, std::uint64_t, bool&) const noexcept;
  caors::errc check(const link&, queue_operation) const noexcept;

private:
  friend struct timeline;
  friend struct sample_access;
  caors::errc retain_sample(resource_id, request_stage, sampling_layout, link&) const noexcept;
  explicit link(state* ptr) noexcept : ptr_(ptr) {}
  state* ptr_{};
  caors::errc immediate_{caors::errc::invalid_argument};
  request_issue issue_{request_issue::empty};
};
} // namespace detail

/** 只保留身份，不延长窗口或呈现资格的寿命。 */
class surface_ref {
public:
  surface_ref() noexcept = default;

private:
  friend class surface;
  friend class adapter;
  friend class device;
  friend class detail::link;
  explicit surface_ref(detail::link value) noexcept : link_(std::move(value)) {}
  detail::link link_;
};

/** 宿主线程串行操作。关闭后继续推进实例，排空后才可撤销窗口依赖。 */
class surface {
public:
  surface(surface&&) noexcept = default;
  surface& operator=(surface&& other) noexcept {
    if (this != &other) {
      request_close();
      link_ = std::move(other.link_);
    }
    return *this;
  }
  ~surface() { request_close(); }
  [[nodiscard]] surface_ref ref() const noexcept { return surface_ref(link_); }
  /** 意外失去目标时停止接纳并取消依赖请求。 */
  void notify_lost() noexcept { link_.mark_lost(); }
  void request_close() noexcept { link_.stop(); }
  [[nodiscard]] close_progress close_status() const noexcept { return link_.status(); }

private:
  friend class instance;
  explicit surface(detail::link value) noexcept : link_(std::move(value)) {}
  detail::link link_;
};

/** 仅本次取得有效。取消或析构归还资格，不隐式提交或呈现。 */
class acquired_image {
public:
  acquired_image(acquired_image&&) noexcept = default;
  acquired_image& operator=(acquired_image&& other) noexcept {
    if (this != &other) {
      cancel();
      link_ = std::move(other.link_);
      id_ = other.id_;
    }
    return *this;
  }
  ~acquired_image() { cancel(); }
  [[nodiscard]] bool empty() const noexcept { return !link_.current(id_); }
  [[nodiscard]] texture_view_ref view() const noexcept {
    return empty() ? texture_view_ref{} : texture_view_ref(id_);
  }
  /** 宿主线程查询当前取得图像的实际配置，资格失效后返回错误。 */
  [[nodiscard]] caors::result<swapchain_desc> configuration() const noexcept {
    if (empty())
      return caors::unexpected{caors::error{caors::errc::invalid_argument}};
    return link_.configuration();
  }
  void cancel() noexcept {
    link_.discard(id_);
    link_ = {};
  }

private:
  friend class swapchain;
  acquired_image(detail::link link, detail::resource_id id) noexcept
      : link_(std::move(link)), id_(id) {}
  detail::link link_;
  detail::resource_id id_;
};

/** 只移动的窗口配置。宿主线程串行操作，设备或目标关闭时停止接纳。 */
class swapchain {
public:
  swapchain(swapchain&&) noexcept = default;
  swapchain& operator=(swapchain&& other) noexcept {
    if (this != &other) {
      request_close();
      link_ = std::move(other.link_);
    }
    return *this;
  }
  ~swapchain() { request_close(); }
  /** 非阻塞取得。暂不可用时返回宿主事件循环再试。 */
  [[nodiscard]] caors::result<acquired_image, acquire_error>
  try_acquire(acquire_options options = {}) const noexcept {
    if (options.max_presented_frames != 1 && options.max_presented_frames != 2)
      return caors::unexpected{acquire_error{acquire_issue::failed, caors::errc::invalid_argument}};
    detail::resource_id id{};
    auto error = link_.acquire(id, options.max_presented_frames == 2);
    if (error.reason.failed())
      return caors::unexpected{error};
    return acquired_image(link_, id);
  }

  /** 仅接受写入该图像的提交点。按处置判断能否重试，不能重提命令。 */
  [[nodiscard]] present_receipt present(acquired_image& image, completion_point point) noexcept {
    return link_.present(image.link_, image.id_, point);
  }
  [[nodiscard]] target_state state() const noexcept { return link_.phase(); }
  /** 仅就绪时返回实际配置。暂停或等待时返回 pending。 */
  [[nodiscard]] caors::result<swapchain_desc> configuration() const noexcept {
    return link_.configuration();
  }
  /** 接纳后旧配置立即不可用。后续由所属实例推进，失败后可重试。 */
  [[nodiscard]] caors::result<void> request_reconfigure(swapchain_desc desc) noexcept {
    auto code = link_.reconfigure(desc);
    if (code != caors::errc::success)
      return caors::unexpected{caors::error{code}};
    return {};
  }
  void request_close() noexcept { link_.stop(); }
  [[nodiscard]] close_progress close_status() const noexcept { return link_.status(); }

private:
  friend class request<swapchain>;
  explicit swapchain(detail::link value) noexcept : link_(std::move(value)) {}
  detail::link link_;
};
using swapchain_request = request<swapchain>;

/** 单次结果。宿主线程串行使用。销毁请求仅放弃未交付结果，实例仍需推进。 */
template <class T> class request {
public:
  request() noexcept = default;
  request(request&&) noexcept = default;
  request& operator=(request&& other) noexcept {
    if (this != &other) {
      cancel();
      link_ = std::move(other.link_);
    }
    return *this;
  }
  ~request() { cancel(); }
  /** 取消未取走的结果。重复取消无效。 */
  void cancel() noexcept { link_.cancel(); }
  /** 空表示等待。调用不推进事件，取走结果后再次调用返回使用错误。 */
  [[nodiscard]] std::optional<caors::result<T, request_error>> try_take() noexcept {
    detail::link value;
    request_error failure{};
    if (!link_.take(value, failure))
      return std::nullopt;
    if (failure.reason.failed())
      return caors::unexpected{failure};
    return T(std::move(value));
  }

private:
  friend class instance;
  friend class adapter;
  friend class device;
  friend struct detail::async_access;
  explicit request(detail::link value) noexcept : link_(std::move(value)) {}
  detail::link link_;
};

/** 可复制的单项结果。宿主串行使用，放弃全部副本不取消在途工作。 */
class GRANIT_GPU_API submission {
public:
  submission(const submission&) noexcept;
  submission& operator=(const submission&) noexcept;
  ~submission();
  [[nodiscard]] completion_point point() const noexcept;
  /** 空表示等待。读取不推进，终态可在设备关闭后重复读取。 */
  [[nodiscard]] std::optional<caors::result<void>> status() const noexcept {
    caors::errc code{};
    if (!read(code))
      return std::nullopt;
    if (code != caors::errc::success)
      return caors::unexpected{caors::error{code}};
    return std::optional<caors::result<void>>{std::in_place};
  }

private:
  friend struct detail::timeline;
  friend struct detail::async_access;
  void subscribe(detail::notification*, bool download) const noexcept;
  void unsubscribe(detail::notification&) const noexcept;
  friend class readback;
  explicit submission(detail::observation* record) noexcept : record_(record) {}
  bool read(caors::errc&) const noexcept;
  detail::observation* record_;
};

/** 默认队列已接纳的资源版本。仅可直接用于同队列后续工作。
 * upload 独立观察最后一批上传。帧退休时用 queue::reached 检查绘制点的连续成功，
 * 失败则丢弃关联版本与结果。取消消费不会撤销提交，关闭时仍须推进排空。
 */
template <class T> struct queued {
  T value;
  submission upload;
};

/** 复合绘制准备的内部上传交付时机。提前交付须按 queued 的同队列约束使用。 */
enum class upload_policy { completed, queued };

/** 已结束的独占命令。重置或析构归还未提交的工作。 */
class command_buffer {
public:
  command_buffer() noexcept = default;
  command_buffer(command_buffer&& other) noexcept : ptr_(std::exchange(other.ptr_, nullptr)) {}
  command_buffer& operator=(command_buffer&& other) noexcept {
    if (this != &other) {
      reset();
      ptr_ = std::exchange(other.ptr_, nullptr);
    }
    return *this;
  }
  ~command_buffer() { reset(); }
  /** 宿主线程检查已录制资源及依赖，与提交、重置互斥。空命令失败。 */
  [[nodiscard]] GRANIT_GPU_API caors::result<inspection>
  inspect(std::span<resource_info> output) const noexcept;
  void reset() noexcept { detail::abandon(std::exchange(ptr_, nullptr)); }
  [[nodiscard]] bool empty() const noexcept { return !ptr_; }

private:
  friend class command_encoder;
  friend class upload_batch;
  friend class texture_upload_request;
  friend class queue;
  explicit command_buffer(detail::recording* ptr) noexcept : ptr_(ptr) {}
  detail::recording* ptr_{};
};
/** 只移动的上传批次。宿主串行追加，成功返回时已复制源，析构放弃未交付工作。 */
class upload_batch {
public:
  upload_batch(upload_batch&&) noexcept = default;
  upload_batch& operator=(upload_batch&&) noexcept = default;
  /** 剩余逻辑字节和操作数，不保证设备仍有足够暂存空间。 */
  [[nodiscard]] upload_limits remaining() const noexcept {
    return work_.empty() ? upload_limits{} : left_;
  }
  /** 目标具备复制目标用途，非空范围按四字节对齐。 */
  [[nodiscard]] caors::result<void, transfer_error>
  upload_buffer(buffer_ref dst, std::uint64_t offset, std::span<const std::byte> bytes) noexcept {
    return append(dst.id_, offset, nullptr, {}, bytes);
  }
  [[nodiscard]] caors::result<void, transfer_error>
  upload_buffer(buffer_ref dst, std::uint64_t offset,
                const caors::shared_byte_buffer& bytes) noexcept {
    return upload_buffer(dst, offset, bytes.view());
  }
  /** 按目标格式上传一层图像。首次写入须覆盖该级，局部覆盖在提交时检查初始化。 */
  [[nodiscard]] caors::result<void, transfer_error>
  upload_texture(texture_ref dst, texture_region region, data_layout layout,
                 std::span<const std::byte> bytes) noexcept {
    return append(dst.id_, 0, &region, layout, bytes);
  }
  [[nodiscard]] caors::result<void, transfer_error>
  upload_texture(texture_ref dst, texture_region region, data_layout layout,
                 const caors::shared_byte_buffer& bytes) noexcept {
    return upload_texture(dst, region, layout, bytes.view());
  }
  /** 消耗本批，成功时返回一份尚未提交的命令。 */
  [[nodiscard]] caors::result<command_buffer, transfer_error> finish() && noexcept {
    auto work = std::move(work_);
    auto code = detail::end_recording(work.ptr_);
    if (code != caors::errc::success)
      return caors::unexpected{failure(code)};
    return work;
  }

private:
  friend class device;
  friend class texture_upload_request;
  explicit upload_batch(detail::recording* op) noexcept : work_(op) {}
  static transfer_error failure(caors::errc code) noexcept {
    return {code == caors::errc::cancelled          ? transfer_issue::closed
            : code == caors::errc::invalid_argument ? transfer_issue::invalid
                                                    : transfer_issue::failed,
            code};
  }
  caors::result<void, transfer_error> append(detail::resource_id id, std::uint64_t offset,
                                             const texture_region* region, data_layout layout,
                                             std::span<const std::byte> bytes) noexcept {
    auto result = detail::append_upload(work_.ptr_, id, offset, region, layout, bytes, left_);
    if (result.reason.failed())
      return caors::unexpected{result};
    return {};
  }
  command_buffer work_;
  upload_limits left_{16ull << 20, 256};
};

/** 宿主线程独占整个缓冲。视图仅在当前租约移动、提交或析构前有效。 */
class mapping_lease {
public:
  mapping_lease(mapping_lease&&) noexcept = default;
  mapping_lease& operator=(mapping_lease&& other) noexcept {
    if (this != &other) {
      link_.unmap(false);
      link_ = std::move(other.link_);
    }
    return *this;
  }
  ~mapping_lease() { link_.unmap(false); }
  /** 仅可读映射有效。 */
  [[nodiscard]] caors::result<std::span<const std::byte>> read() const noexcept {
    auto data = link_.mapped(map_access::read);
    if (data.empty())
      return caors::unexpected{caors::error{caors::errc::invalid_argument}};
    return std::span<const std::byte>(data);
  }
  /** 必须填满整个写区间。放弃写入会使该区间失效。 */
  [[nodiscard]] caors::result<std::span<std::byte>> write() noexcept {
    auto data = link_.mapped(map_access::write);
    if (data.empty())
      return caors::unexpected{caors::error{caors::errc::invalid_argument}};
    return data;
  }
  /** 结束写入并检查刷新结果，不提交队列工作。 */
  [[nodiscard]] caors::result<void> commit() && noexcept {
    auto code = link_.unmap(true);
    if (code != caors::errc::success)
      return caors::unexpected{caors::error{code}};
    return {};
  }

private:
  friend class request<mapping_lease>;
  explicit mapping_lease(detail::link owner) noexcept : link_(std::move(owner)) {}
  detail::link link_;
};

/** 借用录制上下文。仅在当前录制线程按严格逆序析构，不跨通道边界结束。 */
class debug_region {
public:
  debug_region(const debug_region&) = delete;
  debug_region& operator=(const debug_region&) = delete;
  debug_region(debug_region&&) = delete;
  debug_region& operator=(debug_region&&) = delete;
  GRANIT_GPU_API ~debug_region();
  [[nodiscard]] bool active() const noexcept { return owner_ != nullptr; }

private:
  friend class command_encoder;
  friend struct detail::recording;
  GRANIT_GPU_API debug_region(detail::recording*, std::string_view,
                              bool execution = false) noexcept;
  detail::recording* owner_{};
  debug_region* previous_{};
  unsigned sample_{};
  bool inside_{}, execution_{};
};

/** 可独占移交的录制器。原生端不同录制器可并行使用，同一录制器由调用方串行访问。 */
class command_encoder {
public:
  command_encoder(command_encoder&&) noexcept = default;
  command_encoder& operator=(command_encoder&&) noexcept = default;
  /** 名称仅借用到返回，格式同标记。无效名称或已停止的录制器返回非活动区间。 */
  [[nodiscard]] debug_region debug_scope(std::string_view name) noexcept {
    return debug_region(work_.ptr_, name);
  }
  /** 关联同一次执行的物理通道。只在录制器最外层使用，不改变提交边界。 */
  [[nodiscard]] debug_region execution_scope(std::string_view name) noexcept {
    return debug_region(work_.ptr_, name, true);
  }
  /** 在当前位置插入调试标记，通道内外均可。标签只借用至返回，须为 1–255 字节的
   * 无 NUL UTF-8。无调试支持时忽略标记。标记本身不能作为可提交的工作。 */
  [[nodiscard]] caors::result<void> insert_debug_marker(std::string_view label) noexcept {
    return checked(detail::record_marker(work_.ptr_, label));
  }
  /** 返回前复制输入，字节偏移和非零长度须四字节对齐。 */
  [[nodiscard]] caors::result<void> upload_buffer(buffer_ref dst, std::uint64_t offset,
                                                  std::span<const std::byte> bytes) noexcept {
    if (bytes.empty())
      return checked(caors::errc::invalid_argument);
    return checked(
        detail::stage_bytes(work_.ptr_, dst.id_, offset, bytes.size(), bytes.data(), false));
  }
  [[nodiscard]] caors::result<void> upload_buffer(buffer_ref dst, std::uint64_t offset,
                                                  const caors::shared_byte_buffer& bytes) noexcept {
    return upload_buffer(dst, offset, bytes.view());
  }
  /** 每条命令至多一次回读。接纳后从提交回执取得观察者。 */
  [[nodiscard]] caors::result<void> read_buffer(buffer_ref src, std::uint64_t offset,
                                                std::uint64_t size) noexcept {
    return checked(detail::stage_bytes(work_.ptr_, src.id_, offset, size, nullptr, false));
  }
  /** 读取单层、单 mip 的 RGBA8、BGRA8 或 RGBA16Float 纹理，按原格式返回连续行。 */
  [[nodiscard]] caors::result<void> read_texture(texture_view_ref view) noexcept {
    return checked(detail::stage_bytes(work_.ptr_, view.id_, 0, 0, nullptr, true));
  }
  /** 将目标范围清零。偏移和非零大小均以字节计且为四的倍数。 */
  [[nodiscard]] caors::result<void> clear_buffer(buffer_ref dst, std::uint64_t offset,
                                                 std::uint64_t size) noexcept {
    return checked(detail::transfer(work_.ptr_, nullptr, 0, dst.id_, offset, size));
  }
  /** 两个不同缓冲区间复制。范围对齐同清零，提交时源范围须已初始化。 */
  [[nodiscard]] caors::result<void> copy_buffer(buffer_ref src, std::uint64_t start, buffer_ref dst,
                                                std::uint64_t offset, std::uint64_t size) noexcept {
    return checked(detail::transfer(work_.ptr_, &src.id_, start, dst.id_, offset, size));
  }
  /** 开始单颜色附件渲染，结束时保存。单层单 mip，输入组仅支持只读资源。 */
  [[nodiscard]] caors::result<void> begin_render_pass(texture_view_ref view,
                                                      attachment_load load = attachment_load::clear,
                                                      render_bindings inputs = {},
                                                      depth_attachment depth = {},
                                                      std::string_view debug_name = {}) noexcept {
    if (view.id_ == detail::resource_id{} || load > attachment_load::load)
      return checked(caors::errc::invalid_argument);
    return checked(detail::record_pass(work_.ptr_,
                                       load == attachment_load::clear ? detail::pass_action::clear
                                                                      : detail::pass_action::load,
                                       view.id_, {}, 1, 1, 1, {}, depth.view.id_, depth.load,
                                       depth.clear, nullptr, debug_name, inputs.groups()));
  }
  /** 仅绑定单层单 mip 的 depth32_float 附件。输入组只读，结束时保存深度。 */
  [[nodiscard]] caors::result<void> begin_depth_pass(depth_attachment depth,
                                                     render_bindings inputs = {},
                                                     std::string_view debug_name = {}) noexcept {
    return checked(detail::record_pass(work_.ptr_, detail::pass_action::clear, {}, {}, 1, 1, 1, {},
                                       depth.view.id_, depth.load, depth.clear, nullptr, debug_name,
                                       inputs.groups()));
  }
  /** 使用通道声明的所有组绘制三角列表，顶点编号从零开始。
   * 按组号、组内绑定编号升序传入所有动态字节偏移，返回前复制。数量、对齐或范围错误可修正重试。
   */
  [[nodiscard]] caors::result<void> draw(graphics_pipeline_ref pipeline, std::uint32_t vertices,
                                         std::span<const std::uint32_t> offsets = {}) noexcept {
    return checked(detail::record_pass(work_.ptr_, detail::pass_action::draw, pipeline.id_, {},
                                       vertices, 1, 1, offsets));
  }
  /** 借用输入到返回，录制后保活缓冲区。按管线的流顺序传入，失败不追加绘制。 */
  [[nodiscard]] caors::result<void>
  draw_geometry(graphics_pipeline_ref pipeline, const geometry_input& input,
                std::span<const std::uint32_t> offsets = {}) noexcept {
    return checked(detail::record_pass(work_.ptr_, detail::pass_action::draw, pipeline.id_, {},
                                       input.count, input.instances, input.first, offsets, {}, {},
                                       1, &input));
  }
  /** 开始独立计算通道。不能与渲染通道嵌套。 */
  [[nodiscard]] caors::result<void> begin_compute_pass(std::string_view debug_name = {}) noexcept {
    return checked(detail::record_pass(work_.ptr_, detail::pass_action::compute, {}, {}, 1, 1, 1,
                                       {}, {}, {}, 1, nullptr, debug_name));
  }
  /** 无绑定分派，仅适用于零组管线布局。 */
  [[nodiscard]] caors::result<void> dispatch(compute_pipeline_ref pipeline, std::uint32_t x,
                                             std::uint32_t y = 1, std::uint32_t z = 1) noexcept {
    return checked(
        detail::record_pass(work_.ptr_, detail::pass_action::dispatch, pipeline.id_, {}, x, y, z));
  }
  /** 在计算通道分派工作组。第零组仅接受缓冲区，动态偏移规则与 draw 相同。 */
  [[nodiscard]] caors::result<void> dispatch(compute_pipeline_ref pipeline, bind_group_ref group,
                                             std::uint32_t x, std::uint32_t y = 1,
                                             std::uint32_t z = 1,
                                             std::span<const std::uint32_t> offsets = {}) noexcept {
    if (group == bind_group_ref{})
      return checked(caors::errc::invalid_argument);
    return checked(detail::record_pass(work_.ptr_, detail::pass_action::dispatch, pipeline.id_,
                                       group.id_, x, y, z, offsets));
  }
  /** 结束当前通道。仍有通道打开时不能完成录制。 */
  [[nodiscard]] caors::result<void> end_pass() noexcept {
    return checked(detail::record_pass(work_.ptr_, detail::pass_action::end));
  }
  /** 无论成功与否均消耗录制器。成功结果只能被队列消费一次。 */
  [[nodiscard]] caors::result<command_buffer> finish(std::string_view debug_name = {}) && noexcept {
    detail::name_commands(work_.ptr_, debug_name, true);
    auto work = std::move(work_);
    auto code = detail::end_recording(work.ptr_);
    if (code != caors::errc::success)
      return caors::unexpected{caors::error{code}};
    return work;
  }

private:
  friend class device;
  friend class frame_lease;
  explicit command_encoder(detail::recording* ptr) noexcept : work_(ptr) {}
  command_buffer work_;
  static caors::result<void> checked(caors::errc code) noexcept {
    if (code != caors::errc::success)
      return caors::unexpected{caors::error{code}};
    return {};
  }
};
/** 拥有型 CPU 数据。纹理按源格式紧密排列，缓冲区的宽高为零。 */
struct readback_data {
  caors::shared_byte_buffer bytes;
  std::uint32_t width{}, height{};
};
/** 宿主串行观察。释放最后一份观察者放弃交付，在途工作仍须推进至安全回收。 */
class GRANIT_GPU_API readback {
public:
  readback(const readback&) noexcept;
  readback& operator=(const readback&) noexcept;
  ~readback();
  /** 空表示仍在等待，提交成功不保证回读成功。已取得的数据独立于观察者和设备。 */
  [[nodiscard]] std::optional<caors::result<readback_data>> status() const noexcept;

private:
  friend class queue;
  friend struct detail::async_access;
  explicit readback(const submission& s) noexcept;
  submission work_;
};
/** 失败原因独立于命令处置。capacity 表示等待在途工作或完成通知释放容量。 */
enum class submit_issue : std::uint8_t {
  none,
  empty_command,
  wrong_queue,
  closed,
  capacity,
  allocation_failed,
  sequence_exhausted,
  uninitialized_read,
  expired_image,
  backend_failure,
  device_lost,
  admission_unknown
};
enum class submit_status : std::uint8_t {
  rejected_reusable,
  rejected_consumed,
  accepted,
  indeterminate
};
/** 仅已接纳时提供完成观察者。接纳不明时禁止重放。 */
struct submit_receipt {
  submit_status status{};
  std::optional<submission> observer;
  submit_issue issue{};
  caors::error reason{};
  std::optional<readback> download{};
  /** 只表示队列已接纳。提交完成与回读仍须分别观察。 */
  [[nodiscard]] bool accepted() const noexcept { return status == submit_status::accepted; }
  /** 仅容量不足且原命令可复用时为真。宿主可推进后重试，不保证下次成功。 */
  [[nodiscard]] bool retry_after_poll() const noexcept {
    return status == submit_status::rejected_reusable && issue == submit_issue::capacity;
  }
  /** 输出未接纳时的状态、原因与错误码，返回值借用缓冲区，不追加终止符。
   * 已接纳或容量不足时不写入并返回空视图。 */
  [[nodiscard]] GRANIT_GPU_API std::string_view
  format_fault(std::span<char> storage) const noexcept;
};
/** 借用通用队列。设备移动后仍有效，关闭后不能再接纳工作。 */
class queue {
  friend struct detail::device_borrow;
  friend struct detail::async_access;

public:
  queue() noexcept = default;
  /** 宿主线程提交。仅本地拒绝保留有效的原命令。 */
  [[nodiscard]] GRANIT_GPU_API submit_receipt submit(command_buffer& commands) const noexcept;
  /** 宿主线程检查已接纳工作仍持有的资源。退休后为空，外域或已排空队列失败。 */
  [[nodiscard]] caors::result<inspection> inspect(completion_point point,
                                                  std::span<resource_info> output) const noexcept {
    return link_.inspect_submission(point, output);
  }
  /** 仅连续成功才返回真。失效、跨队列或前缀已无法完成时返回错误。 */
  [[nodiscard]] caors::result<bool> reached(completion_point point) const noexcept {
    bool done{};
    auto code = link_.reached(point.domain_, point.serial_, done);
    if (code != caors::errc::success)
      return caors::unexpected{caors::error{code}};
    return done;
  }
  /** 宿主线程等待连续成功。预算仅限制一次原生等待，零只查询。
   * 负值或外域点无效，前序失败返回错误。未完成且无阻塞能力时返回 unsupported。
   * 不代替实例推进或事件循环，超时可重试。 */
  [[nodiscard]] caors::result<wait_status>
  wait_for(completion_point point, std::chrono::nanoseconds budget) const noexcept {
    return link_.wait_for(point.domain_, point.serial_, budget);
  }
  /** 在设备执行器上等待与 reached 相同的连续成功。需要 Caors 的 gpu_async.h。
   * 取消只解除本次等待。宿主仍须推进实例和执行器至排空。
   */
  [[nodiscard]] point_wait wait_until(completion_point) const noexcept;
  /** 瞬时检查设备归属和操作支持，不提交工作。 */
  [[nodiscard]] caors::error check(const device& owner, queue_operation op) const noexcept;

private:
  friend struct detail::timeline;
  friend class device;
  explicit queue(detail::link value) noexcept : link_(std::move(value)) {}
  detail::link link_;
};

/** 按值保留队列与目标点，不借用提交观察者。 */
struct point_wait {
  queue target;
  completion_point point;
};
inline point_wait queue::wait_until(completion_point point) const noexcept {
  return {*this, point};
}

/** 只移动的资源所有者。在设备的宿主线程操作，重置立即撤销借用。 */
template <class Ref> class resource {
public:
  resource() noexcept = default;
  resource(resource&&) noexcept = default;
  resource& operator=(resource&& other) noexcept {
    if (this != &other) {
      reset();
      link_ = std::move(other.link_);
    }
    return *this;
  }
  ~resource() { reset(); }
  void reset() noexcept {
    link_.release_resource();
    link_ = {};
  }
  [[nodiscard]] Ref ref() const noexcept { return Ref(link_.identity()); }
  [[nodiscard]] bool empty() const noexcept { return !link_.valid(); }

private:
  friend class request<resource>;
  explicit resource(detail::link value) noexcept : link_(std::move(value)) {}
  detail::link link_;
};
using sampler = resource<sampler_ref>;
using bind_group_layout = resource<bind_group_layout_ref>;
using bind_group = resource<bind_group_ref>;
using compute_pipeline = resource<compute_pipeline_ref>;
using graphics_pipeline = resource<graphics_pipeline_ref>;
using compute_pipeline_request = request<compute_pipeline>;
using graphics_pipeline_request = request<graphics_pipeline>;
using pipeline_layout = resource<pipeline_layout_ref>;
using bind_group_layout_request = request<bind_group_layout>;
using bind_group_request = request<bind_group>;
using pipeline_layout_request = request<pipeline_layout>;
using shader_module = resource<shader_module_ref>;
using shader_module_request = request<shader_module>;
using sampler_request = request<sampler>;
using buffer = resource<buffer_ref>;
using texture = resource<texture_ref>;
using texture_view = resource<texture_view_ref>;
using texture_request = request<texture>;
using texture_view_request = request<texture_view>;
using buffer_request = request<buffer>;

/** 一帧的独占租约。宿主线程使用，结束后已借出的录制器仍可独立工作。 */
class frame_lease {
public:
  frame_lease(frame_lease&&) noexcept = default;
  frame_lease& operator=(frame_lease&& other) noexcept {
    if (this != &other) {
      end();
      link_ = std::move(other.link_);
      key_ = other.key_;
    }
    return *this;
  }
  ~frame_lease() { end(); }
  /** 每次创建独立录制器。租约结束或上下文关闭后拒绝新增工作。 */
  [[nodiscard]] caors::result<command_encoder>
  create_command_encoder(std::string_view debug_name = {}) const noexcept {
    detail::recording* out{};
    auto code = link_.frame_recording(key_, out);
    if (code != caors::errc::success)
      return caors::unexpected{caors::error{code}};
    detail::name_commands(out, debug_name, false);
    return command_encoder(out);
  }
  /** 幂等归还。未提交命令和仍在执行的工作继续保留帧槽。 */
  void end() noexcept {
    link_.end_frame(key_);
    link_ = {};
  }

private:
  friend class frame_context;
  frame_lease(detail::link owner, detail::frame_key key) noexcept
      : link_(std::move(owner)), key_(key) {}
  detail::link link_;
  detail::frame_key key_;
};

/** 可选的帧槽池。宿主串行使用，无需关联窗口。 */
class frame_context {
public:
  frame_context(frame_context&&) noexcept = default;
  frame_context& operator=(frame_context&& other) noexcept {
    if (this != &other) {
      request_close();
      link_ = std::move(other.link_);
    }
    return *this;
  }
  ~frame_context() { request_close(); }
  /** 非阻塞开始一帧。槽满返回 busy，继续推进实例后重试。 */
  [[nodiscard]] caors::result<frame_lease, frame_error> try_begin() const noexcept {
    detail::frame_key key{};
    auto error = link_.begin_frame(key);
    if (error.reason.failed())
      return caors::unexpected{error};
    return frame_lease(link_, key);
  }
  /** 停止新增租约和录制器，不撤销已交付的工作。 */
  void request_close() noexcept { link_.stop(); }
  [[nodiscard]] close_progress close_status() const noexcept { return link_.status(); }

private:
  friend class device;
  explicit frame_context(detail::link owner) noexcept : link_(std::move(owner)) {}
  detail::link link_;
};

/** 唯一设备所有者。由创建实例的宿主线程使用。销毁请求局部关闭，不等待。 */
class device {
  friend struct detail::device_borrow;
  friend struct detail::sample_access;

public:
  /** 以下采集操作在宿主协调线程串行调用。关闭或无时间戳能力时拒绝启动。 */
  [[nodiscard]] profile_capabilities profiling_capabilities() const noexcept {
    return link_.profile_caps();
  }
  [[nodiscard]] caors::result<capture_id>
  start_profiling(profile_options options = {}) const noexcept {
    return link_.start_profile(options);
  }
  /** 停止新采样。过期或跨设备身份返回 false，旧结果仍可交付。 */
  [[nodiscard]] bool stop_profiling(capture_id id) const noexcept { return link_.stop_profile(id); }
  [[nodiscard]] profile_statistics profiling_statistics() const noexcept { return link_.stats(); }
  [[nodiscard]] bool capturing() const noexcept { return link_.stats().capturing; }
  /** 单消费者按发布顺序取走已完成样本，不等待 GPU。空输出不消费。 */
  [[nodiscard]] profile_batch collect_profiles(std::span<profile_sample> out) const noexcept {
    return link_.collect(out);
  }
  /** 开始一批上传，使用设备默认队列提交结束后的命令。 */
  [[nodiscard]] caors::result<upload_batch, transfer_error> create_upload_batch() const noexcept {
    detail::recording* op{};
    auto code = link_.begin_recording(op);
    if (code != caors::errc::success)
      return caors::unexpected{upload_batch::failure(code)};
    return upload_batch(op);
  }
  /** 异步请求直接映射。偏移须八字节对齐，长度非零且四字节对齐。冲突返回 pending。 */
  [[nodiscard]] request<mapping_lease> request_mapping(buffer_ref ref, map_access access,
                                                       std::uint64_t offset,
                                                       std::uint64_t size) const noexcept {
    return request<mapping_lease>(link_.map(ref.id_, access, offset, size));
  }
  /** 设备线程查询创建描述副本。失效、跨设备或关闭时失败，不延长借用寿命。 */
  [[nodiscard]] caors::result<buffer_desc> describe(buffer_ref ref) const noexcept {
    return link_.describe_buffer(ref.id_);
  }
  /** 设备线程查询纹理描述副本。失效、跨设备或关闭时失败，不延长借用寿命。 */
  [[nodiscard]] caors::result<texture_desc> describe(texture_ref ref) const noexcept {
    return link_.describe_texture(ref.id_);
  }
  /** 查询本设备有效缓冲的直接访问和复制许可，关闭后拒绝。 */
  [[nodiscard]] caors::result<buffer_access> query_access(buffer_ref ref) const noexcept {
    return link_.access(ref.id_);
  }
  /** 设备实际采用的上限。空值表示未设置额外上限。 */
  [[nodiscard]] caors::result<memory_limits> effective_budget() const noexcept {
    return link_.budget();
  }
  /** 宿主线程按实际保活路径深度优先复制资源及依赖。不推进设备，失效或外域身份失败。 */
  template <request_stage Kind>
  [[nodiscard]] caors::result<inspection> inspect(resource_ref<Kind> ref,
                                                  std::span<resource_info> output) const noexcept {
    return link_.inspect(ref.id_, Kind, output);
  }
  /** 宿主线程读取瞬时字节计数，不推进设备，也不预留容量。 */
  [[nodiscard]] caors::result<memory_stats> memory_usage() const noexcept { return link_.usage(); }
  /** 创建独立帧上下文。槽按需分配，设备关闭时一并停止接纳。 */
  [[nodiscard]] caors::result<frame_context>
  create_frame_context(frame_context_desc desc) const noexcept {
    auto frames = link_.create_frames(desc);
    if (!frames.valid())
      return caors::unexpected{caors::error{frames.error()}};
    return frame_context(std::move(frames));
  }
  /** 请求同实例目标的独占配置。目标关闭或请求取消后仍须推进实例。 */
  [[nodiscard]] swapchain_request request_swapchain(const surface_ref& target,
                                                    swapchain_desc desc) const noexcept {
    return swapchain_request(link_.configure(target.link_, desc));
  }

  device(device&&) noexcept = default;
  device& operator=(device&& other) noexcept {
    if (this != &other) {
      request_close();
      link_ = std::move(other.link_);
    }
    return *this;
  }
  ~device() { request_close(); }
  /** 在宿主线程创建。关闭时须归还录制器和未提交命令。 */
  [[nodiscard]] caors::result<command_encoder>
  create_command_encoder(std::string_view debug_name = {}) const noexcept {
    detail::recording* out{};
    auto code = link_.begin_recording(out);
    if (code != caors::errc::success)
      return caors::unexpected{caors::error{code}};
    detail::name_commands(out, debug_name, false);
    return command_encoder(out);
  }
  /** 非阻塞创建。名称仅在调用期借用，格式同标记。名称无效时忽略，不参与资源复用。 */
  [[nodiscard]] buffer_request request_buffer(buffer_desc desc,
                                              std::string_view debug_name = {}) const noexcept {
    return buffer_request(link_.allocate(request_stage::buffer, {.buffer = desc}, debug_name));
  }
  /** 请求创建纹理。与缓冲区共用宿主线程和实例推进约定。 */
  [[nodiscard]] texture_request request_texture(texture_desc desc,
                                                std::string_view debug_name = {}) const noexcept {
    return texture_request(link_.allocate(request_stage::texture, {.image = desc}, debug_name));
  }
  /** 请求时取得纹理保活。成功后视图可独立于原所有者使用。 */
  [[nodiscard]] texture_view_request
  request_texture_view(texture_ref image, texture_view_desc desc = {},
                       std::string_view debug_name = {}) const noexcept {
    return texture_view_request(link_.allocate(request_stage::texture_view,
                                               {.parent = image.id_, .view = desc}, debug_name));
  }
  /** 请求不可变采样器。通过设备所属实例推进并在宿主线程取值。 */
  [[nodiscard]] sampler_request request_sampler(sampler_desc desc = {}) const noexcept {
    return sampler_request(link_.allocate(request_stage::sampler, {.sampling = desc}));
  }
  /** 在宿主线程发起请求。相同代码在设备内复用，独立交付。通过实例推进，失败不发布模块。 */
  [[nodiscard]] shader_module_request
  request_shader_module(shader_code code, std::string_view debug_name = {}) const noexcept {
    return shader_module_request(
        link_.allocate(request_stage::shader_module, {.shader = code}, debug_name));
  }
  /** 宿主线程合并本应用导出的可信快照。只借用到返回，损坏或不兼容时可继续普通创建。 */
  [[nodiscard]] caors::result<void>
  import_driver_cache(std::span<const std::byte> bytes) const noexcept {
    return link_.import_cache(bytes);
  }
  /** 宿主线程导出独立快照。无显式驱动缓存时，导入与导出均返回 unsupported。 */
  [[nodiscard]] caors::result<caors::byte_buffer> export_driver_cache() const noexcept {
    return link_.export_cache();
  }
  /** 在分配子区间前读取设备对齐要求。关闭后返回零值。 */
  [[nodiscard]] gpu::binding_limits binding_limits() const noexcept { return link_.binding_caps(); }
  /** 宿主线程同步预检一个计算入口或一对顶点和片元入口的静态绑定。输入仅借用至返回。
   * 同槽跨阶段共享。声明冲突返回 invalid_argument，额度不足返回 unsupported。
   * 不创建设备资源，不替代最终布局、动态偏移和管线验证。关闭后返回 cancelled。 */
  [[nodiscard]] caors::result<void>
  check_shader_bindings(std::span<const reflected_entry> entries) const noexcept {
    return link_.check_shader_bindings(entries);
  }
  /** 关闭后返回零能力。布局描述能力另见 binding_limits()。 */
  [[nodiscard]] gpu::pipeline_limits pipeline_limits() const noexcept {
    return link_.pipeline_caps();
  }
  /** 按编号匹配，顺序无关。描述仅借用到调用返回，等价请求各自取得独立所有者。 */
  [[nodiscard]] bind_group_layout_request
  request_bind_group_layout(std::span<const binding_layout> fields) const noexcept {
    return bind_group_layout_request(link_.allocate(
        request_stage::bind_group_layout, {.fields = fields.data(), .count = fields.size()}));
  }
  /** 创建不可变绑定组。请求保留布局和全部资源，调用方可随后重置所有者。 */
  [[nodiscard]] bind_group_request
  request_bind_group(bind_group_layout_ref layout,
                     std::span<const binding> entries) const noexcept {
    return bind_group_request(
        link_.allocate(request_stage::bind_group,
                       {.parent = layout.id_, .entries = entries.data(), .count = entries.size()}));
  }
  /** 组号由下标确定，等价布局可互换。每次请求均按需核对显式接口声明。 */
  [[nodiscard]] pipeline_layout_request
  request_pipeline_layout(std::span<const bind_group_layout_ref> groups,
                          std::span<const shader_binding> requirements = {}) const noexcept {
    return pipeline_layout_request(
        link_.allocate(request_stage::pipeline_layout, {.groups = groups.data(),
                                                        .count = groups.size(),
                                                        .requirements = requirements.data(),
                                                        .requirement_count = requirements.size()}));
  }
  /** 校验计算入口与显式布局。返回后可释放模块、布局及入口字符串。
   * 同设备等价请求共享在途创建或存活管线。取消和取值相互独立，失败不发布管线。
   */
  [[nodiscard]] compute_pipeline_request
  request_compute_pipeline(pipeline_layout_ref layout, shader_entry compute,
                           pipeline_use use = pipeline_use::normal,
                           std::string_view debug_name = {}) const noexcept {
    return compute_pipeline_request(link_.allocate(request_stage::compute_pipeline,
                                                   {.layout = layout, .entry = compute, .use = use},
                                                   debug_name));
  }
  /** 校验两个图形入口、布局及附件声明。输入寿命、复用和取消同计算管线。 */
  [[nodiscard]] graphics_pipeline_request
  request_graphics_pipeline(graphics_pipeline_desc desc, pipeline_use use = pipeline_use::normal,
                            std::string_view debug_name = {}) const noexcept {
    return graphics_pipeline_request(link_.allocate(request_stage::graphics_pipeline,
                                                    {.layout = desc.layout,
                                                     .entry = desc.vertex,
                                                     .fragment = desc.fragment,
                                                     .use = use,
                                                     .color = desc.color,
                                                     .samples = desc.samples,
                                                     .depth = desc.depth,
                                                     .vertices = desc.vertices,
                                                     .blend = desc.blend,
                                                     .specialization = desc.specialization,
                                                     .raster = desc.raster},
                                                    debug_name));
  }
  /** 仅检查当前设备的有效借用，不延长寿命。 */
  template <request_stage Kind> [[nodiscard]] bool contains(resource_ref<Kind> ref) const noexcept {
    return link_.contains(ref.id_, Kind);
  }
  /** 在宿主线程查询同实例的有效目标。结果独立于原目标。 */
  [[nodiscard]] caors::result<surface_caps>
  query_surface(const surface_ref& target) const noexcept {
    return link_.query(target.link_);
  }
  [[nodiscard]] device_limits limits() const noexcept { return link_.limits(); }
  /** 宿主线程查询单项格式能力。结果仅适用于当前设备。 */
  [[nodiscard]] caors::result<texture_format_caps>
  query_format(texture_format format) const noexcept {
    return link_.query_format(format);
  }
  /** 宿主线程检查尺寸和用途组合，不分配资源或预留预算。 */
  [[nodiscard]] caors::result<void> check_texture(texture_desc desc) const noexcept {
    return link_.check_texture(desc);
  }
  [[nodiscard]] queue default_queue() const noexcept { return queue(link_); }
  [[nodiscard]] caors::error error() const noexcept { return link_.error(); }
  void request_close() noexcept { link_.stop(); }
  [[nodiscard]] close_progress close_status() const noexcept { return link_.status(); }

private:
  friend class request<device>;
  friend class queue;
  explicit device(detail::link value) noexcept : link_(std::move(value)) {}
  detail::link link_;
};
inline caors::error queue::check(const device& owner, queue_operation op) const noexcept {
  return link_.check(owner.link_, op);
}

/** 已选适配器。请求保留依赖，发起后可销毁适配器。
 * WebGPU 原生请求会消费适配器。再次创建收到 adapter_consumed 时从实例重新选择。 */
class adapter {
public:
  adapter(adapter&&) noexcept = default;
  adapter& operator=(adapter&& other) noexcept {
    if (this != &other) {
      link_.stop();
      link_ = std::move(other.link_);
    }
    return *this;
  }
  ~adapter() { link_.stop(); }
  /** 在宿主线程查询同实例的有效目标。结果独立于原目标。 */
  [[nodiscard]] caors::result<surface_caps>
  query_surface(const surface_ref& target) const noexcept {
    return link_.query(target.link_);
  }
  [[nodiscard]] device_limits limits() const noexcept { return link_.limits(); }
  [[nodiscard]] device_request request_device(device_desc desc = {}) const noexcept {
    return device_request(link_.start(desc, false));
  }

private:
  friend class request<adapter>;
  explicit adapter(detail::link value) noexcept : link_(std::move(value)) {}
  detail::link link_;
};

/** 单宿主线程推进的实例入口。关闭后保留本对象和事件源直至整体排空。 */
class instance {
public:
  instance(instance&&) noexcept = default;
  instance& operator=(instance&&) = delete;
  ~instance() { request_close(); }
  /** 绑定已声明的宿主来源，失败不接管窗口。 */
  [[nodiscard]] caors::result<surface> create_surface(const surface_source& source) const noexcept {
    auto value = link_.attach(source);
    if (!value.valid())
      return caors::unexpected{caors::error{value.error()}};
    return surface(std::move(value));
  }
  [[nodiscard]] device_request request_device(device_desc desc = {}) const noexcept {
    return device_request(link_.start(desc, false));
  }
  [[nodiscard]] adapter_request request_adapter(device_desc desc = {}) const noexcept {
    return adapter_request(link_.start(desc, true));
  }
  /** 设备线程查询是否有已登记唤醒的在途操作。仅用于有界退避，
   * 不表示所有工作都可等待通知。关闭期间须持续推进。 */
  [[nodiscard]] bool pending_wakeup() const noexcept { return link_.pending_wakeup(); }
  /** 有界推进所有子操作。不得重入。浏览器须返回事件循环。 */
  void poll() noexcept { link_.poll(); }
  /** 幂等停止接纳，取消未交付请求并关闭所有子设备。 */
  void request_close() noexcept { link_.stop(); }
  [[nodiscard]] close_progress close_status() const noexcept { return link_.status(); }

private:
  friend caors::result<instance> create_instance(instance_desc) noexcept;
  explicit instance(detail::link value) noexcept : link_(std::move(value)) {}
  detail::link link_;
};

/** 只建立本地入口。适配器探测和设备初始化由后续请求执行。 */
[[nodiscard]] inline caors::result<instance> create_instance(instance_desc desc = {}) noexcept {
  auto value = detail::link::create(desc);
  if (!value.valid())
    return caors::unexpected{caors::error{value.error()}};
  return instance(std::move(value));
}

namespace detail {
struct async_access {
  static void watch_point(const point_wait& wait, notification& node, bool attach) noexcept {
    wait.target.link_.watch_point(wait.point, node, attach);
  }
  static void watch_upload(const queue& q, const std::optional<submission>& sent,
                           notification& node, bool attach) noexcept {
    if (!sent)
      q.link_.watch_progress(node, attach);
    else if (attach)
      sent->subscribe(&node, false);
    else
      sent->unsubscribe(node);
  }
  template <class T> static void attach(request<T>& op, notification* n) noexcept {
    op.link_.subscribe(n);
  }
  static void attach(submission& op, notification* n) noexcept { op.subscribe(n, false); }
  static void attach(readback& op, notification* n) noexcept { op.work_.subscribe(n, true); }
};
} // namespace detail

} // namespace granit::gpu
