<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Granit contributors -->

# 提交、完成与安全回收

[目标设计](../README.md) · GSR。以下为重建契约，具体签名和实现以各任务验收为准。

## 完成点与观察

- GSR01：序号以队列为作用域
- GSR02：单调递增且不回绕
- GSR03：完成点包含设备和队列代次
- GSR04：完成序号只表示已确认的连续前缀
- GSR05：后端 Fence 不必公开为对象
- GSR06：提交观察者与完成点分离
- GSR07：终态可以是失败
- GSR08：设备丢失不能算作成功
- GSR09：完成与可释放分别判定
- GSR10：提交前准备执行和观察所需状态
- GSR11：Granit 在原生提交前因本地校验失败而拒绝时保留命令。设备侧校验失败按实际消费状态处理。
- GSR12：后端拒绝后仅在满足重试条件时重试

## 接纳与保活

- GSR13：所有已接纳的工作必须可追踪
- GSR14：接纳不明时进入保守的故障处理路径
- GSR15：默认由提交记录持有执行所需资源
- GSR16：最后使用序号仅用于可选优化或统计
- GSR17：接纳后由提交记录保活。接纳不明时由预留记录保守保活。
- GSR18：保留原生命令存储
- GSR19：保留暂存分配
- GSR20：确认安全后及时释放执行存储
- GSR21：历史观察者不延长执行存储寿命
- GSR22：执行与观察在逻辑上分离
- GSR23：不强制分别分配
- GSR24：延迟销毁与在途跟踪分别管理
- GSR25：在后端允许的执行域销毁
- GSR26：评估无需额外分配的回收节点
- GSR27：接纳后不承诺通用强制取消
- GSR28：等待者可以独立退出

## 销毁、取消与关闭

- GSR29：Caors 适配可选。GPU Core 判定真实完成，CPU 录制、接纳及 GPU 完成分离，撤回观察不取消已接纳的工作
- GSR30：作用域排空不代表 GPU 排空。后端推进、完成交付、退休及领域应用分离。无帧及关闭期间仍需推进，同步等待要求独立且合法的推进路径
- GSR31：预算跟随实际分配
- GSR32：逻辑、在途和物理指标可能重叠，分别统计
- GSR33：设备丢失时按后端安全条件清理。操作失败、安全释放、设备关闭分别判定。超时不证明安全，保留必要故障状态或执行显式宿主进程终止政策，不自动恢复设备
- GSR34：Gneiss 不重复维护内部 Fence

## 实施方向

原生提交前准备全部必要记录。强引用从编码器移交到命令缓冲，再移交到在途记录。
只有相关使用已安全结束，才释放执行存储。最后一个引用可将预留销毁节点入队，
释放时不隐式等待 GPU，也不依赖可能无法恢复的分配。设备丢失通知不能证明回收安全。

## GSR10–21 接纳与消费判定

下表解释既有约束。判定结果可由内部记录表达，未冻结公共枚举或函数签名。一次调用要分别记录命令是否仍可用、哪些工作可能在途、哪一方负责释放。所有可能进入原生队列的路径先准备保活、观察和故障清理所需状态。容量不足应在调用前拒绝。

| 观察结果 | 命令与保活 | 队列处理 |
|---|---|---|
| Granit 本地校验或容量拒绝，尚未调用后端 | 原命令保持原状，释放本次预留。若关联图像已过期，仍不得提交。 | 不发布完成点，不更新 Scheduled State。 |
| 后端证明未入队 | 仅在后端也保证命令仍有效时允许重试。若已消费则需要重新录制。 | 回滚未接纳部分。设备已消费命令本身不证明发生写入。 |
| 已接纳，执行结果待定 | 转移对应保活，调用方不可重提同一 one-shot 命令。 | 保留可追踪记录。按实际接纳范围推进计划状态，独立跟踪故障与完成。 |
| 接纳范围不明 | 禁止盲重试，保留可能使用的命令、资源、同步对象和暂存空间。 | 暂停依赖未知状态的工作，按后端证据缩小影响域。不能隔离时停止相关队列或设备接纳。 |

[内部提交契约](../../../src/gpu/submission.h)以一次可独立判定的调用为单位。
能力不支持返回 `unsupported`，校验失败、命令为空或预留槽已占用返回 `rejected`，
均不调用后端。进入后端前先向空槽移交命令。后端证明未入队且命令仍有效时才交还命令。
`accepted` 允许队列推进计划状态，`indeterminate` 要求隔离，两者均由队列保管记录。
[契约测试](../../../tests/gpu/submission_test.cpp)用释放计数核对这些责任。

正常异步返回本身不属于故障。后端只能异步报告校验时，Granit 先承担追踪责任，不把返回解释为校验成功。迟到错误不得导致命令重新可用。批量操作和依赖写入的处理见[录制与状态](command-recording.md)。

## GSR04、07–09、30、33 终态与释放

