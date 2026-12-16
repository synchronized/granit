<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Granit contributors -->

# 架构决策

本目录保存已经接受的长期架构决策。ADR 记录决策发生时的背景、选择和影响；当前接口行为仍以
Reference 和实现为准。

- [ADR-001：调试绘制与文字渲染模块边界](ADR-001-debug-text-boundary.md)
- [ADR-002：文字输入与字体后端边界](ADR-002-text-input-boundary.md)
- [ADR-003：Renderer 内部多后端边界](ADR-003-internal-renderer-backend-boundary.md)（已接受）
- [ADR-004：WebGPU 实现与加载策略](ADR-004-webgpu-provider-loading.md)（已取代）
- [ADR-005：WebGPU 仅支持 Emscripten 浏览器](ADR-005-browser-only-webgpu.md)（已接受）
- [ADR-006：以 Shader Library 作为运行时 Shader 资产](ADR-006-shader-library-runtime-asset.md)（已接受）
- [ADR-007：分离 Window Backend 与 Window Target](ADR-007-window-backend-and-target.md)（已接受）
- [ADR-008：公共 Render Graph 作为独立 Renderer 扩展层](ADR-008-public-render-graph-boundary.md)（提议）
- [ADR-009：Vulkan 窗口呈现兼容基础交换链](../../../docs/decisions/ADR-009-vulkan-presentation-compatibility.md)（已接受）
- [ADR-010：Vulkan 基础交换链的退出与重建](../../../docs/decisions/ADR-010-vulkan-presentation-retirement.md)（已接受）
