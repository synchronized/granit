<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Granit contributors -->

# 资源所有权与借用

[目标设计](../README.md) · GRO。以下为重建契约，具体签名和实现以各任务验收为准。

## 资源与借用

- GRO01：区分 Public Owner、Resource Record、Native Resource
- GRO02：默认 GPU Resource 使用 Move-only RAII Owner
- GRO03：普通 Resource Ref 不拥有资源
- GRO04：不默认同时公开语义重复的 Handle 和 Ref
- GRO05：内部资源身份采用 Device-local 管理
- GRO06：资源身份必须区分 Device Incarnation
- GRO07：Generation 不允许回绕造成旧身份复活。身份验证覆盖 Device Incarnation 与资源代次，不强制跨项目统一位宽或编码。有限代次优先考虑耗尽槽位退休。可明确拒绝分配，禁止静默回绕。具体 allocator 待验证。
- GRO08：GPU Resource Identity 不用于持久化
- GRO09：Ref 非空不等于资源仍然有效
- GRO10：实际使用时完成资源验证及保活
- GRO11：Public Owner 销毁与 Native Resource 销毁分离
- GRO12：逻辑销毁后拒绝通过旧 Ref 建立新的依赖

## 采样资源持有

材质可在公开 Owner 存活期间，为可采样的单层纹理视图和普通采样器建立独立依赖。
设备检查代次、类型和采样权限，在同一设备表中为底层记录分配独立身份。
身份只供内部准备绑定使用，最后一个持有者释放时撤销。无需复制底层资源，
也不延长设备寿命。普通 Ref 仍随其原 Owner 重置立即失效。

