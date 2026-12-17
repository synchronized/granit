<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Granit contributors -->

# ADR-010：Vulkan 基础交换链的退出与重建

- 状态：已接受
- 日期：2026-12-15

## 背景

[ADR-009](ADR-009-vulkan-presentation-compatibility.md) 保留旧驱动兼容目标。
没有呈现 Fence 时，关闭最后一个窗口无法依靠再次取得图像来确认最后一次呈现的进度。
[Filament 的窗口交换链实现](https://github.com/google/filament/blob/4955d40315e8bcccd709e99716445a81a35451f8/filament/backend/src/vulkan/platform/VulkanPlatformSwapChainImpl.cpp#L508-L542)
在重建和销毁时等待呈现队列空闲，接受偶发停顿。

## 决策

本决策取代 ADR-009 对基础路径末次呈现必须取得独立完成证明的要求。
增强路径仍优先使用呈现 Fence 和显式图像释放。基础路径在重建或关闭目标时，
允许后端等待相关呈现队列空闲后回收。整个设备关闭时允许等待设备空闲。
正常逐帧呈现不等待空闲。宿主无需声明进程退出或选择清理方式。

## 影响

[Vulkan 指南](https://docs.vulkan.org/guide/latest/swapchain_semaphore_reuse.html)
说明基础路径的空闲等待不能严格证明呈现资源可销毁。接受这一兼容性风险和共享队列的
暂时停顿。保留 GPU 使用完成、借用解除、错误处理和宿主有界推进要求。
按[后端规则](../design/gpu/frame-presentation.md#vulkan)分别验收两条路径。
WebGPU 不受影响。

## 替代方案

仅在进程退出时放宽要求无法覆盖运行期间的窗口关闭。延迟到新交换链呈现后回收旧代
可减少重建停顿，但仍需处理没有后继帧的情况，留待性能数据表明确有必要时再评估。
