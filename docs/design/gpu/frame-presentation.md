<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Granit contributors -->

# 帧与呈现

[目标设计](../README.md) · GFP。以下为重建契约，具体签名和实现以各任务验收为准。

## 帧与取得图像

- GFP01：Game Frame、Render Frame、Submission 分离
- GFP02：Frame Slot 与 Acquired Image 分离
- GFP03：GPU Core 不依赖全局 Frame 生命周期
- GFP04：Surface 与 Swapchain 职责分离
- GFP05：Window 不默认拥有 GPU Device
- GFP06：支持多个呈现目标共享 Device
- GFP07：公开 API 优先返回 Acquired Image
- GFP08：Backbuffer Index 不作为通用使用入口
- GFP09：Acquired Image 采用 Move-only Lease
- GFP10：Presentation Lease 不等于普通 Texture Owner
- GFP11：资源保活不延长 Acquisition 使用资格
- GFP12：提交时验证 Acquisition Identity

## 呈现与重建

- GFP13：Present 或 Cancel 后拒绝新的非法使用
- GFP14：Rendering Completion 与 Presentation Release 分离
- GFP15：Submit 与 Present 底层语义分离
- GFP16：允许提供组合式便利接口
- GFP17：首版采用简单的最终呈现提交模型
- GFP18：默认提供非阻塞 Acquire
- GFP19：区分 Not Ready、Outdated、Surface Lost 等状态
- GFP20：单目标不可呈现时允许其他目标继续工作，共享队列清理期间可暂缓接纳
- GFP21：Swapchain 使用 Generation 管理重建
- GFP22：旧 Generation 停止新接纳后按后端条件退休
- GFP23：新旧 Generation 共存取决于 Backend 能力
- GFP24：不无条件承诺 Reconfigure Strong Guarantee
- GFP25：Resize 不隐藏全 Device 阻塞等待
- GFP26：Frame Context 独立于 Swapchain
- GFP27：Frame Lease 管理帧级临时资源
- GFP28：Frame Slot 根据实际使用寿命复用

## 释放与多目标

- GFP29：未提交命令及 CPU 借用阻止 Slot 复用
- GFP30：Frame Slot 使用独立 Incarnation
- GFP31：Frames In Flight 与 Swapchain Image Count 分离
- GFP32：Submission Capacity 独立配置
- GFP33：多 View 可以共享或独立使用 Frame Context。Frame Context 仅在实际安全条件满足后复用。允许降低非必要 View 刷新频率，不强制释放慢速消费者仍使用的资源
- GFP34：Viewport 不等于 Swapchain
- GFP35：Acquired Image 析构不自动 Present
- GFP36：放弃 Acquisition 必须执行合法清理
- GFP37：Presentation 清理不默认等待 Device Idle。单目标关闭不自动关闭 Device，GPU Completion 与呈现清理按各自条件验证，Surface 解除宿主依赖后由宿主销毁 Window
- GFP38：Web 使用宿主事件驱动及非阻塞推进
- GFP39：Window Integration 不成为 GPU Core 必需依赖
- GFP40：Granit 不接管应用全局主循环

## 取得、呈现与重配

