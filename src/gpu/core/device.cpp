// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include "../../shared/cpu_profile.h"
#include "../../shared/resource_shape.h"
#include "command/recording.h"
#include "command/timeline.h"
#include "core/resource_owner.h"
#include "diagnostics/inspection.h"
#include "memory/buffer_validation.h"
#include "pipeline/pipeline_cache.h"
#include "shader/backend.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <caors/containers/vector.h>
#include <granit/gpu/surface_source.h>

#include <cmath>
#include <cstdio>
#include <new>

namespace granit::gpu::detail {

struct frame_pool {
  std::uint32_t limit{};
  caors::vector<std::shared_ptr<frame_slot>> slots;

  bool live(frame_key key) const noexcept {
    return key.index < slots.size() && slots[key.index]->open &&
           slots[key.index]->incarnation == key.incarnation;
  }

  close_blocker blocker() const noexcept {
    auto result = close_blocker::none;
    for (const auto& slot : slots) {
      if (slot->open)
        return close_blocker::frame_lease;
      if (slot.use_count() > 1)
        result = slot->submitted ? close_blocker::execution : close_blocker::recording;
    }
    return result;
  }
};
struct mapping_state {
  retained buffer;
  std::uint64_t offset{}, size{};
  std::byte* data{};
  caors::vector<initialized_range> committed, discarded;

  // 在交付前准备两套范围，归还和析构均不再分配。
  bool prepare() {
    auto end = offset + size;
    if (buffer->native->direct == map_access::read)
      return std::ranges::any_of(buffer->scheduled,
                                 [&](auto r) { return r.begin <= offset && r.end >= end; });
    initialized_range added{offset, end};
    for (auto r : buffer->scheduled) {
      if (r.end <= offset || r.begin >= end)
        discarded.push_back(r);
      else {
        if (r.begin < offset)
          discarded.push_back({r.begin, offset});
        if (r.end > end)
          discarded.push_back({end, r.end});
      }
      if (r.end < added.begin || r.begin > added.end)
        committed.push_back(r);
      else {
        added.begin = std::min(added.begin, r.begin);
        added.end = std::max(added.end, r.end);
      }
    }
    committed.push_back(added);
    std::ranges::sort(committed, {}, &initialized_range::begin);
    return true;
  }
  ~mapping_state() {
    if (data)
      buffer->native->end_map(false);
    if (buffer)
      buffer->mapping = false;
  }
};
struct state {
  notification* waiter{};
  notification* progress{};
  void notify() noexcept {
    if (waiter && (ready || failure.reason.failed()))
      notification::send(waiter);
  }
  std::unique_ptr<profile_state> profiling;
  std::unique_ptr<mapping_state> mapping;
  std::unique_ptr<memory_pool> memory;
  std::unique_ptr<frame_pool> frames;
  std::shared_ptr<resources> table;
  std::unique_ptr<pipeline_cache> pipelines;
  caors::vector<std::unique_ptr<recording>> recordings;
  std::shared_ptr<resource_record> creating;
  resource_owner<resource_record> owned;
  // root 为空且 is_root 为假时，该记录已脱离实例，仅保留结果和身份。
  state* root{};
  state* next{};
  state* head{};
  state* tail{};
  native_task* task{};
  std::unique_ptr<timeline> line;
  std::size_t references{1};
  unsigned kinds{};
  bool is_surface{}, warmup{};
  bool replace_generation{};
  state* chain{};
  state* window{};
  state* parent_device{};
  retained current_image;
  // 仅追踪本代视图的录制和提交保活。原生图像的再次取得和信号量复用由后端证明。
  std::array<std::weak_ptr<resource_record>, 2> previous;
  std::size_t current_slot{};
  void end_image() noexcept {
    if (!current_image)
      return;
    current_image->expired.store(true);
    previous[current_slot] = current_image;
    owned.reset();
    current_image.reset();
  }
  std::unique_ptr<native_chain> generation;
  swapchain_desc desired{};
  target_state phase{target_state::reconfiguring};
  caors::error config_error{};
  surface_target source{};
  unsigned probes{};
  caors::vector<state*> dependencies;
  caors::vector<surface_target> targets;
  bool cancelled_target() const noexcept {
    for (auto* dependency : dependencies)
      if (dependency->closing)
        return true;
    return false;
  }
  void release_targets() noexcept {
    for (auto* dependency : dependencies)
      --dependency->probes;
    dependencies.clear();
  }
  std::shared_ptr<progress_channel> channel;
  bool is_root{};
  bool initializing{};
  bool closing{};
  bool drained{};
  bool taken{};
  bool ready{};
  request_error failure{};
  caors::errc fault{};
  close_fault first{};
  bool lost{};

  // 设备节点持有代内计数，请求节点复制发起时的身份。仅由宿主线程推进。
  operation_id diagnostic{};
  operation_id next_operation() noexcept {
    if (diagnostic.operation == UINT64_MAX)
      return {};
    return {diagnostic.device, ++diagnostic.operation};
  }

  void report(close_fault reason, caors::errc code = caors::errc::backend_failure) noexcept {
    const bool new_loss = reason == close_fault::device_lost && !lost;
    const bool new_failure = reason == close_fault::backend_failure && first == close_fault::none;
    if (first == close_fault::none) {
      fault = code;
      first = reason;
    }
    lost |= reason == close_fault::device_lost;
    if (root)
      root->report(reason, code);
    if (task && (new_loss || new_failure))
      backend_error{next_operation(),
                    new_loss ? backend_failure::device_lost : backend_failure::device_failure}
          .emit();
  }
  device_desc desc{};
  device_limits enabled{};
  close_blocker blocker{close_blocker::initialization};

  void append(state* child) noexcept {
    if (tail)
      tail->next = child;
    else
      head = child;
    tail = child;
    child->next = nullptr;
  }

