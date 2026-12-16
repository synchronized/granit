<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Granit contributors -->

# 宿主窗口与平台适配

[目标设计](../README.md) · GWP。以下为重建契约，具体签名和实现以各任务验收为准。

## 宿主与呈现目标

- GWP01：Granit 不负责完整应用 Window System
- GWP02：GPU Core 不依赖 Window 模块
- GWP03：GPU Core 不强制 SDL3
- GWP04：Gneiss Platform 负责应用宿主 Window。Granit 示例可自建宿主但不恢复公共 Window 模块
- GWP05：SDL3 为 Gneiss 主要平台 Backend
- GWP06：Caors Window 留待审计
- GWP07：不无条件迁移 Window 至 Caors
- GWP08：退役 Granit 完整 Window Backend
- GWP09：保留 Native Surface
- GWP10：Window Backend 与 Surface Backend 分离
- GWP11：可选 SDL3 Surface Integration
- GWP12：支持外部宿主 Window

## 窗口集成

- GWP13：Surface Source 明确平台类型
- GWP14：推荐 Instance 创建 Surface
- GWP15：Adapter Selection 考虑 Presentation Compatibility
- GWP16：Instance 考虑 Presentation Extension
- GWP17：Surface 不默认拥有 Window
- GWP18：明确 Window/Surface 生命周期
- GWP19：关闭前安全处理 Presentation
- GWP20：单窗口关闭不默认关闭 Device
- GWP21：外部失效故障路径
- GWP22：Input 不属于 GPU Core
- GWP23：Physical/Logical/Text 分离
- GWP24：IME Composition 分离
- GWP25：Gameplay Input Mapping 属于 Gneiss
- GWP26：必要类型化平台事件
- GWP27：不完整包装 SDL3
- GWP28：Platform Event 与 ECS Event 分离

## 平台与关闭

- GWP29：平台回调不任意修改 World
- GWP30：Logical/Pixel/Render Extent 分离
- GWP31：Swapchain 使用呈现尺寸
- GWP32：独立内部渲染分辨率
- GWP33：宿主管理主循环
- GWP34：Native/Web 可推进生命周期
- GWP35：Web 不阻塞 GPU/Window 等待
- GWP36：Headless 正式验收
- GWP37：Headless 不强制 Window
- GWP38：ImGui Platform/Renderer 分离
- GWP39：可选 ImGui Renderer Integration
- GWP40：复用现有 ImGui Platform Backend
- GWP41：Multi-Viewport Window 由宿主管理
- GWP42：退役不强制等价兼容
- GWP43：示例宿主非 Core 依赖
- GWP44：实际跨平台验收

Gneiss 首版宿主采用 SDL3。Granit GPU Core 不要求 SDL3。保留外部 Surface 适配，Native Vulkan 路径按需在创建 Instance 前声明呈现扩展，再校验 Adapter 对 Surface 的支持。浏览器路径由宿主提供 Canvas 并核验 WebGPU 上下文及配置，不能要求 Vulkan 的扩展枚举或显式交换调用。关闭停止 acquire、排空 presentation、释放 swapchain/surface、销毁窗口。异常失效单独处理。Native/Web tick 由宿主推进。退役自有窗口后端不等于退役 GPU surface。

GC-A10：GWP01–44 为权威。完整 Window Backend 退役，不保留公共 Window 类型或兼容层。

## GWP20/41 消费者验收补充

Native Runtime 双窗口分别管理 Surface/Swapchain，验证共享 Device 的呈现能力及独立关闭。不要求跨进程纹理共享或窗口嵌入。

## A04.7 多窗口与独立呈现推进

每个 Native Vulkan Window 的 Surface / Swapchain Generation、Acquire、Present、Resize 和关闭流程独立管理。一个窗口最小化、Outdated、Acquire 失败或 Present 失败，不得阻止其他窗口继续推进。多个窗口可共享 GPU Device，但各自的 Presentation 生命周期独立。Headless 模式不创建 Window / Surface / Swapchain。离屏渲染能力不依赖 Presentation Layer。

## A04.8 Window / Surface Shutdown