- 完成点归属具体设备代、队列代和序号。只在证据覆盖连续前缀时推进 completed serial。预留失败不应制造外部可见的序号空洞。遇到未决项不能用更大回调号猜测完成。原生证据明确覆盖整个前缀时可合并确认。
- 结果失败、观察者撤回与设备丢失均不合成成功点。故障清理可依据专门的安全条件结束资源使用，无需伪造成功序号。执行记录、观察记录与回调所需状态各自保持到最后使用者结束。
- 回调可能先于登记函数返回、晚于关闭请求或属于旧代。先准备可独立保活的上下文，再允许交付。只结算一次，旧代只处理原记录。不得先释放回调上下文再靠代次检查弥补。外部回调未静默时保留其必需设施。
- 关闭完成需覆盖已进入提交路径的调用、已持有但未提交的借用、在途操作、清理投递与亲和销毁。无法证明安全时报告具体阻塞对象与未满足条件，保留故障责任，不能以超时判定 Closed。呈现对象另按[取得与呈现](frame-presentation.md)核验。

### 原生证据的作用范围

| 路径 | 可用证据与限制 |
|---|---|
| Vulkan | 按 fence 或具有明确同步范围的 timeline 值跟踪对应工作。仅对规范保证未更改状态的拒绝执行回滚。设备丢失时，按每条 API 的语义判断 pending/in-use。提交返回 DEVICE_LOST 不能当作未提交，等待命令返回该错误时可按规范判断对应使用是否结束。子对象仍须在父对象前合法销毁。不能将这一特殊规定外推到呈现成功或内容正确。 |
| 浏览器 WebGPU | submit 返回不提供逐命令成功回执。登记 onSubmittedWorkDone 时捕获该队列已有工作边界，后续提交不纳入这次观察。通知只用于其覆盖的工作进度。验证错误、设备丢失及回读结果另行判断。通知注册失败或通道断开后须继续保活并走可验证的清理路径，不能重提已消费命令。 |
| Emscripten 浏览器桥接 | 固定 Emscripten、桥接层与浏览器版本，核对回调模式、推进线程、错误传递、设备销毁和用户数据寿命。浏览器 JS 规范不能代替所选 C/C++ 绑定的行为证明。 |

参考 [Vulkan 队列提交](https://docs.vulkan.org/refpages/latest/refpages/source/vkQueueSubmit.html)、[Vulkan Lost Device](https://docs.vulkan.org/spec/latest/chapters/devsandqueues.html#devsandqueues-lost-device)、[WebGPU GPUQueue](https://www.w3.org/TR/webgpu/#gpuqueue)。验证用例见[生命周期验收矩阵](../diagnostics-testing.md)。

## A04.6 多 View Submission 的资源保活

- 每个成功接纳的 Submission 都拥有覆盖其实际 GPU 使用资源的 Retention Record。不能只依赖 Render Snapshot 的引用寿命。
- Game View 与 Debug View 即使消费同一 Render Snapshot，也可能产生不同 Queue/Submission/Completion Point。每个已接纳 Submission 必须独立保活资源，直到对应完成点被确认。
- 同一资源被多个 Submission 使用时，资源可由多个 Retention Record 共同保活。任一 Submission 完成只释放其自身保活，不得提前释放其他 Submission 仍需的资源。
- 多 Queue 使用时，必须覆盖所有实际使用 Queue 的完成条件。不得假设单一 Queue Serial 能代表跨 Queue 的最后使用，除非已有显式同步建立依赖。
- Render Snapshot/Recorded Command 的 CPU 生命周期与 Submission 的 GPU 在途生命周期分离。提交成功后，Submission 接管在途资源保活。完成后可释放执行存储，即使历史 Completion Observer 仍然存在。
- Frame Slot、Swapchain Image、Presentation Acquisition 与 Submission Capacity 各自独立。Frame Slot 复用条件不能替代 GPU Resource Retirement 条件。

## A04.8 Shutdown / Drain 协调

Granit 负责 GPU 领域局部关闭，不拥有 Application 的全局 Shutdown 顺序。关闭时停止普通业务提交，保留已取得图像和在途工作必需的清理路径。故障可结束观察。已接纳或接纳不明的记录仍由 Backend 保管，直到逐项证明可回收或合法移交清理责任。Completion Observer 的历史存活不阻止执行存储释放。

Device Lost 是终态故障，不是成功 Completion，也不自动证明 Native Resource 可安全销毁。Device Lost 后的清理、延迟销毁及 Backend 对象释放必须遵循 Backend 明确的安全保证。不得通过伪造已完成 Queue Serial、Device Idle 或成功 Fence 解除保活。

Granit 的 Submission Drain 与 Gneiss World/Asset Scope Drain、Presentation Release 相互独立。Composition Root 协调顺序，但 Granit 自己判定 GPU Submission 与资源 Retirement 的终态。

## C01 物理归属

Submission/Retirement 物理归 gpu/，保留实际依赖与完成契约。