  void stop() noexcept {
    if (closing)
      return;
    closing = true;
    if (profiling)
      profiling->stop();
    if (chain)
      chain->stop();
    if (window)
      end_image();
    for (auto& op : recordings)
      op->stopped.store(true);
    for (auto* child = head; child; child = child->next)
      child->stop();
    if (is_root) {
      drained = !head;
    } else if (!taken && failure.reason.ok()) {
      failure = {caors::errc::cancelled, request_stage::delivery};
    }
  }
};

namespace {
bool step(state& item) noexcept;

void drop(state* value) noexcept {
  if (!value || --value->references)
    return;
  if (value->channel)
    value->channel->callback = {};
  if (value->is_root && value->head) {
    // 宿主违反排空约定。不能销毁仍可能被回调或原生工作线程访问的记录。
    std::fputs("Granit: instance destroyed before drain\n", stderr);
    value->stop();
    while (auto* child = value->head) {
      value->head = child->next;
      child->next = nullptr;
      if (step(*child)) {
        drop(child);
      } else {
        // 最后入口已丢失，没有合法的下一次推进。只保留仍可能被访问的记录。
        child->root = nullptr;
      }
    }
  }
  delete value;
}

bool valid_config(swapchain_desc desc) noexcept {
  return is_present_format(desc.color.format) && desc.color.space == color_space::srgb_nonlinear &&
         desc.mode <= present_mode::immediate;
}

// 交换链由设备子队列推进，同时占用 Surface 到最后一个原生操作退出。
bool pump_chain(state& device, state& item) noexcept {
  GRANIT_PROFILE_DETAIL("gpu.poll.swapchain");
  if (device.closing)
    item.stop();
  if (item.generation && !item.generation->complete())
    return false;
  if (item.current_image && !item.generation->current()) {
    item.end_image();
    item.phase = target_state::reconfiguring;
    item.replace_generation = true;
  }
  bool retired = true;
  if ((item.closing || item.replace_generation) && item.generation) {
    if (!item.previous[0].expired() || !item.previous[1].expired()) {
      item.blocker = close_blocker::recording;
      return false;
    }
    retired = item.generation->retire();
  }
  // 某一张图像已报告设备丢失时立即停止接纳，其他图像仍须逐项取得安全证明。
  if (item.generation && item.generation->lost) {
    device.report(close_fault::device_lost);
    device.stop();
    item.stop();
  }
  if (!retired) {
    item.blocker = close_blocker::safety;
    if (item.generation->code != caors::errc::success && item.fault == caors::errc::success)
      item.report(close_fault::backend_failure);
    return false;
  }
  if (!item.closing && item.phase == target_state::reconfiguring) {
    if (item.replace_generation) {
      item.generation.reset();
      item.replace_generation = false;
    }
    if (!item.generation) {
      item.generation.reset(configure_target(*device.task, item.window->source, item.desired));
      if (item.generation && !item.generation->complete())
        return false;
    }
    auto* gen = item.generation.get();
    item.config_error = gen ? gen->code : caors::errc::out_of_memory;
    if (gen && gen->lost) {
      device.report(close_fault::device_lost);
      device.stop();
      item.stop();
    } else if (item.config_error.failed()) {
      item.phase = target_state::failed;
      item.generation.reset();
      if (!item.taken) {
        item.failure = {item.config_error, request_stage::swapchain};
        item.stop();
      }
    } else {
      item.phase = gen->actual.pixels.width && gen->actual.pixels.height ? target_state::ready
                                                                         : target_state::paused;
      item.ready = true;
    }
  }
  if (!item.closing)
    return false;
  item.generation.reset();
  item.window->chain = nullptr;
  item.window = nullptr;
  item.parent_device = nullptr;
  item.drained = true;
  return true;
}

// 设备保留未交付请求，已交付的 Owner 只弱引用设备资源表。
void pump_resources(state& device) noexcept {
  GRANIT_PROFILE_DETAIL("gpu.poll.resources");
  auto* last = device.tail;
  for (unsigned i = 0; i < 32 && device.head; ++i) {
    auto* op = device.head;
    const bool end = op == last;
    device.head = op->next;
    if (!device.head)
      device.tail = nullptr;
    op->next = nullptr;
    if (op->mapping) {
      auto& m = *op->mapping;
      if (device.closing || (!op->taken && m.buffer.use_count() == 1))
        op->stop();
      if (!op->closing && !op->ready) {
        auto code = m.buffer->native->begin_map(m.data);
        if (code != caors::errc::success) {
          op->failure = {code, request_stage::mapping};
          op->stop();
          if (m.buffer->native->lost) {
            device.report(close_fault::device_lost);
            device.stop();
          }
        } else
          op->ready = true;
      }
      op->notify();
      if (op->closing && (!op->taken || !m.data || op->failure.reason.failed())) {
        op->mapping.reset();
        op->parent_device = nullptr;
        drop(op);
      } else {
        op->blocker = close_blocker::mapping_lease;
        device.append(op);
      }
      if (end)
        break;
      continue;
    }
    if (op->frames) {
      if (device.lost)
        op->report(close_fault::device_lost);
      if (device.closing)
        op->stop();
      if (op->closing)
        op->blocker = op->frames->blocker();
      if (op->closing && op->blocker == close_blocker::none) {
        op->drained = true;
        op->parent_device = nullptr;
        op->frames.reset();
        drop(op);
      } else
        device.append(op);
      if (end)
        break;
      continue;
    }
    if (op->window) {
      const bool done = pump_chain(device, *op);
      op->notify();
      if (done)
        drop(op);
      else
        device.append(op);
      if (end)
        break;
      continue;
    }
    if (op->creating && !op->creating->native->pending) {
      auto& native = *op->creating->native;
      if (native.lost) {
        device.report(close_fault::device_lost);
        device.stop();
      }
      // 布局与管线可由多个请求共享，发布单个身份失败不能修改底层创建结果。
      auto delivery = native.code;
      if (!op->closing && !device.closing && delivery == caors::errc::success) {
#if defined(__cpp_exceptions)
        try {
#endif
#if GRANIT_ENABLE_GPU_DEBUG_LABELS
          if (op->creating->debug_name && !native.named) {
            name_object(*device.task, *op->creating, op->creating->debug_name->data());
            native.named = true;
          }
#endif
          op->owned = resource_owner<resource_record>::create(device.table, op->creating);
          op->ready = !op->owned.empty();
          if (!op->ready)
            delivery = caors::errc::out_of_memory;
#if defined(__cpp_exceptions)
        } catch (...) {
          delivery = caors::errc::out_of_memory;
        }
#endif
      }
      if (!op->ready && op->failure.reason.ok()) {
        op->failure = {delivery == caors::errc::success ? caors::errc::cancelled : delivery,
                       op->creating->kind,
                       native.budget_required,
                       native.budget_available,
                       native.issue,
                       native.line,
                       native.column};
        if (delivery != caors::errc::success && delivery != caors::errc::cancelled)
          backend_error{op->diagnostic, native.issue == request_issue::invalid_shader
                                            ? backend_failure::invalid_shader
                                            : backend_failure::resource_failed}
              .emit();
        op->stop();
      }
      op->creating.reset();
    }
    op->notify();
    if (!op->creating && (op->taken || op->closing)) {
      if (!op->taken)
        op->owned.reset();
      drop(op);
    } else
      device.append(op);
    if (end)
      break;
  }
}

bool step(state& item) noexcept {
  if (item.is_surface) {
    if (!item.closing || item.probes || item.chain)
      return false;
    unbind_target(item.source);
    item.drained = true;
    item.root = nullptr;
    return true;
  }
  if (item.cancelled_target())
    item.stop();
  // 推进原生通知，但在最后一项释放前不得销毁设备。
  progress info;
  {
    GRANIT_PROFILE_DETAIL("gpu.poll.advance");
    info = advance(*item.task, item.closing && !item.line && !item.head && !item.table,
                   item.root->initializing);
  }
  item.blocker = info.waiting;
  if (info.code != caors::errc::success) {
    if (item.taken || item.closing) {
      item.report(info.lost ? close_fault::device_lost : close_fault::backend_failure, info.code);
    } else if (item.failure.reason.ok()) {
      item.failure = {info.code, info.stage, item.desc.required_limits.max_buffer_size,
                      info.limits.max_buffer_size, info.issue};
      const auto need = item.desc.required_limits;
      const auto have = info.limits;
      if (info.code == caors::errc::unsupported && info.issue == request_issue::none &&
          have.max_texture_dimension_2d && have.max_buffer_size >= need.max_buffer_size) {
        if (have.max_texture_dimension_2d < need.max_texture_dimension_2d)
          item.failure = {info.code, info.stage, need.max_texture_dimension_2d,
                          have.max_texture_dimension_2d, request_issue::texture_dimension_limit};
        else if (have.max_texture_array_layers < need.max_texture_array_layers)
          item.failure = {info.code, info.stage, need.max_texture_array_layers,
                          have.max_texture_array_layers, request_issue::texture_layer_limit};
      }
      if (info.code != caors::errc::cancelled)
        backend_error{item.next_operation(), backend_failure::initialization_failed}.emit();
    }
    item.stop();
  }
  if (item.head)
    pump_resources(item);
  {
    GRANIT_PROFILE_DETAIL("gpu.poll.recordings");
    std::erase_if(item.recordings, [](const auto& op) {
      return op->returned.load() && (!op->work || op->commands().quiet());
    });
  }
  if (item.line) {
    // 接纳不明只隔离后续工作。已接纳的独立提交仍按自身证据结算。
    bool pending = item.line->poll(item.lost);
    if (item.line->lost)
      item.report(close_fault::device_lost);
    if (item.line->gap)
      item.report(close_fault::completion_failed);
    if (item.line->lost || item.line->gap)
      item.stop();
    if (item.closing) {
      item.blocker = pending ? close_blocker::execution : close_blocker::cleanup;
      if (item.line->awaiting_callback)
        item.blocker = close_blocker::callback;
      if (item.line->awaiting_safety)
        item.blocker = close_blocker::safety;
      if (!pending)
        item.line.reset();
      return false;
    }
  }
  if (info.waiting != close_blocker::none)
    return false;
  if (!item.closing) {
    item.enabled = info.limits;
    item.ready = true;
    return false;
  }
  if (!item.recordings.empty()) {
    item.blocker = close_blocker::recording;
    for (auto& op : item.recordings)
      if (op->returned.load() && op->work && !op->commands().quiet())
        item.blocker = close_blocker::callback;
    return false;
  }
  if (item.head || item.table) {
    item.blocker = item.head ? close_blocker::callback : close_blocker::cleanup;
    if (item.head && (item.head->frames || item.head->mapping))
      item.blocker = item.head->blocker;
    if (!item.head) {
      item.pipelines.reset();
      item.table.reset();
      item.memory.reset();
    }
    return false;
  }
  item.memory.reset();
  dispose(item.task);
  item.release_targets();
  item.task = nullptr;
  item.root = nullptr;
  item.drained = true;
  return true;
}
} // namespace

link::link(const link& other) noexcept
    : ptr_(other.ptr_), immediate_(other.immediate_), issue_(other.issue_) {
  if (ptr_)
    ++ptr_->references;
}
link::link(link&& other) noexcept
    : ptr_(std::exchange(other.ptr_, nullptr)),
      immediate_(std::exchange(other.immediate_, caors::errc::invalid_argument)),
      issue_(std::exchange(other.issue_, request_issue::empty)) {}
link& link::operator=(const link& other) noexcept { return *this = link(other); }
link& link::operator=(link&& other) noexcept {
  if (this != &other) {
    drop(ptr_);
    ptr_ = std::exchange(other.ptr_, nullptr);
    immediate_ = std::exchange(other.immediate_, caors::errc::invalid_argument);
    issue_ = std::exchange(other.issue_, request_issue::empty);
  }
  return *this;
}
link::~link() { drop(ptr_); }

link link::create(instance_desc desc) noexcept {
  link out;
  unsigned kinds{};
  for (auto k : desc.presentation_sources) {
    if (k > surface_kind::canvas)
      return out;
    if (!(supported_sources() & bit(k))) {
      out.immediate_ = caors::errc::unsupported;
      return out;
    }
    kinds |= bit(k);
  }
  out.ptr_ = new (std::nothrow) state;
  if (!out.ptr_) {
    out.immediate_ = caors::errc::out_of_memory;
    return out;
  }
  if (desc.progress.wake) {
#if defined(__cpp_exceptions)
    try {
#endif
      out.ptr_->channel = std::make_shared<progress_channel>();
      out.ptr_->channel->callback = desc.progress;
#if defined(__cpp_exceptions)
    } catch (const std::bad_alloc&) {
      delete std::exchange(out.ptr_, nullptr);
      out.immediate_ = caors::errc::out_of_memory;
      return out;
    }
#endif
  }
  out.ptr_->is_root = true;
  out.ptr_->kinds = kinds;
  return out;
}

link link::attach(const surface_source& input) const noexcept {
  link out;
  if (!ptr_ || !ptr_->is_root || ptr_->closing)
    return out;
  if (!(ptr_->kinds & bit(input.kind()))) {
    out.immediate_ = caors::errc::unsupported;
    return out;
  }
  auto* item = new (std::nothrow) state;
  if (!item) {
    out.immediate_ = caors::errc::out_of_memory;
    return out;
  }
  item->source = {input};
  out.immediate_ = bind_target(item->source);
  if (out.immediate_ != caors::errc::success) {
    delete item;
    return out;
  }
  item->is_surface = true;
  item->taken = true;
  item->root = ptr_;
  item->blocker = close_blocker::cleanup;
  ptr_->append(item);
  ++item->references;
  return link(item);
}

link link::configure(const link& source, swapchain_desc desc) const noexcept {
  link out;
  auto* window = source.ptr_;
  if (!ptr_ || ptr_->closing || !ptr_->ready || !window || !window->is_surface || window->closing ||
      window->root != ptr_->root || window->chain || !valid_config(desc))
    return out;
  auto* op = new (std::nothrow) state;
  if (!op) {
    out.immediate_ = caors::errc::out_of_memory;
    return out;
  }
  op->desired = desc;
  op->window = window;
  op->parent_device = ptr_;
  window->chain = op;
  ptr_->append(op);
  ++op->references;
  return link(op);
}
acquire_error link::acquire(resource_id& id, bool overlap) const noexcept {
  using caors::errc;
  using enum acquire_issue;
  switch (phase()) {
  case target_state::ready:
    break;
  case target_state::closing:
    return {closed, errc::cancelled};
  case target_state::paused:
    return {paused, errc::pending};
  case target_state::outdated:
    return {outdated, errc::backend_failure};
  case target_state::lost:
    return {surface_lost, errc::backend_failure};
  case target_state::failed:
    return {failed, ptr_->config_error};
  default:
    return {not_ready, errc::pending};
  }
  auto& item = *ptr_;
  auto& device = *item.parent_device;
  if (item.current_image || presentation_busy(*device.task))
    return {not_ready, errc::pending};
  const bool first = !item.previous[0].expired();
  const bool second = !item.previous[1].expired();
  if ((first && second) ||
      ((first || second) && !(overlap && item.generation->overlap_presented_views)))
    return {not_ready, errc::pending};
  retained view;
#if defined(__cpp_exceptions)
  try {
#endif
    if (!device.table)
      device.table = std::make_shared<resources>();
    view = std::make_shared<resource_record>();
    view->parent = std::make_shared<resource_record>();
    view->parent->kind = request_stage::texture;
    view->kind = request_stage::texture_view;
    auto& desc = item.generation->actual;
    view->image = view->parent->image = {desc.pixels.width,
                                         desc.pixels.height,
                                         1,
                                         1,
                                         desc.color.format,
                                         texture_usage::render_attachment};
    view->view = {0, 1, 0, 1, view_dimension::d2};
    view->chain = item.generation.get();
    item.owned = resource_owner<resource_record>::create(device.table, view);
#if defined(__cpp_exceptions)
  } catch (...) {
    return {failed, errc::out_of_memory};
  }
#endif
  if (item.owned.empty())
    return {failed, errc::out_of_memory};
  auto error = item.generation->acquire(*view);
  if (error.reason.failed()) {
    item.owned.reset();
    if (error.issue != not_ready) {
      item.config_error = error.reason;
      item.phase = error.issue == outdated       ? target_state::outdated
                   : error.issue == surface_lost ? target_state::lost
                                                 : target_state::failed;
      if (error.issue == device_lost) {
        device.report(close_fault::device_lost);
        device.stop();
      }
    }
    return error;
  }
  item.current_slot = first ? 1 : 0;
  item.current_image = std::move(view);
  id = identity();
  return {};
}
bool link::current(resource_id id) const noexcept {
  return ptr_ && ptr_->current_image && id == identity() && ptr_->generation->current();
}
void link::discard(resource_id id) noexcept {
  if (!ptr_ || !ptr_->current_image || id != identity())
    return;
  ptr_->end_image();
  ptr_->replace_generation = true;
  ptr_->phase = target_state::reconfiguring;
}
present_receipt link::present(const link& source, resource_id id, completion_point point) noexcept {
  using caors::errc;
  if (ptr_ != source.ptr_ || !current(id) || ptr_->current_image->rendered != point)
    return {source.current(id) ? present_disposition::retained : present_disposition::consumed,
            phase(), errc::invalid_argument};
  auto& device = *ptr_->parent_device;
  if (presentation_busy(*device.task))
    return {present_disposition::retained, phase(), errc::pending};
  auto result = ptr_->generation->present();
  if (result.disposition != present_disposition::retained) {
    ptr_->end_image();
    ptr_->phase = result.state;
    ptr_->config_error = result.error;
    if (ptr_->generation->lost) {
      device.report(close_fault::device_lost);
      device.stop();
    }
  }
  return result;
}

target_state link::phase() const noexcept {
  return !ptr_ || ptr_->closing ? target_state::closing : ptr_->phase;
}
caors::result<swapchain_desc> link::configuration() const noexcept {
  if (phase() == target_state::ready)
    return ptr_->generation->actual;
  if (phase() == target_state::lost || phase() == target_state::outdated)
    return caors::unexpected{caors::error{caors::errc::backend_failure}};
  auto code = phase() == target_state::closing  ? caors::errc::cancelled
              : phase() == target_state::failed ? ptr_->config_error
                                                : caors::errc::pending;
  return caors::unexpected{caors::error{code}};
}
caors::errc link::reconfigure(swapchain_desc desc) noexcept {
  if (phase() == target_state::closing || !valid_config(desc))
    return caors::errc::invalid_argument;
  if (phase() == target_state::reconfiguring)
    return caors::errc::pending;
  ptr_->end_image();
  ptr_->desired = desc;
  ptr_->phase = target_state::reconfiguring;
  ptr_->replace_generation = true;
  return caors::errc::success;
}
void link::mark_lost() noexcept {
  if (ptr_ && ptr_->is_surface && !ptr_->closing) {
    ptr_->fault = caors::errc::backend_failure;
    ptr_->first = close_fault::backend_failure;
    ptr_->stop();
  }
}

caors::result<surface_caps> link::query(const link& source) const noexcept {
  auto* s = source.ptr_;
  if (!ptr_ || ptr_->closing || !ptr_->ready || !ptr_->task || !s || !s->is_surface || s->closing ||
      s->root != ptr_->root)
    return caors::unexpected{caors::error{caors::errc::invalid_argument}};
  return inspect_target(*ptr_->task, s->source);
}

link link::start(device_desc desc, bool adapter_only) const noexcept {
  link out;
  if (!ptr_)
    return out;
  out.issue_ = request_issue::closed;
  if (ptr_->closing)
    return out;
  auto* root = ptr_->is_root ? ptr_ : ptr_->root;
  if (!root || root->closing)
    return out;
  out.issue_ = request_issue::none;
  if (!desc.submission_capacity || desc.submission_capacity > timeline::maximum_capacity)
    return out;
  out.immediate_ = caors::errc::out_of_memory;
  auto* item = new (std::nothrow) state;
  if (!item)
    return out;
  // 在交给工作线程前复制来源。只在宿主线程维护依赖计数，直到交付或后端退出。
#if defined(__cpp_exceptions)
  try {
#endif
    for (const auto& ref : desc.required_surfaces) {
      auto* s = ref.link_.ptr_;
      if (!s || !s->is_surface || s->root != root || s->closing) {
        delete item;
        out.immediate_ = caors::errc::invalid_argument;
        return out;
      }
      item->dependencies.push_back(s);
      item->targets.push_back(s->source);
    }
#if defined(__cpp_exceptions)
  } catch (...) {
    delete item;
    return out;
  }
#endif
  if (!adapter_only) {
    item->memory.reset(new (std::nothrow) memory_pool(desc.budget));
    if (!item->memory) {
      delete item;
      return out;
    }
  }
  desc.required_surfaces = {};
  item->task = prepare(desc, adapter_only, ptr_->task, {root->kinds, item->targets}, root->channel);
  if (!item->task) {
    delete item;
    return out;
  }
  static std::atomic<std::uint64_t> last_device{};
  item->diagnostic.device = next_serial(last_device);
  item->root = root;
  item->desc = desc;
  for (auto* s : item->dependencies)
    ++s->probes;
  root->append(item);
  ++item->references;
  return link(item);
}

namespace {
caors::errc validate_texture(native_task& task, device_limits caps, texture_desc image) noexcept {
  if (!valid_texture_shape(image))
    return caors::errc::invalid_argument;
  if (image.width > caps.max_texture_dimension_2d || image.height > caps.max_texture_dimension_2d ||
      image.layers > caps.max_texture_array_layers)
    return caors::errc::unsupported;
  return check_image(task, image);
}
} // namespace

link link::allocate(request_stage kind, const resource_params& params,
                    std::string_view label) const noexcept {
  GRANIT_PROFILE_DETAIL("gpu.resource.request");
  auto desc = params.buffer;
  auto image = params.image;
  auto id = params.parent;
  auto view = params.view;
  auto sampling = params.sampling;
  auto shader = params.shader;
  const bool binding_object =
      kind == request_stage::bind_group_layout || kind == request_stage::bind_group ||
      kind == request_stage::pipeline_layout || kind == request_stage::graphics_pipeline ||
      kind == request_stage::compute_pipeline;
  link out;
  if (!ptr_ || ptr_->closing) {
    out.issue_ = request_issue::closed;
    return out;
  }
  out.issue_ = request_issue::none;
  out.immediate_ = caors::errc::out_of_memory;
  std::unique_ptr<state> op(new (std::nothrow) state);
  if (!op)
    return out;
  std::shared_ptr<resource_record> parent;
  auto code = caors::errc::success;
  op->diagnostic = ptr_->next_operation();
  if (params.use > pipeline_use::warmup) {
    op->failure = {caors::errc::invalid_argument, kind};
    return link(op.release());
  }
  if (params.use == pipeline_use::warmup) {
    // 复用宿主维护的请求队列。取消者在后端结束前继续占位，避免反复取消绕过上限。
    auto remaining = ptr_->desc.warmup_capacity;
    for (auto* current = ptr_->head; current && remaining; current = current->next)
      if (current->warmup && (!current->taken || current->creating))
        --remaining;
    if (!remaining) {
      op->failure = {caors::errc::pending, kind, 0, 0, request_issue::warmup_full};
      return link(op.release());
    }
    op->warmup = true;
  }
  auto enqueue = [&] {
    ++op->references;
    ptr_->append(op.get());
    return link(op.release());
  };
  if (kind == request_stage::shader_module) {
    const auto& ops = target_shader_ops();
    if (shader.format() != ops.format) {
      op->failure = {caors::errc::unsupported, kind, 0, 0, request_issue::wrong_shader_target};
      return link(op.release());
    }
    // 只复用与已验证快照逐字节相同的模块。仍经原设备队列交付独立身份。
    GRANIT_PROFILE_DETAIL("gpu.shader.lookup");
    if (ptr_->pipelines) {
      op->creating = ptr_->pipelines->find_module(shader);
      if (op->creating)
        return enqueue();
    }
    if (!ops.validate(shader)) {
      op->failure = {caors::errc::invalid_argument, kind, 0, 0, request_issue::invalid_shader};
      backend_error{op->diagnostic, backend_failure::invalid_shader}.emit();
      return link(op.release());
    }
  } else if (kind == request_stage::buffer)
    code = validate_buffer(desc, ptr_->enabled);
  else if (kind == request_stage::sampler) {
    if (sampling.min_filter > filter_mode::linear || sampling.mag_filter > filter_mode::linear ||
        sampling.mip_filter > filter_mode::linear ||
        sampling.address_u > address_mode::mirror_repeat ||
        sampling.address_v > address_mode::mirror_repeat ||
        sampling.address_w > address_mode::mirror_repeat ||
        sampling.compare > compare_mode::always || !std::isfinite(sampling.min_lod) ||
        !std::isfinite(sampling.max_lod) || sampling.min_lod < 0 ||
        sampling.max_lod < sampling.min_lod)
      code = caors::errc::invalid_argument;
  } else if (kind == request_stage::texture) {
    code = validate_texture(*ptr_->task, limits(), image);
  } else if (kind == request_stage::texture_view) {
    if (ptr_->table)
      parent = ptr_->table->retain(std::bit_cast<resources::ref>(id));
    if (!parent || parent->kind != request_stage::texture)
      code = caors::errc::invalid_argument;
    else {
      image = parent->image;
      const auto usage = static_cast<std::uint32_t>(image.usage);
      if (!(usage & static_cast<std::uint32_t>(texture_usage::sampled |
                                               texture_usage::render_attachment)) ||
          !normalize_view(image, view))
        code = caors::errc::invalid_argument;
    }
  } else if (!binding_object)
    code = caors::errc::invalid_argument;
  if (code != caors::errc::success) {
    op->failure = {code, kind};
    if (kind == request_stage::buffer && desc.size > ptr_->enabled.max_buffer_size) {
      op->failure.required = desc.size;
      op->failure.available = ptr_->enabled.max_buffer_size;
    }
    return link(op.release());
  }
#if defined(__cpp_exceptions)
  try {
#endif
    if (!ptr_->table)
      ptr_->table = std::make_shared<resources>();
    op->creating = std::make_shared<resource_record>();
#if defined(__cpp_exceptions)
  } catch (...) {
    return out;
  }
#endif
  op->creating->desc = desc;
  auto& record = *op->creating;
  record.kind = kind;
  record.image = image;
  if (kind == request_stage::graphics_pipeline)
    record.image.format = params.color;
  record.view = view;
  record.sampling = sampling;
  record.parent = std::move(parent);
  if (binding_object || kind == request_stage::shader_module) {
#if defined(__cpp_exceptions)
    try {
#endif
      if (kind == request_stage::shader_module) {
        GRANIT_PROFILE_DETAIL("gpu.shader.copy");
        auto source = target_shader_ops().copy(shader);
        if (source.failed())
          return out;
        record.source = std::make_unique<module_source>(std::move(source).value());
        if (!ptr_->pipelines)
          ptr_->pipelines = std::make_unique<pipeline_cache>();
        if (!ptr_->pipelines->reuse_or_track(record.source->hash, op->creating))
          record.native.reset(create_shader(*ptr_->task, record.source->view()));
        ptr_->pipelines->remember_module(op->creating);
      } else
        code = prepare_bindings(*ptr_->task, *ptr_->table, ptr_->pipelines, params, op->creating);
#if defined(__cpp_exceptions)
    } catch (...) {
      return out;
    }
#endif
    if (code != caors::errc::success) {
      op->creating.reset();
      op->failure = {code, kind};
      return link(op.release());
    }
  } else if (kind == request_stage::buffer)
    record.native.reset(create_buffer(*ptr_->task, desc, ptr_->memory->resources));
  else if (kind == request_stage::texture)
    record.native.reset(create_texture(*ptr_->task, image, ptr_->memory->resources));
  else if (kind == request_stage::sampler)
    record.native.reset(create_sampler(*ptr_->task, sampling));
  else if (kind == request_stage::texture_view)
    record.native.reset(create_view(*ptr_->task, *record.parent->native, view));
  if (!op->creating->native)
    return out;
  // 缓存命中可能替换 creating。仅首次创建持有名称，避免别名覆盖或异步借用。
#if GRANIT_ENABLE_GPU_DEBUG_LABELS || GRANIT_ENABLE_GPU_PROFILING
  if (!op->creating->name_assigned) {
    op->creating->name_assigned = true;
    if (valid_label(label)) {
      auto& name = op->creating->debug_name;
      name.reset(new (std::nothrow) std::array<char, 256>{});
      if (name)
        std::copy(label.begin(), label.end(), name->begin());
    }
  }
#else
  (void)label;
#endif
  return enqueue();
}
resource_id link::identity() const noexcept {
  return ptr_ && !ptr_->owned.empty() ? std::bit_cast<resource_id>(ptr_->owned.ref())
                                      : resource_id{};
}
namespace {
retained lookup(const state* device, resource_id ref, request_stage kind) noexcept {
  if (!device || device->closing || !device->table)
    return {};
  auto item = device->table->retain(std::bit_cast<resources::ref>(ref));
  if (!item || item->kind != kind ||
      (item->chain && (item->expired.load() || !item->chain->current())))
    return {};
  return item;
}
}
caors::errc link::retain_sample(resource_id ref, request_stage kind, sampling_layout sampling,
                                link& out) const noexcept {
  auto record = lookup(ptr_, ref, kind);
  if (!record || !valid_sample(*record, kind, sampling))
    return caors::errc::invalid_argument;
  auto held = std::unique_ptr<state>(new (std::nothrow) state);
  if (!held)
    return caors::errc::out_of_memory;
  // 与首次发布共享底层记录，但独立分配槽位，绝不延长传入 Ref 的有效期。
#if defined(__cpp_exceptions)
  try {
#endif
    held->owned = resource_owner<resource_record>::create(ptr_->table, std::move(record));
#if defined(__cpp_exceptions)
  } catch (...) {
    return caors::errc::out_of_memory;
  }
#endif
  if (held->owned.empty())
    return caors::errc::out_of_memory;
  out = link(held.release());
  return caors::errc::success;
}
bool link::contains(resource_id ref, request_stage kind) const noexcept {
  return lookup(ptr_, ref, kind) != nullptr;
}
bool link::buffer_idle(buffer_ref ref) const noexcept {
  auto buffer = lookup(ptr_, ref.id_, request_stage::buffer);
  return buffer && buffer.use_count() == 2;
}
bool link::texture_idle(texture_ref ref) const noexcept {
  auto image = lookup(ptr_, ref.id_, request_stage::texture);
  // 视图及命令都会保活父纹理。仅表项和本次查询持有时才允许重新写入。
  return image && image.use_count() == 2;
}
bool link::group_idle(bind_group_ref ref) const noexcept {
  auto group = lookup(ptr_, ref.id_, request_stage::bind_group);
  // 仅表项和本次查询持有。录制中的命令、未提交命令及在途提交都会额外保活绑定组。
  return group && group.use_count() == 2;
}
link link::map(resource_id id, map_access access, std::uint64_t offset,
               std::uint64_t size) const noexcept {
  using caors::errc;
  link out;
  out.immediate_ = errc::out_of_memory;
  auto child = std::unique_ptr<state>(new (std::nothrow) state);
  if (!child)
    return out;
  auto reject = [&](errc code) {
    child->failure = {code, request_stage::mapping};
    child->mapping.reset();
    return link(child.release());
  };
  if (!ptr_ || ptr_->closing)
    return reject(errc::cancelled);
  if (!ptr_->table || !size || offset % 8 || size % 4 || size > SIZE_MAX ||
      offset > SIZE_MAX - size || (access != map_access::read && access != map_access::write))
    return reject(errc::invalid_argument);
  child->mapping.reset(new (std::nothrow) mapping_state);
  if (!child->mapping)
    return out;
  auto& m = *child->mapping;
  auto ref = std::bit_cast<resources::ref>(id);
  auto reason = errc::invalid_argument;
  // 表锁保护从检查录制保活到设置独占标记的整个过程。
  bool locked = ptr_->table->retain_pair(ref, ref, [&](const retained& obj, const retained&) {
    if (obj->kind != request_stage::buffer || offset > obj->desc.size ||
        size > obj->desc.size - offset)
      return false;
    if (obj->native->direct != access) {
      reason = errc::unsupported;
      return false;
    }
    if (obj.use_count() != 1 || obj->mapping) {
      reason = errc::pending;
      return false;
    }
    obj->mapping = true;
    m.buffer = obj;
    return true;
  });
  if (!locked)
    return reject(reason);
  m.offset = offset;
  m.size = size;
#if defined(__cpp_exceptions)
  try {
#endif
    if (!m.prepare())
      return reject(errc::invalid_argument);
#if defined(__cpp_exceptions)
  } catch (...) {
    return reject(errc::out_of_memory);
  }
#endif
  child->parent_device = ptr_;
  ptr_->append(child.get());
  ++child->references;
  return link(child.release());
}
std::span<std::byte> link::mapped(map_access access) const noexcept {
  if (!ptr_ || ptr_->closing || !ptr_->mapping)
    return {};
  auto& m = *ptr_->mapping;
  if (!m.data || m.buffer->native->direct != access)
    return {};
  return {m.data + m.offset, static_cast<std::size_t>(m.size)};
}
caors::errc link::unmap(bool commit) noexcept {
  using caors::errc;
  if (!ptr_ || !ptr_->mapping || !ptr_->mapping->data)
    return errc::invalid_argument;
  auto& m = *ptr_->mapping;
  auto& buffer = *m.buffer;
  bool write = buffer.native->direct == map_access::write;
  bool publish = commit && write && !ptr_->closing;
  auto result = buffer.native->end_map(publish);
  m.data = nullptr;
  if (write)
    buffer.scheduled.swap(publish && result == errc::success ? m.committed : m.discarded);
  if (buffer.native->lost) {
    ptr_->parent_device->report(close_fault::device_lost);
    ptr_->parent_device->stop();
  }
  buffer.mapping = false;
  m.buffer.reset();
  if (commit && result == errc::success && !publish)
    result = ptr_->closing ? errc::cancelled : errc::invalid_argument;
  ptr_->stop();
  return result;
}
caors::result<buffer_desc> link::describe_buffer(resource_id ref) const noexcept {
  if (!ptr_ || ptr_->closing || !ptr_->table)
    return caors::unexpected{caors::error{caors::errc::cancelled}};
  auto obj = ptr_->table->retain(std::bit_cast<resources::ref>(ref));
  if (!obj || obj->kind != request_stage::buffer)
    return caors::unexpected{caors::error{caors::errc::invalid_argument}};
  return obj->desc;
}
caors::result<texture_desc> link::describe_texture(resource_id ref) const noexcept {
  if (!ptr_ || ptr_->closing || !ptr_->table)
    return caors::unexpected{caors::error{caors::errc::cancelled}};
  auto obj = ptr_->table->retain(std::bit_cast<resources::ref>(ref));
  if (!obj || obj->kind != request_stage::texture ||
      (obj->chain && (obj->expired.load() || !obj->chain->current())))
    return caors::unexpected{caors::error{caors::errc::invalid_argument}};
  return obj->image;
}
caors::result<buffer_access> link::access(resource_id ref) const noexcept {
  if (!ptr_ || ptr_->closing)
    return caors::unexpected{caors::error{caors::errc::cancelled}};
  if (ptr_->table) {
    auto obj = ptr_->table->retain(std::bit_cast<resources::ref>(ref));
    if (obj && obj->kind == request_stage::buffer) {
      auto usage = obj->desc.usage;
      return buffer_access{obj->native->direct, (usage | buffer_usage::copy_src) == usage,
                           (usage | buffer_usage::copy_dst) == usage};
    }
  }
  return caors::unexpected{caors::error{caors::errc::invalid_argument}};
}
caors::result<memory_limits> link::budget() const noexcept {
  if (!ptr_ || !ptr_->memory)
    return caors::unexpected{caors::error{caors::errc::cancelled}};
  return ptr_->memory->limits;
}
caors::result<memory_stats> link::usage() const noexcept {
  if (!ptr_ || !ptr_->memory)
    return caors::unexpected{caors::error{caors::errc::cancelled}};
  return ptr_->memory->snapshot();
}
void link::release_resource() noexcept {
  if (ptr_)
    ptr_->owned.reset();
}

bool link::pending_wakeup() const noexcept {
  return ptr_ && ptr_->channel && ptr_->channel->pending != 0;
}

void link::poll() noexcept {
  GRANIT_PROFILE_DETAIL("gpu.poll");
  if (!ptr_ || !ptr_->is_root)
    return;
  auto& root = *ptr_;
  // 轮转处理，单次不重复访问同一记录，避免等待中的操作独占宿主。
  const auto* last = root.tail;
  for (unsigned i = 0; root.head && i < 32; ++i) {
    auto* item = root.head;
    const bool end = item == last;
    root.head = item->next;
    if (!root.head)
      root.tail = nullptr;
    item->next = nullptr;
    const bool done = step(*item);
    // 仅唤醒本轮实际推进过的设备，避免根队列轮转时提前重试。
    {
      GRANIT_PROFILE_DETAIL("gpu.poll.notify");
      notification::send(item->progress);
      item->notify();
    }
    if (done)
      drop(item);
    else
      root.append(item);
    if (end)
      break;
  }
  root.drained = root.closing && !root.head;
}
void link::stop() noexcept {
  if (ptr_)
    ptr_->stop();
}
void link::cancel() noexcept {
  if (ptr_ && !ptr_->taken)
    ptr_->stop();
}

void link::watch_point(completion_point point, notification& node, bool attach) const noexcept {
  // 设备线程串行检查和登记。恢复或取消时槽位可能已退休并被复用。
  if (!ptr_ || !ptr_->line)
    return;
  for (auto& entry : ptr_->line->entries)
    if (entry.result && entry.result->point() == point) {
      node.watch(entry.points, attach);
      return;
    }
}
void link::watch_progress(notification& node, bool attach) const noexcept {
  node.watch(ptr_->progress, attach);
}
void link::subscribe(notification* waiter) noexcept {
  // 设备线程在 try_take 返回等待后立即登记，独占请求只有一位消费者。
  ptr_->waiter = waiter;
}

bool link::take(link& output, request_error& error) noexcept {
  if (!ptr_ || ptr_->taken) {
    error = {ptr_ ? caors::errc::invalid_argument
                  : std::exchange(immediate_, caors::errc::invalid_argument),
             request_stage::delivery, 0, 0,
             ptr_ ? request_issue::already_taken
                  : std::exchange(issue_, request_issue::already_taken)};
    return true;
  }
  if (ptr_->cancelled_target() || (ptr_->mapping && ptr_->mapping->buffer.use_count() == 1))
    ptr_->stop();
  if (!ptr_->ready && ptr_->failure.reason.ok())
    return false;
  ptr_->taken = true;
  error = ptr_->failure;
  if (error.reason.ok()) {
    ptr_->release_targets();
    output = std::move(*this);
    issue_ = request_issue::already_taken;
  }
  return true;
}
caors::result<void> link::import_cache(std::span<const std::byte> bytes) const noexcept {
  if (!ptr_ || ptr_->closing || !ptr_->task)
    return caors::unexpected{caors::error{caors::errc::cancelled}};
  auto code = import_driver_cache(*ptr_->task, bytes);
  if (code != caors::errc::success)
    return caors::unexpected{caors::error{code}};
  return {};
}
caors::result<caors::byte_buffer> link::export_cache() const noexcept {
  if (!ptr_ || ptr_->closing || !ptr_->task)
    return caors::unexpected{caors::error{caors::errc::cancelled}};
  return export_driver_cache(*ptr_->task);
}
caors::result<texture_format_caps> link::query_format(texture_format format) const noexcept {
  if (ptr_ && ptr_->lost)
    return caors::unexpected{caors::error{ptr_->fault}};
  if (!ptr_ || ptr_->closing || !ptr_->task || !ptr_->ready)
    return caors::unexpected{caors::error{caors::errc::cancelled}};
  if (!is_color_format(format) && !is_depth_format(format))
    return caors::unexpected{caors::error{caors::errc::invalid_argument}};
  return format_caps(*ptr_->task, format);
}
caors::result<void> link::check_texture(texture_desc image) const noexcept {
  if (ptr_ && ptr_->lost)
    return caors::unexpected{caors::error{ptr_->fault}};
  if (!ptr_ || ptr_->closing || !ptr_->task || !ptr_->ready)
    return caors::unexpected{caors::error{caors::errc::cancelled}};
  if (auto code = validate_texture(*ptr_->task, limits(), image); code != caors::errc::success)
    return caors::unexpected{caors::error{code}};
  return {};
}
gpu::pipeline_limits link::pipeline_caps() const noexcept {
  if (!ptr_ || ptr_->closing || !ptr_->task || !ptr_->ready)
    return {};
  return query_binding_limits(*ptr_->task).pipeline;
}
caors::result<void>
link::check_shader_bindings(std::span<const reflected_entry> entries) const noexcept {
  if (!ptr_ || ptr_->closing || !ptr_->task || !ptr_->ready)
    return caors::unexpected{caors::error{caors::errc::cancelled}};
  auto code = detail::check_shader_bindings(query_binding_limits(*ptr_->task), entries);
  if (code != caors::errc::success)
    return caors::unexpected{caors::error{code}};
  return {};
}
gpu::binding_limits link::binding_caps() const noexcept {
  if (!ptr_ || ptr_->closing || !ptr_->task || !ptr_->ready)
    return {};
  const auto caps = query_binding_limits(*ptr_->task);
  return {caps.groups,   caps.bindings, caps.alignment[0], caps.alignment[1],
          caps.range[0], caps.range[1], caps.dynamic[0],   caps.dynamic[1]};
}
profile_capabilities link::profile_caps() const noexcept {
#if GRANIT_ENABLE_GPU_PROFILING
  if (ptr_ && !ptr_->closing && ptr_->task && ptr_->desc.request_timestamps)
    return timestamp_caps(*ptr_->task);
  return {true};
#else
  return {};
#endif
}
caors::result<capture_id> link::start_profile(profile_options options) const noexcept {
  auto caps = profile_caps();
  if (!caps.render && !caps.compute && !caps.encoder_scope)
    return caors::unexpected{caors::error{caors::errc::unsupported}};
  if (!ptr_->profiling)
    ptr_->profiling.reset(new (std::nothrow) profile_state);
  if (!ptr_->profiling)
    return caors::unexpected{caors::error{caors::errc::out_of_memory}};
  auto& p = *ptr_->profiling;
  std::lock_guard lock(p.mutex);
  static std::atomic<std::uint64_t> last{};
  if (!p.id.domain)
    p.id.domain = next_serial(last);
  if (p.stats.capturing || !p.id.domain || p.id.generation == UINT64_MAX ||
      !(options.passes || options.custom || options.executions))
    return caors::unexpected{caors::error{caors::errc::invalid_argument}};
  if (!p.ready)
    p.ready.reset(new (std::nothrow) profile_sample[p.ready_limit]);
  if (!p.ready)
    return caors::unexpected{caors::error{caors::errc::out_of_memory}};
  ++p.id.generation;
  p.options = options;
  p.stats.capturing = true;
  p.enabled.store(true);
  return p.id;
}
bool link::stop_profile(capture_id id) const noexcept {
  if (!ptr_ || !ptr_->profiling)
    return false;
  auto& p = *ptr_->profiling;
  std::lock_guard lock(p.mutex);
  if (!p.stats.capturing || p.id != id)
    return false;
  p.stats.capturing = false;
  p.enabled.store(false);
  return true;
}
profile_statistics link::stats() const noexcept {
  if (!ptr_ || !ptr_->profiling)
    return {};
  std::lock_guard lock(ptr_->profiling->mutex);
  return ptr_->profiling->stats;
}
profile_batch link::collect(std::span<profile_sample> out) const noexcept {
  return ptr_ && ptr_->profiling ? ptr_->profiling->collect(out) : profile_batch{};
}
device_limits link::limits() const noexcept { return ptr_ ? ptr_->enabled : device_limits{}; }
caors::errc link::error() const noexcept { return ptr_ ? ptr_->fault : immediate_; }
close_progress link::status() const noexcept {
  if (!ptr_)
    return {false, error(), close_blocker::none};
  auto* item = ptr_->is_root ? ptr_->head : ptr_;
  auto blocker = close_blocker::none;
  if (ptr_->closing && item && !ptr_->drained) {
    blocker = item->blocker == close_blocker::none ? close_blocker::cleanup : item->blocker;
  }
  return {ptr_->drained, ptr_->fault, blocker, ptr_->first, ptr_->lost};
}
caors::errc link::check(const link& owner, queue_operation op) const noexcept {
  if (!ptr_ || ptr_ != owner.ptr_ || ptr_->closing)
    return caors::errc::invalid_argument;
  switch (op) {
  case queue_operation::graphics:
  case queue_operation::compute:
  case queue_operation::transfer:
    return caors::errc::success;
  }
  return caors::errc::unsupported;
}
} // namespace granit::gpu::detail