持有保留视图范围和实际资源，不冻结纹理内容。只有捕获成功的依赖可继续准备，
既有命令或已发布绑定的保活不能转换成新选择。调用方式见[持续资源选择](../rendering/material.md#持续资源选择)。

## 依赖保活

- GRO13：已建立的内部依赖继续保活资源
- GRO14：Texture View 内部保活 Texture。B02 的 view 不统一规定所有权，texture_view 与非拥有 texture_ref 不合并
- GRO15：Bind Group 内部保活绑定资源
- GRO16：Pipeline 保活实际需要的依赖
- GRO17：普通 Bind Group 首版采用不可变绑定关系
- GRO18：Bindless Resource Table 单独设计更新契约
- GRO19：成功录制资源使用时建立内部保活
- GRO20：Command Buffer 可以在原 Resource Owner 销毁后提交
- GRO21：Submission 保活实际在途资源
- GRO22：Resource Retention 不等于 Resource Content Snapshot
- GRO23：资源寿命与 GPU Hazard 分离。Identity、Lifetime、Access、Synchronization 独立，保活不授予访问权限或线程安全
- GRO24：内部强引用实现不作为公开 API 契约
- GRO25：首版允许使用 std::shared_ptr 实现真实共享保活。不强制公共 API 暴露共享指针，不提前新增通用引用计数框架
- GRO26：Command Resource Retention 支持按需去重
- GRO27：Resource Owner 析构不隐式等待 GPU
- GRO28：资源释放路径不得依赖不可恢复的分配成功。最后引用释放域不固定，亲和清理须可靠接纳并 Drain，Native Resource 仍遵循 Retirement

## 存储和回收

- GRO29：不默认由每个 Resource Owner 保活整个 Device
- GRO30：研究独立 Lifetime Control 支持残留 Owner 安全失效
- GRO31：Frame Transient Resource 可以采用独立 Arena 模型
- GRO32：Gneiss 不重复实现 Granit 的物理 GPU 资源退休机制

## 内部资源表

[资源表](../../../src/gpu/core/resource_table.h)按设备代和记录类型分别使用 `caors::slot_map`。
引用只携带表域、槽位和代次，限于同一 Caors Runtime。表锁覆盖校验和取得强引用的全过程。
删除时先移出强引用并撤销槽位，再在锁外解除保活。底层记录在表项搬移时保持地址稳定。

[内部 Owner](../../../src/gpu/core/resource_owner.h)弱引用表。移动赋值先撤销目标旧身份，
设备先销毁时，残留 Owner 仍能安全重置。同一 Owner 的操作由调用方串行化。
这里验证的是记录寿命。真实后端还需在合法的销毁域执行清理，见下文 GRO28。

## 语义与候选 API

`buffer` 为唯一公开 Owner，`buffer_ref` 为非拥有身份，内部 record 保活 native resource。`empty()` 只表示本地空值。`device.contains(ref)` 为瞬时查询。实际操作原子验证并保活。候选 `device.create_buffer(desc) -> caors::result<buffer>`，`buffer.reset() noexcept`，`buffer.ref()`。不冻结编码位数。逻辑销毁拒绝旧 ref 新依赖，已有 view/bind group/recorded commands 继续有效。提交成功转移在途保活。失败所有权及实际 GPU 接纳边界遵守已确认 GSR10–14、17：仅原生提交前的本地校验失败保证保留命令，后端已消费则不得重提。后端拒绝仅在满足重试条件时允许重试。已接纳工作必须跟踪，接纳不明确进入安全故障处理。保活不冻结内容，不替代 barrier。内部引用可去重，具体实现待 benchmark。独立 lifetime control 仅研究，关闭与 release 竞争必须同步，不以 alive flag 代替。

## A04.6 Asset Version 与 GPU Resource 的保活边界

- Gneiss `asset::snapshot<T>` 保活 CPU 资产版本及其 CPU 依赖。不构成 GPU Resource Owner，也不保证 Device 生命周期。
- Granit Resource Record / View / Bind Group / Pipeline 依照 GRO13–21 建立 GPU 依赖保活。成功录制的命令保活其实际引用资源。成功提交时将保活关系转移至 Submission。
- Render Snapshot 保活渲染消费所需的固定 GPU Binding/Representation 版本，直到其 CPU 消费、录制及借用结束。该保活不代替 Submission 对已接纳 GPU 工作的保活。
- 同一资源被 Game View 与 Debug View 的不同 Submission 使用时，每个 Submission 都必须独立覆盖其实际使用区间。某个 View 的完成不得释放另一个仍在途 Submission 所需的资源。
- CPU Snapshot 释放、Render Snapshot 释放、GPU Completion、Presentation Release 和 Native Resource Reclamation 是不同事件。Presentation Release 不替代 GPU Completion。GPU Completion 也不意味着 CPU 借用或 Presentation Acquisition 已结束。
- 物理销毁由 Granit 在合法 Backend Domain 执行。Gneiss 不维护平行 Fence 或延迟销毁队列。

## GRO28 资源回收核对

| 对象 | 最后使用与释放条件 |
|---|---|
| 录制引用、原生命令池 | 未提交录制已丢弃或移交，CPU 借用已结束，所有实际使用池的提交均已安全结束。一个命令完成只解除本次占用。 |
| Buffer、Texture、View 及底层分配 | 逐项解除 Owner、依赖记录、录制和在途保活。覆盖全部使用队列后，在合法销毁域处理。公开 Ref 不承担保活。 |
| 暂存页和读回切片 | GPU 使用已安全结束，映射与 CPU 消费者不再借用。归还切片不代表物理页已释放。 |
| 呈现同步对象和旧交换链 | 每项按[取得与呈现](frame-presentation.md)核对实际呈现请求、未归还的取得资格和设备使用，不能与 Frame Slot 一起无条件复用。 |
| 回调上下文 | 对应外部交付已结束或证明不会再进入。回调仍可触及时，至少保留其需要的状态与代码。 |

[提交与退休](submission-retirement.md)的故障记录可以保活必要对象。历史观察者只保留结果及自身依赖。销毁队列容量不足时仍须保证已接纳对象有清理去向，不能在最后一个引用的析构中等待 GPU。
