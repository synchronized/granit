<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Granit contributors -->

# ADR-009：Vulkan 窗口呈现兼容基础交换链

- 状态：已接受，基础路径的退休条件由 [ADR-010](ADR-010-vulkan-presentation-retirement.md) 修订
- 日期：2026-12-15

## 背景

部分桌面驱动提供基础交换链，却没有 KHR 或 EXT 版本的 swapchain maintenance1。
强制该扩展会直接排除这些设备。新架构还要求取得后可取消、窗口可独立关闭，
并且能证明最后一次呈现涉及的资源可以安全释放。

## 决策

重建版首批 Vulkan 窗口呈现以兼容缺少该扩展的驱动为目标。
`swapchain_maintenance1` 是可选增强。后端优先使用已启用且满足依赖的增强路径，
缺少时评估基础路径。两条路径共用公共 API、所有权和关闭契约。
宿主无需选择扩展或自行管理原生同步对象。

## 影响

- 不能仅因缺少扩展筛掉适配器，也不能仅凭有基础交换链就承诺可呈现。
- [两条路径](../design/gpu/frame-presentation.md#vulkan)须分别验收。
  基础路径的最后一次呈现若无法证明安全清理，057 保持未通过。
  不能以增强路径通过代替，也不能静默提高最低要求。
- 现行产品、离屏设备和浏览器 WebGPU 的支持范围不变。

## 替代方案

只支持增强路径可简化取消与关闭，但会缩小设备覆盖。仅靠设备空闲或固定帧数回收
缺少足够的安全依据，见 [Vulkan 指南](https://docs.vulkan.org/guide/latest/swapchain_semaphore_reuse.html)。