namespace granit::gpu::detail {
namespace {
caors::errc start_recording(state* owner, recording*& out) noexcept {
  using caors::errc;
  if (!owner || owner->closing)
    return errc::cancelled;
#if defined(__cpp_exceptions)
  try {
#endif
    if (!owner->table)
      owner->table = std::make_shared<resources>();
    owner->recordings.push_back(std::make_unique<recording>());
#if defined(__cpp_exceptions)
  } catch (...) {
    return errc::out_of_memory;
  }
#endif
  auto& op = *owner->recordings.back();
  op.table = owner->table.get();
  auto impl = begin_commands(*owner->task);
  if (!impl) {
    owner->recordings.pop_back();
    return errc::backend_failure;
  }
#if GRANIT_ENABLE_GPU_PROFILING
  if (!owner->profiling)
    owner->profiling.reset(new (std::nothrow) profile_state);
  impl->samples.owner = owner->profiling.get();
#endif
  impl->memory = owner->memory.get();
  op.work.emplace(std::move(impl));
  out = &op;
  return errc::success;
}
}

caors::result<inspection> link::inspect(resource_id id, request_stage kind,
                                        std::span<resource_info> output) const noexcept {
  auto object = lookup(ptr_, id, kind);
  if (!object)
    return caors::unexpected{caors::error{caors::errc::invalid_argument}};
  inspection_writer writer{output};
  writer.append(object);
  return writer.finish();
}

caors::result<inspection> link::inspect_submission(completion_point point,
                                                   std::span<resource_info> output) const noexcept {
  if (!ptr_ || !ptr_->line || ptr_->line->domain != point.domain_ || !point.serial_ ||
      point.serial_ > ptr_->line->issued)
    return caors::unexpected{caors::error{caors::errc::invalid_argument}};
  for (const auto& slot : ptr_->line->entries) {
    if (slot.work && slot.result && slot.result->point() == point) {
      if (auto* work = (*slot.work)->recorded())
        return inspection_writer{output}.commands(*work);
      break;
    }
  }
  return inspection{};
}

caors::errc link::begin_recording(recording*& out) const noexcept {
  return start_recording(ptr_, out);
}

link link::create_frames(frame_context_desc desc) const noexcept {
  link out;
  if (!ptr_ || ptr_->closing) {
    out.immediate_ = caors::errc::cancelled;
    return out;
  }
  if (!desc.slots)
    return out;
  out.immediate_ = caors::errc::out_of_memory;
  auto item = std::unique_ptr<state>(new (std::nothrow) state);
  if (!item)
    return out;
  item->frames.reset(new (std::nothrow) frame_pool);
  if (!item->frames)
    return out;
  item->frames->limit = desc.slots;
  item->parent_device = ptr_;
  item->taken = true;
  item->blocker = close_blocker::cleanup;
  ptr_->append(item.get());
  ++item->references;
  return link(item.release());
}

frame_error link::begin_frame(frame_key& key) const noexcept {
  using caors::errc;
  if (ptr_ && (ptr_->lost || (ptr_->parent_device && ptr_->parent_device->lost)))
    return {frame_issue::device_lost, errc::backend_failure};
  if (!ptr_ || ptr_->closing || !ptr_->frames)
    return {frame_issue::closed, errc::cancelled};
  auto& pool = *ptr_->frames;
  // 引用只在宿主线程增减。录制器归还由 poll 收集，工作线程只发布归还标志。
  std::uint32_t index{};
  for (const auto& slot : pool.slots) {
    if (!slot->open && slot.use_count() == 1)
      break;
    ++index;
  }
  if (index == pool.limit)
    return {frame_issue::busy, errc::pending};
  if (index == pool.slots.size()) {
#if defined(__cpp_exceptions)
    try {
#endif
      pool.slots.push_back(std::make_shared<frame_slot>());
#if defined(__cpp_exceptions)
    } catch (...) {
      return {frame_issue::failed, errc::out_of_memory};
    }
#endif
  }
  auto& slot = *pool.slots[index];
  if (slot.incarnation == UINT64_MAX)
    return {frame_issue::failed, errc::backend_failure};
  slot.open = true;
  key = {index, ++slot.incarnation};
  return {};
}

caors::errc link::frame_recording(frame_key key, recording*& out) const noexcept {
  if (!ptr_ || ptr_->closing || !ptr_->frames || !ptr_->frames->live(key))
    return caors::errc::cancelled;
  auto code = start_recording(ptr_->parent_device, out);
  if (code == caors::errc::success)
    out->commands().frame = ptr_->frames->slots[key.index];
  return code;
}
void link::end_frame(frame_key key) noexcept {
  if (ptr_ && ptr_->frames && ptr_->frames->live(key))
    ptr_->frames->slots[key.index]->open = false;
}
bool link::owns(const recording* op) const noexcept {
  return op && ptr_ && ptr_->table.get() == op->table;
}
receipt timeline::submit(const queue& target, batch& command) noexcept {
  auto* node = target.link_.ptr_;
  if (!node || node->closing || !command || !*command)
    return {{admission::rejected, false}, {}, submit_issue::closed};
  if (presentation_busy(*node->task))
    return {{admission::rejected, false}, {}, submit_issue::capacity};
  if (!node->line) {
    node->line.reset(new (std::nothrow) timeline);
    if (!node->line)
      return {{admission::rejected, false}, {}, submit_issue::allocation_failed};
    static std::atomic<std::uint64_t> last_domain{};
    node->line->domain = next_serial(last_domain);
    node->line->capacity = node->desc.submission_capacity;
  }
  const auto operation = node->next_operation();
  auto receipt = node->line->admit(*node->task, command, operation);
  if (receipt.decision.status == admission::indeterminate) {
    node->report(receipt.decision.device_lost ? close_fault::device_lost
                                              : close_fault::admission_unknown);
    node->stop();
    node->blocker = close_blocker::safety;
    backend_error{operation, receipt.decision.device_lost ? backend_failure::submission_lost
                                                          : backend_failure::admission_unknown}
        .emit();
  } else if (receipt.issue == submit_issue::backend_failure) {
    backend_error{operation, backend_failure::rejected}.emit();
  }
  return receipt;
}
caors::result<wait_status> link::wait_for(std::uint64_t domain, std::uint64_t serial,
                                          std::chrono::nanoseconds budget) const noexcept {
  bool done{};
  auto code = reached(domain, serial, done);
  if (budget.count() < 0 || code == caors::errc::invalid_argument)
    return caors::unexpected{caors::error{caors::errc::invalid_argument}};
  if (done)
    return wait_status::completed;
  auto& line = *ptr_->line;
  if (ptr_->lost || line.lost)
    return wait_status::device_lost;
  if (code != caors::errc::success)
    return caors::unexpected{caors::error{code}};
  if (!budget.count())
    return wait_status::timeout;
  // 目标单项可能已经退休而前缀仍有缺口。只等待不晚于目标的最后一项。
  timeline::slot* selected = nullptr;
  std::uint64_t latest{};
  for (auto& entry : line.entries) {
    if (!entry.work || entry.retired || !entry.result || entry.result->status())
      continue;
    auto n = entry.result->point().serial_;
    if (n <= serial && n > latest) {
      selected = &entry;
      latest = n;
    }
  }
  if (!selected ||
      !(*selected->work)
           ->timed_inspect(static_cast<std::uint64_t>(budget.count()), selected->current))
    return caors::unexpected{caors::error{caors::errc::unsupported}};
  // 整轮证据一起结算，保留前序失败和同轮设备丢失。
  line.poll(false, selected->work->get());
  if (line.lost)
    ptr_->report(close_fault::device_lost);
  if (line.gap)
    ptr_->report(close_fault::completion_failed);
  if (line.lost || line.gap)
    ptr_->stop();
  notification::send(ptr_->progress);
  if (line.lost)
    return wait_status::device_lost;
  code = reached(domain, serial, done);
  if (code != caors::errc::success)
    return caors::unexpected{caors::error{code}};
  return done ? wait_status::completed : wait_status::timeout;
}
caors::errc link::reached(std::uint64_t domain, std::uint64_t serial, bool& done) const noexcept {
  if (!ptr_ || !ptr_->line || ptr_->line->domain != domain || !serial ||
      serial > ptr_->line->issued)
    return caors::errc::invalid_argument;
  auto& line = *ptr_->line;
  if (line.gap && serial >= line.gap)
    return caors::errc::backend_failure;
  done = serial <= line.prefix;
  return caors::errc::success;
}
} // namespace granit::gpu::detail

namespace granit::gpu {
caors::result<inspection> command_buffer::inspect(std::span<resource_info> output) const noexcept {
  if (!ptr_ || !ptr_->work)
    return caors::unexpected{caors::error{caors::errc::invalid_argument}};
  return detail::inspection_writer{output}.commands(ptr_->commands());
}
} // namespace granit::gpu
