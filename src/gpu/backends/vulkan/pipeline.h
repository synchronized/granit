// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once

#include "../../../shared/cpu_profile.h"
#include "pipeline/bindings.h"
#include "resources.h"

namespace granit::gpu::detail {

struct binding_allocation final : native_resource {
  native_task& task;
  VkDescriptorSetLayout layout{};
  VkPipelineLayout pipeline{};
  VkDescriptorPool pool{};
  VkDescriptorSet set{};
  explicit binding_allocation(native_task& t) : task(t) {}
  ~binding_allocation() override {
    GRANIT_PROFILE_DETAIL("gpu.vk.destroy_binding");
    auto& f = task.functions;
    if (pool)
      f.vkDestroyDescriptorPool(task.device, pool, nullptr);
    if (pipeline)
      f.vkDestroyPipelineLayout(task.device, pipeline, nullptr);
    if (layout)
      f.vkDestroyDescriptorSetLayout(task.device, layout, nullptr);
  }
  VkResult init_layout(const binding_data& data);
  VkResult init_pipeline(const binding_data& data);
  VkResult init_group(const resource_record& record);
  static VkDescriptorSetLayout get_layout(const retained& obj) {
    return static_cast<binding_allocation&>(*obj->native).layout;
  }
};
struct pipeline_allocation final : native_resource {
  native_task& task;
  VkPipeline handle{};
  explicit pipeline_allocation(native_task& t) : task(t) {}
  ~pipeline_allocation() override {
    if (handle)
      task.functions.vkDestroyPipeline(task.device, handle, nullptr);
  }
};

} // namespace granit::gpu::detail
