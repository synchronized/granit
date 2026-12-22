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

/** 宿主线程私有的 Program 缓存。按最近使用顺序保留完整、已验证的制品。
 * 不保活会话或读取器，不写磁盘。容量为零时始终编译。 */
class program_cache {
  struct entry {
    caors::sha256_digest plan;
    std::weak_ptr<const source_snapshot> creator;
    validation_tools tools;
    caors::vector<caors::string> missing;
    std::shared_ptr<const program_artifact> artifact;
  };
  caors::list<entry> entries_;
  std::size_t capacity_;
  std::thread::id thread_ = std::this_thread::get_id();
  bool active_{};

public:
  explicit program_cache(std::size_t capacity) : capacity_(capacity) {}
  program_cache(const program_cache&) = delete;
  program_cache& operator=(const program_cache&) = delete;
  /** 仅限创建线程，不可重入。必须传入本会话的计划。命中前复核依赖及缺失路径。
   * 跨会话复用需相同工具链摘要与验证器路径。错误不返回旧制品，也不改变淘汰顺序。 */
  [[nodiscard]] build_result<program_build_result> compile(build_session& session,
                                                           const program_plan& plan);
};
} // namespace granit::shader_tools
