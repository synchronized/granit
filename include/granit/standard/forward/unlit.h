// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include <granit/rendering/pipeline.h>

namespace granit::rendering {
/** 标准无光照特性。副本共享冻结的材质与管线，不保留视图。 */
class unlit {
  friend class unlit_request;
  material surface_;
  std::shared_ptr<gpu::graphics_pipeline> pipeline_;
  gpu::texture_format format_;
  key<render_graph::version> output_;
  unlit(material, gpu::graphics_pipeline, gpu::texture_format);

public:
  /** 消费者须通过此键取出逻辑版本并声明读取或保留。 */
  [[nodiscard]] key<render_graph::version> output() const noexcept { return output_; }
  [[nodiscard]] readiness prepare(const feature_input&) const noexcept;
  [[nodiscard]] bool build(const feature_input&, blackboard&, render_graph::builder&) const;
};
/** 在设备线程异步创建。释放请求即放弃结果，已接纳的工作照常排空。 */
class unlit_request {
  material surface_;
  draw_pipeline_request request_;
  gpu::texture_format format_;
  unlit_request(material, draw_pipeline_request, gpu::texture_format);

public:
  /** 使用材质持有的完整程序。顶点入口须按顶点编号生成三角形，无资源和顶点流。 */
  [[nodiscard]] static material_result<unlit_request> begin(const gpu::device&, material,
                                                            gpu::texture_format);
  /** 独立阶段库要求标准颜色材质与无资源的程序化顶点入口。 */
  [[nodiscard]] static material_result<unlit_request>
  begin(const gpu::device&, material, gpu::shader_library, std::string_view vertex,
        std::string_view entry, gpu::texture_format);
  /** 空表示等待，终态只能取一次。 */
  [[nodiscard]] std::optional<material_result<unlit>> try_take(const gpu::device&);
};
} // namespace granit::rendering
