// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include <caors/containers/list.h>
#include <caors/containers/string.h>
#include <caors/containers/vector.h>
#include <granit/shader_tools/artifact.h>

namespace granit::shader_tools {
/** 自持有的成功制品。淘汰、关闭会话或销毁缓存均不影响已返回的快照。 */
struct program_build_result {
  std::shared_ptr<const program_artifact> artifact;
  bool reused;
};

/** 每个轴从候选值中选一项，最后一个轴变化最快。无轴表示一次显式请求。 */
struct batch_request {
  program_request base;
  std::span<const std::span<const feature_input>> axes{};
};
enum class batch_action { build, skip, stop };
enum class batch_status { compiled, cached, duplicate, skipped, failed, cancelled };
struct batch_item {
  std::size_t request{}, ordinal{};
  batch_status status{batch_status::cancelled};
  std::shared_ptr<const program_artifact> artifact{};
  std::optional<build_error> error{};
};
struct batch_options {
  std::size_t limit{1024};
  /** 在每个有效计划编译前调用，不得重入或修改输入。stop 保留已完成项。 */
  std::function<batch_action(const program_plan&)> select{};
};

/** 宿主线程私有的 Program 缓存。按最近使用顺序保留完整、已验证的制品。
 * 不保活会话或读取器，不写磁盘。容量为零时始终编译。 */
class program_cache {
  struct entry {
    caors::sha256_digest plan;
    std::weak_ptr<const source_snapshot> creator;
    validation_tools tools;
    caors::sha256_digest request;
    std::shared_ptr<const program_artifact> artifact;
  };
  caors::list<entry> entries_;
  std::size_t capacity_;
  std::thread::id thread_ = std::this_thread::get_id();
  bool active_{};
  build_result<program_build_result> compile_one(build_session&, const program_plan&);

public:
  explicit program_cache(std::size_t capacity) : capacity_(capacity) {}
  program_cache(const program_cache&) = delete;
  program_cache& operator=(const program_cache&) = delete;
  /** 仅限创建线程，不可重入。必须传入本会话的计划。命中前复核依赖及缺失路径。
   * 跨会话复用需相同工具链摘要与验证器路径。错误不返回旧制品，也不改变淘汰顺序。 */
  [[nodiscard]] build_result<program_build_result> compile(build_session& session,
                                                           const program_plan& plan);
  /** 按请求和展开顺序返回结果。总量超过上限时整批拒绝，单项失败不影响后续项。
   * 同批完整计划重复时共享首个结果，即使跨批缓存容量为零。 */
  [[nodiscard]] build_result<caors::vector<batch_item>>
  compile_batch(build_session& session, const shader_definition& shader,
                std::span<const batch_request> requests, const batch_options& options = {});
};
} // namespace granit::shader_tools
