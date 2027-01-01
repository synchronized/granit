// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include <caors/containers/unordered_map.h>
#include <caors/containers/vector.h>
#include <granit/render_graph/graph.h>
#include <granit/rendering/view.h>

namespace granit::rendering {
/** 副本指向同一个键。不同构造产生独立身份。 */
template <class T> class key {
  friend class blackboard;
  std::shared_ptr<const void> token_ = std::make_shared<int>();

public:
  friend bool operator==(const key&, const key&) noexcept = default;
};
/** 仅在单次构建内有效。键与值均由表保活，借用至构建结束。 */
class blackboard {
  caors::unordered_map<std::shared_ptr<const void>, std::shared_ptr<const void>> values_;

public:
  blackboard() = default;
  blackboard(const blackboard&) = delete;
  blackboard& operator=(const blackboard&) = delete;
  template <class T> [[nodiscard]] bool put(const key<T>& k, T value) {
    if (!k.token_ || values_.contains(k.token_))
      return false;
    return values_.emplace(k.token_, std::make_shared<const T>(std::move(value))).second;
  }
  template <class T> [[nodiscard]] const T* get(const key<T>& k) const noexcept {
    auto it = values_.find(k.token_);
    return it == values_.end() ? nullptr : static_cast<const T*>(it->second.get());
  }
};
/** 序号从一开始。相机与投影身份由宿主维护，离屏任务允许没有场景。 */
struct frame {
  std::uint64_t serial{}, camera{}, projection{};
  std::uint32_t width{}, height{};
  gpu::texture_format format{};
  bool cut{};
  const view* scene_view{}; ///< 可选借用至构建返回。须已成功更新且尺寸与本帧一致。
};
struct feature_input {
  const gpu::device& device;
  const frame& current;
  const blackboard& inputs;
  std::optional<gpu::texture_ref> history;
  std::size_t feature_index{}; ///< 当前特性在配方中的序号，用于区分同类 Pass。
};
enum class readiness { ready, pending, unavailable, missing_input };
enum class requirement { required, optional };
struct skipped_feature {
  std::size_t index;
  readiness reason;
};
enum class pipeline_issue {
  device,
  invalid_frame,
  initialization,
  required_feature,
  build,
  graph,
  allocation,
  callback
};
struct pipeline_error {
  pipeline_issue code;
  std::size_t index = SIZE_MAX;
  readiness reason = readiness::ready;
  std::optional<render_graph::issue> graph_error = {};
};
template <class T> using pipeline_result = caors::result<T, pipeline_error>;
class pipeline;
/** 构建成功后可独立执行。使用历史时保留本对象至提交，发布历史时保留至发布结束。 */
class built_frame {
  friend class pipeline;
  std::shared_ptr<const void> token_;
  gpu::texture previous_;
  built_frame(gpu::texture previous, std::shared_ptr<const void> token,
              render_graph::compiled_plan p, caors::vector<skipped_feature> s)
      : token_(std::move(token)), previous_(std::move(previous)), plan(std::move(p)),
        skipped(std::move(s)) {}

public:
  render_graph::compiled_plan plan;
  caors::vector<skipped_feature> skipped;
};
namespace detail {
using feature = caors::unique_function<std::optional<readiness>(const feature_input&, blackboard&,
                                                                render_graph::builder&)>;
}
/** 绑定单个设备、单个视图。只能在控制线程串行使用。 */
class pipeline {
  friend class pipeline_definition;
  gpu::queue queue_;
  caors::vector<std::pair<requirement, detail::feature>> features_;
  frame last_{};
  std::shared_ptr<const void> token_;
  gpu::texture history_;
  explicit pipeline(gpu::queue q) : queue_(std::move(q)) {}

public:
  /** 仅成功构建消耗序号。失败丢弃本次图，不回滚特性自己的准备状态。 */
  [[nodiscard]] pipeline_result<built_frame> build(const gpu::device&, const frame&);
  /** 宿主保证提交完整写入该纹理。拒绝未完成或迟到结果，失败保留传入所有权。 */
  [[nodiscard]] bool publish_history(const gpu::device&, const built_frame&, const gpu::submission&,
                                     gpu::texture&&) noexcept;
};
/** 保存配置和工厂。每次实例化按登记顺序初始化独立状态。 */
class pipeline_definition {
  using factory = caors::unique_function<detail::feature(const gpu::device&)>;
  caors::vector<std::pair<requirement, factory>> factories_;

public:
  /** 工厂返回拥有状态的对象。prepare 只读输入，build 返回成功标志，析构时释放状态。 */
  template <class F> void add(requirement mode, F create) {
    factories_.emplace_back(
        mode, factory([fn = std::move(create)](const gpu::device& d) {
          return detail::feature(
              [state = std::invoke(fn, d)](
                  const feature_input& input, blackboard& out,
                  render_graph::builder& graph) mutable -> std::optional<readiness> {
                auto status = state.prepare(input);
                if (status != readiness::ready)
                  return status;
                if (!state.build(input, out, graph))
                  return {};
                return readiness::ready;
              });
        }));
  }
  /** 追加必需的纹理回读特性，复制通道名和键。每批限一次，结果随提交回执交付。 */
  void add_texture_readback(std::string_view name, key<render_graph::version> input,
                            std::uint32_t mip = 0, std::uint32_t layer = 0);
  [[nodiscard]] pipeline_result<pipeline> instantiate(const gpu::device&);
};
} // namespace granit::rendering
