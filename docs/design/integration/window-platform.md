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

## 171 ImGui 渲染适配

按 GWP38–40 与 [ADR-001](../../decisions/ADR-001-debug-text-boundary.md)，宿主管理
Context、平台后端、窗口、事件、字体配置和帧循环。[设备级适配器](../../../include/granit/integrations/imgui/renderer.h)
采用方案 A，负责内部纹理的 GPU 副本和绘制数据转换。按 ImGui 1.92.9 的
[纹理契约](https://github.com/ocornut/imgui/blob/01380c579715e62fb9a8d6ec0502c4ea83bfde6e/docs/BACKENDS.md)
接入。适配器随宿主编译，复用宿主的 ImGui 分支、索引宽度和颜色打包配置。
默认构建和安装消费不查找任何 ImGui 包。

### 宿主调用

已有宿主目标 `editor_imgui` 时，安装消费者按下列方式创建可选接口目标。
源码消费者可在引入 Granit 后直接调用同一函数。

```cmake
find_package(GranitGPU CONFIG REQUIRED COMPONENTS rendering)
granit_add_imgui_renderer(editor_imgui)
target_link_libraries(editor PRIVATE granit::imgui)
```

每台设备、每套纹理表各用一个实例。宿主在首次 NewFrame 前设置
`ImGuiBackendFlags_RendererHasTextures` 和 `ImGuiBackendFlags_RendererHasVtxOffset`。
以下示意省略错误处理，`library` 包含 Canvas 着色器，`format` 对应线性合成目标。

```cpp
namespace ui = granit::integration::imgui;
ui::renderer renderer(library, format);
// UI 线程在 ImGui::Render() 后采集。resolve_image 返回可选的 ui::image_binding。
auto captured = renderer.capture(*ImGui::GetDrawData(), resolve_image,
                                  ImGui::GetPlatformIO().DrawCallback_ResetRenderState);
// 设备线程在每次推进设备后调用，成功且值为 true 才交回 UI 线程。
auto ready = renderer.advance(device);
// UI 线程在下一帧开始前确认当前纹理表。
auto published = renderer.publish(ImGui::GetDrawData()->Textures);
// 设备线程取走图层，用 layer.value().over(input) 接在显示编码之前。
auto layer = renderer.take();
```

- 各步由宿主串行交接，不并发访问或重入。每个实例最多有一帧待处理。
  `capture` 在返回前复制几何、裁剪及变更纹理的像素。宿主须保持纹理对象、身份及内容
  不变直至发布或放弃。业务图片通过直接的 `ImTextureID` 解析，只借用视图和采样器至
  就绪或取消。适配器生成的标识只用于内部纹理状态，绘制时应保留其 `ImTextureRef`。
- `advance` 首次绑定设备。容量暂满时等待下一次推进。创建和更新都上传新版本，
  支持 Alpha8、RGBA32。局部变化会重新上传整张图，代价是额外带宽和新旧版本同时驻留。
  已发布图层通过绑定组保留实际资源，销毁或替换纹理后仍可重放。
- `publish` 在 UI 同步点核对整批变更的对象身份、编号、原标识及请求状态，再写回。
  冲突不写回，宿主可恢复正确纹理表并重试。采集失败不会发布半帧。推进失败或放弃时
  由设备线程调用 `cancel()`，已接纳的上传仍正常退休。发布后取消只放弃图层。
- 退出前先取走或取消待处理帧。UI 线程调用
  `renderer.detach(&ImGui::GetPlatformIO().Textures)`，成功后清除上述标志，再销毁 Context。
  设备线程释放适配器和图层后关闭设备。宿主自有图片始终由宿主回收。

### 坐标与颜色

按 `DisplayPos` 和正的 `DisplaySize` 建立
[Canvas 逻辑视口](../rendering/render-pipeline.md#167-canvas-逻辑视口)，物理目标决定缩放。
最小化且尺寸为零时跳过采集。顶点 RGB 按 sRGB 解码为线性值，Alpha 保持直通；
内部 RGBA32 纹理按线性 UNORM 采样。支持非零顶点和索引偏移，保留绘制顺序。
跳过渲染状态重置标记，拒绝其他绘制回调与越界索引。