[交换链](../../../include/granit/gpu/device.h)的 `try_acquire()` 返回
`caors::result<acquired_image, acquire_error>`。成功值只能移动，图像身份限于本次取得。
`present(image, point)` 校验提交点是否对应写入该图像的提交。调用后根据
[呈现回执](presentation-api.md#共享队列暂忙)判断是否保留图像，仅重试允许的操作。
取消或析构移交清理，不能代替呈现。`request_reconfigure(desc)` 成功只表示接纳，
旧配置立即不可用。宿主继续推进实例，直至新配置就绪或报告失败。

[帧租约](presentation-api.md#058059-帧上下文与租约)已接入录制器和提交。
每个槽独立递增代次。结束租约只关闭借出入口，最后一个录制或执行引用释放后才能复用。
工作线程归还录制器时只发布归还标志，由宿主推进清理。帧级临时缓冲区借用仍待设计。

## 验收边界

[双窗口消费者](../../../tests/backends/common/windows.inc)和
[模拟后端](../../../tests/unit/gpu/mock/presentation.inc)分别覆盖宿主操作和可控故障。
核对最小化、旧图像、重配、取消和关闭时，按[平台记录](../../records/gpu-graph.md#063-跨平台呈现与关闭)
区分实机、软件驱动和注入结果。

## GFP11–25、35–38 失败与消费

关联完成点用于核对提交身份与同步关系。调用 Present 无需在宿主同步等待 GPU 完成。以下针对普通独占 acquisition。特殊共享呈现模式另行核验。

| 时机 | 谁负责下一步 |
|---|---|
| 尚未取得图像 | Not Ready 不产生 lease。按目标选择稍后重试、重配或停止，不阻塞其他窗口。 |
| 已取得，提交前取消 | 立即停止新使用，解除未提交录制与借用，后端接手归还图像及取得时的同步对象。析构仅移交责任。 |
| 提交已接纳，尚未呈现 | 命令由 Submission 保活。取消呈现不能取消提交，仍须解决 acquisition、待消费的信号与 GPU 使用。 |
| Present 在本地被拒绝或后端证明未入队且未消费 | 保留原资格与清理责任。依旧有效时才可重试 Present，不能重复 Submit。 |
| Present 已入队，包括已入队的呈现错误 | 结束调用方使用资格。按原请求追踪同步与呈现释放。不得再次 Present 或二次归还。 |
| 结果不明 | 使调用方资格失效，保留受影响代和同步对象。待后端查证前禁止重试或复用。 |

移交清理不等于原生已释放。旧代停止新接纳时，已取得图像仍须有合法结束路径。旧图像不得发起普通新提交。已接纳工作所需的清理按旧代执行。单目标错误按目标隔离，若共享 Device 已丢失，所有依赖该 Device 的目标都进入相应故障路径。

### Vulkan

- 普通交换链的 OUT_OF_DATE 或 SURFACE_LOST 可能表现为呈现失败，但按 vkQueuePresentKHR 规定，相关等待操作仍视为已入队。与能证明未入队且同步状态未改变的内存不足路径分开处理。混合窗口分别保存结果，不能用聚合错误推断所有图像都可重试。
- 呈现等待信号量的复用可依据再次取得同一代同一图像且已等待取得同步，或对应的呈现 fence。普通渲染提交 fence、帧槽轮换都不足以证明呈现等待结束。已退休代和最后一个窗口无法保证再次取得，必须另有关闭路径。
- 启用并验证相应 maintenance1 能力时，可在设备不再使用图像后显式释放未呈现的 acquisition。单独处理取得信号、提交信号和所有未结呈现。用呈现 fence 证明相应同步资源的释放条件时，销毁交换链须覆盖该代所有有关请求及其他实际使用。不承诺图像已被用户看到。

[Vulkan 实现](../../../src/gpu/backends/vulkan/swapchain.cpp)使用零超时取得和 Fence 轮询。已取得但 Fence
尚未完成时保留内部索引，下次重试同一次取得。每个图像各有一个渲染完成信号量。
默认 `swapchain::try_acquire()` 等待本窗口之前的视图解除录制和提交保活。
`try_acquire()` 默认限制为一份，`max_presented_frames` 只接受 1 或 2。Vulkan 即时模式
可用 `try_acquire({.max_presented_frames = 2})` 在上一份已呈现视图仍被保活时取得下一份，
其他模式按默认限制处理。每个窗口最多保活两份视图，同时只能有一份未呈现的取得资格。
槽满时返回 `not_ready`，切回默认取得须等待两个槽都释放。重配和关闭也等待全部保活解除，
之后仍按原生图像逐一验证呈现同步。槽位释放不能代替呈现完成证明。
增强路径在设备选择时核对扩展依赖和特性，逐图像跟踪呈现 Fence，取消后显式归还。

#### 基础交换链路径

[ADR-009](../../decisions/ADR-009-vulkan-presentation-compatibility.md) 确定兼容目标。
[ADR-010](../../decisions/ADR-010-vulkan-presentation-retirement.md) 允许以下兼容策略。
首版限定普通交换链。每个目标独立保留代、图像索引、取得同步、
已接纳提交和未结呈现。不能用另一窗口的进度归还本窗口的资源。

- **取消**。不为归还而隐式呈现。基础路径停止该代新取得，保留未呈现的图像到整代销毁。
  提交前取消仍须等取得同步完成。提交后取消还要等已接纳工作完成，单独追踪无人等待的
  提交信号，不将已发信号的二值信号量直接用于下一次发信号。旧命令不得重新提交。
  该办法可能触发重建，须验证连续取消不会耗尽图像或无限积累旧代。
- **重建和单目标关闭**。停止旧代新工作，解除录制借用，等实际 GPU 使用结束。
  如仍有未结呈现，串行化对涉及该代的各呈现队列的访问，调用 `vkQueueWaitIdle`。
  全部成功后按兼容策略清理相关信号量、图像视图和交换链。不能要求下一帧或新代创建成功。
  正常逐帧呈现、最小化或一次取得未就绪不触发空闲等待。
- **设备关闭**。停止设备接纳后可合并为一次 `vkDeviceWaitIdle`，仍须解除借用和回调依赖。
  仅关闭一个窗口不能触发全设备等待。增强路径不能以空闲等待替代呈现 Fence。
- **等待失败**。保存错误并保留尚未满足清理条件的对象。设备丢失走设备故障路径。
  不能将超时、等待失败或未查明的入队结果当成成功，也不能重放可能已接纳的工作。

空闲等待仅是基础路径最终回收的兼容依据，不能证明呈现引擎已完成处理，
也不能据此在逐帧路径复用信号量。验证层没有报告错误不能消除这一风险。

#### 宿主推进与共享队列

基础路径沿用原生创建任务的完成通知方式。后端持有等待涉及的设备、队列和旧代，
在宿主线程外执行阻塞调用。`instance.poll()` 只推进状态、读取完成通知和安排清理。
不能持有宿主推进所需的锁等待驱动。关闭、取消、析构和状态查询均不内联等待。

开始等待前先让已进入该队列的宿主调用返回，等待期间禁止并发访问该队列。
其他目标可暂缓提交或呈现，按[调用方规则](presentation-api.md#共享队列暂忙)处理。
等待结束后即解除队列占用，不能等另一窗口交还图像才恢复。无关队列可继续推进。
重配中拒绝第二次重配。宿主可合并尺寸变化，等当前配置结束后再提交最新尺寸。

参考 [vkQueuePresentKHR](https://docs.vulkan.org/refpages/latest/refpages/source/vkQueuePresentKHR.html)、[信号量复用指南](https://docs.vulkan.org/guide/latest/swapchain_semaphore_reuse.html)、[呈现 fence](https://docs.vulkan.org/refpages/latest/refpages/source/VkSwapchainPresentFenceInfoKHR.html)、[释放已取得图像](https://docs.vulkan.org/refpages/latest/refpages/source/vkReleaseSwapchainImagesKHR.html)。

### 浏览器 WebGPU

浏览器管理 Canvas 合成与当前纹理过期。公开 Present 表示结束本次使用并交给宿主呈现机制，不要求原生显式交换调用，也不承诺显示时刻。Cancel 表示停止应用继续使用，不承诺撤销已经写入的画面。

在可立即录制和提交时才取得当前纹理。需要跨宿主回调等待的工作移至取得之前，必要时使用自有离屏纹理。不得依靠强引用延长当前纹理的使用资格。重复 getCurrentTexture 可能返回同一对象，不可据此发出相互独立的使用资格。重配、过期或合法结束后拒绝旧引用。GPU 队列通知不能充当浏览器合成回执。后端只按规范要求追踪应用仍负责的引用、使用和回调，不能等待不存在的上屏事件。

见 [WebGPU Canvas](https://www.w3.org/TR/webgpu/#canvas-context)、[自动过期任务](https://www.w3.org/TR/webgpu/#automatic-expiry-task-source)和[宿主推进](../integration/window-platform.md)。

## A04.6 Rendering Completion 与 Presentation Release 的资源边界

GFP14、GFP27–33 与 GSR09、GSR15–25 协同解释：

- GPU Submission Completion 表示该 Submission 对应的 GPU 工作达到已确认完成状态，可释放该 Submission 的执行存储及其专属 Retention。
- Presentation Release 表示 Acquired Image / Swapchain Generation 的呈现使用资格结束。它与 GPU Submission Completion 是不同生命周期边界。
- Render Target、Acquired Image、Frame Transient、Render Snapshot 和 Submission Retention 不得仅因共享一个 frame index 就共享同一释放条件。
- 多个 View 可共享或独立使用 Frame Context。无论采用哪种方式，Frame Slot、Acquired Image、Submission Capacity 都按各自身份及实际使用寿命管理。
- 某窗口 Outdated、最小化或 Present 失败，不得导致其他 View 的 Submission Retention 被提前释放。每个目标的重建与退休按其 Swapchain Generation 及 Backend 能力执行。
- 不允许以 Present 返回、窗口关闭或 Frame Slot 轮转，推断所有相关 GPU 资源已可回收。

## A04.7 Multi-view / Frame Lifecycle 协调

- Application Tick、Render Frame、Frame Context、Render View、Submission 是不同概念，不建立一一对应关系。
- 一个 Render Frame 可以组织多个 Render View。每个 View 独立拥有 Camera、Target、View State / History，并独立处理 Acquire、Present 或离屏输出。
- View 不可呈现（Not Ready、Outdated、Surface Lost、最小化或 Present 失败）不得要求其他 View 等它恢复。局部故障仅影响对应 View / Swapchain Generation。共享设备故障按实际依赖传播。
- Frame Context 是 GPU 执行侧的临时资源与 Encoder Lease，不是 Window、Swapchain、View 或 Application Tick 的别名。多个 View 可共享或独立使用 Frame Context，须满足 Encoder 并发、Lease 生命周期、Transient Resource 可见性及 Submission Retention 条件。不满足时使用独立 Context。
- 每个成功接纳的 Submission 独立建立 Retention。Frame Context 复用、Swapchain Image 数量和 Submission Capacity 分别管理。
- Headless 不要求 Window、Surface 或 Swapchain。可执行离屏 Render View、Readback 或其他明确输出。Render Graph 不强制 Presentation Frame。
- 不要求所有 View 在同一个 Application Tick 更新或呈现。宿主可按各 View 的可见性、刷新需求及目标状态调度。共享 Snapshot 时，低频 View 可以消费最近一次有效 Snapshot。

## A04.8 Presentation / Window Shutdown 协调

每个 Surface/Swapchain Generation 独立停止新 Acquire。已经取得的 `acquired_image` 必须显式 Present 或走 Backend 合法 Cancel/Abandon 清理。析构不隐式 Present，也不能将窗口关闭当作 Acquisition 自动结束。旧 Swapchain Generation 分别检查实际 GPU 使用完成与[后端呈现清理条件](#vulkan)，再释放。

一个 Window 的 Acquire/Present/Resize/Surface Lost/关闭失败只影响该呈现目标，不要求其他目标随之关闭。共用队列的工作可能在[清理期间](#宿主推进与共享队列)短暂延迟。单窗口关闭不关闭共享 Device。Headless 没有 Presentation Lease、Surface 或 Swapchain，因此不参与这些阶段。

Composition Root 负责继续 pump 必要的 GPU Completion。Granit 负责每个 Acquisition、Swapchain Generation 与 Submission 的合法终态。不得以 Present 返回、Window Destroy、Frame Slot 轮转或 Device Lost 通知替代安全 Retirement。