Window Host 停止该窗口的新呈现请求后，Granit 按 Surface/Swapchain Generation 处理 Acquire 停止、Acquired Image 合法 Present/Cancel、GPU Completion 与 Presentation Release。满足 Backend 安全条件后释放 Swapchain，再释放 Surface，最后释放宿主 Window。顺序按后端能力推进，可异步交错，不要求阻塞等待 Device Idle。一个窗口关闭不关闭共享 GPU Device。
原生基础路径清理时，共享队列的其他窗口可能[暂缓提交或呈现](../gpu/presentation-api.md#共享队列暂忙)。

Device Lost、Surface Lost 与普通窗口关闭是不同故障/生命周期路径。Device Lost 的 Native Resource 清理由 Granit Backend 决定。Surface Lost 不代表 GPU Submission 已完成。Headless 不创建 Window/Surface/Swapchain。

## C01 物理归属

Surface/Swapchain 归 gpu/。可选 SDL3 Surface Adapter 归 integrations/。宿主 Window 由 Gneiss SDL3 管理。私有 Backend 不公开。

## GWP 关闭推进与宿主责任

初始化期间可能还没有设备或窗口。此时也要保留能驱动回调和清理的事件源，
[设备启动与退出](../gpu/device-api.md)说明如何判定何时能撤销它。

局部关闭先停止目标的新 Acquire。其他窗口或离屏任务若共用同一设备，仍由宿主推进。共享设备丢失时按设备范围处理。应用整体 Stop 时，先停普通业务帧，最后再撤销维持清理所需的宿主事件源。

1. 停止普通接纳并与已经进入的 Submit、Acquire、Present 判定先后。将未提交录制、取得的图像和已接纳操作分别移交对应责任方。
2. 每轮有界处理平台事件、后端回调、完成交付和亲和销毁。未完成时记录缺少的条件和下一次唤醒来源，及时返回浏览器。不得在同一调用栈自旋、同步等 Promise，或依赖普通 Render Frame 触发下一轮。
3. 浏览器可能暂停或节流动画回调。必要时由宿主调度其他合法事件或由回调唤醒。宿主完全暂停期间不保证进度，恢复后继续原状态。页面直接消失不能记为正常关闭。
4. 在原生使用、宿主借用、回调和必要销毁均结束或有合法接手者后，释放对应设施。若仍有未完成的外部访问，不销毁其上下文。超时只报告未满足条件。

示例：第 1 次推进请求关闭并停止普通帧，第 2 次仍未收到 GPU 通知，立即返回。晚到回调只触发原记录结算。下一次推进检查呈现和清理条件，满足后才结束。次数仅为示意。参考 [Emscripten 浏览器执行模型](https://emscripten.org/docs/porting/emscripten-runtime-environment.html)。后端条件见[提交与退休](../gpu/submission-retirement.md)与[取得与呈现](../gpu/frame-presentation.md)。

## 171 ImGui 渲染适配公共 API 草案

本节为候选接口。GWP38–40 与 [ADR-001](../../decisions/ADR-001-debug-text-boundary.md)
已确定宿主管理 Context、平台后端、窗口、事件、输入和帧循环。适配器只处理绘制和 GPU
资源。可选目标复用宿主的 ImGui 版本与编译配置，关闭时核心不查找、不链接 ImGui。

[旧适配器](../../../legacy/include/granit/integrations/imgui/renderer.hpp) 接收绘制数据和
纹理解析函数。仓库[锁定版本](../../../legacy/cmake/granit_dependency_catalog.cmake)为
ImGui 1.92.9（MIT）。该版[渲染后端契约](https://github.com/ocornut/imgui/blob/01380c579715e62fb9a8d6ec0502c4ea83bfde6e/docs/BACKENDS.md)
允许通过 `RendererHasTextures` 处理字体等内部纹理的创建、局部更新及销毁。

### 宿主调用示意

```cpp
// 方案 A。宿主调用 ImGui::Render() 后，仍控制下一帧何时开始。
auto pending = renderer.capture(device, *ImGui::GetDrawData(), resolve_image);
// 在设备线程推进请求。就绪的 Canvas 图层可接在世界调试图元之后、显示编码之前。
```

- `capture` 返回前复制顶点、索引、裁剪及必要像素，异步阶段不持有绘制列表裸指针。
  按 `DisplayPos` 和 `DisplaySize` 建立 [Canvas 逻辑视口](../rendering/render-pipeline.md#167-canvas-逻辑视口)，
  不二次应用帧缓冲缩放。支持非零顶点与索引偏移，保留绘制顺序。跳过重置渲染状态标记，
  拒绝未支持的自定义绘制回调及越界数据，不发布残缺帧。
- **A（建议）** 使用设备级适配器处理 ImGui 发出的纹理请求。仅管理其创建的 GPU 副本。
  宿主仍决定字体、字号及排版，业务图片通过 `resolve_image` 借用，适配器不销毁它们。
  状态写回应在宿主允许访问 ImGui 的同步调用内完成。设备线程与 UI 线程分离时，
  需要在后续同步点核验纹理身份，再提交完成状态。销毁不能提前释放在途绘制资源。
- **B** 仅转换绘制数据，沿用外部解析函数，字体纹理上传、更新、回收及状态写回
  全由宿主实现。转换器自身不声明支持 `RendererHasTextures`。
- 选择影响 GPU 纹理的所有权和调用步骤。两种路径都不接管平台后端，也不要求把
  ImGui 字体图集接入 Granit Text 的字形缓存。
