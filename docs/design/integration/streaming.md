<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Granit contributors -->

# 流式资源与驻留反馈

[目标设计](../README.md) · GSI。以下为重建契约，具体签名和实现以各任务验收为准。

## 需求与资源

- GSI01：继承 ASR01–48 的资产 Streaming 基础设计
- GSI02：GPU Resource 管理与 GPU Asset Residency 分离
- GSI03：Gneiss 保留 GPU Asset Manager
- GSI04：GPU Asset Manager 仅管理资产派生 GPU 表示
- GSI05：Granit 不依赖 Gneiss AssetManager
- GSI06：Granit 管理实际 GPU Allocation
- GSI07：Granit 管理 Transfer、Staging、Completion、Retirement
- GSI08：Gneiss 管理资产级 Demand、Priority、Eviction
- GSI09：GPU Asset Handle 与 Granit Resource Ref 分离
- GSI10：CPU Asset Residency 与 GPU Asset Residency 分离
- GSI11：GPU Asset Identity 具有明确 Device Scope
- GSI12：Content Revision 与 Representation Generation 分离

## 驻留与预算

- GSI13：Residency Revision 与 Binding Revision 分离
- GSI14：Device Epoch 独立表达
- GSI15：Texture 首版采用完整 Allocation、部分 Mip 上传
- GSI16：只发布连续合法采样范围
- GSI17：优先研究 Texture View 限制采样范围
- GSI18：Mip View 变化需验证 Shader 尺寸及 LOD 语义
- GSI19：实际 Binding 变化时发布新 Binding
- GSI20：Texture Mip Residency 不等于物理显存占用
- GSI21：真正降低 Texture Allocation 采用后续表示替换策略
- GSI22：首版不引入 Sparse / Virtual Texture
- GSI23：Mesh 支持独立及非连续 LOD Residency
- GSI24：Texture、Mesh、Audio 使用独立领域 Controller
- GSI25：共享 Chunk Service，不重复建立领域 Chunk Cache
- GSI26：Granit 不建立资产级 Streaming Manager
- GSI27：Granit 产生 Visibility / LOD Demand Feedback
- GSI28：Feedback 采用拥有型批量数据

## 反馈与回收

- GSI29：Feedback 包含必要 Scene / Revision 身份
- GSI30：Gneiss 验证反馈并映射到资产需求
- GSI31：Feedback 不等于必须执行的加载命令
- GSI32：多 View Demand 由领域 Controller 聚合
- GSI33：Desired、Target、Requested、Resident、Rendered 分离
- GSI34：实际容量与每帧业务调度预算分离
- GSI35：Granit GPU Core 不依赖 Game Frame 上传额度
- GSI36：原 RND21 数值作为可调配置而非固定契约
- GSI37：保留类型化 GPU Asset Builder
- GSI38：Builder 复用 Granit 通用资源创建及传输设施
- GSI39：CPU Prepare 与 GPU Preparation 分离
- GSI40：Publication Token 包含必要资源版本及 Device Epoch
- GSI41：过期结果不覆盖当前 GPU Asset
- GSI42：已接纳 GPU 工作必须安全排空
- GSI43：Device Lost 不默认使 CPU Asset 失效
- GSI44：Device 重建后根据持续需求恢复 GPU 表示
- GSI45：不重复实现 Granit Material、Pipeline、Geometry Service
- GSI46：不重复实现 Granit GPU Retirement 和 Staging
- GSI47：资产驱逐不强制失效仍合法的 Snapshot
- GSI48：GPU Asset 恢复及 Streaming 不阻塞普通游戏更新

## 实施边界

GPU Asset Manager 按 Device scope 管理资产派生表示。持续 handle 与固定 snapshot 分离。完整 texture allocation 下缩小 mip view 不释放物理显存。实际绑定变化发布新 binding，旧 snapshot 保活。Mesh LOD 可离散驻留。Feedback 按 scene incarnation、revision、资源关联验证，多 view 需求由 Gneiss 聚合。GPU builder 复用 Granit transfer、material、geometry。完成后校验 publication token，旧工作安全 drain。设备丢失后停止旧代接纳，保留仍有效的 CPU 版本与必要需求。首版允许安全退出。仅在宿主实际建立新设备后，才按持续需求重建表示。不承诺自动恢复。

## GSI11–20、27–48 从反馈到实际回收

1. Granit 输出拥有型反馈，能识别 Scene 代次、View 来源、所依据的场景版本及资源关联。Gneiss 校验映射和有效范围后更新该来源的贡献。迟到反馈不得覆盖同一来源的新结果。仅无关对象变化时可通过相关版本复核，不能省略实际关联校验。
2. 区分完整反馈、局部变化和本次没有反馈。未执行、被遮挡或已关闭的 View 含义不同。局部反馈只能更新声明范围。关闭明确撤销该来源，暂时无样本不能清空全局需求。过期与迟滞由领域策略控制。持续预加载和显式保留单独合并。
3. Texture 按有效来源所需的最小 first mip 聚合，Mesh 按合法 LOD 集合聚合。预算影响 Target，Requested 表示已发起的工作，Resident 只计合法可用范围，Rendered 记录本次真实选择。不能将反馈直接解释为每帧重新提交加载。
4. Gneiss 控制候选选择和发布。Granit 管物理分配、暂存、提交和退休。上传已完成后仍需检查资产内容、表示代次、请求有效性、实际可采样范围和设备代。旧操作不得写入复用后的新目标。
5. 逻辑驱逐只停止后续选择。已有读者继续使用其合法版本，实际分配释放后才归还对应物理额度。共享页上的切片复用和整页释放分别统计。不能将资产层估算与 Granit 同一物理分配重复相加。

### 可复现的边界示例

- Texture 的 mip 为 0–7，已发布 4–7。游戏 View 请求 2，调试 View 请求 0。若 mip 2 先完成而 3 缺失，仍只能发布 4–7。3 安全完成且范围校验通过后可发布 2–7。调试 View 退出后移除其贡献，游戏 View 仍需 2–7。缩小可采样范围不会释放完整纹理分配。
- 假设硬预算 100 MiB，已占 72 MiB，其中包含仍在使用的旧表示 24 MiB。替换需要新增独立分配 40 MiB，峰值至少 112 MiB，不能先扣旧表示算成 88 MiB 后接纳。若无其他可回收空间，应延期、按策略降低目标或明确失败。暂存预算另验。已有工作的回收与完成交付仍须推进。

由Gneiss Streaming管理需求策略。独立 Granit 验收使用模拟需求来源和真实资源消费者，不引入 Gneiss 依赖。

## 验收

验收包括视图尺寸与 LOD、上传完成、预算峰值、旧绑定保活、过期反馈、热更新与设备丢失。
独立消费者覆盖范围见 [M8 验收](../../records/acceptance.md#m8-独立消费者--gsigscgrp)。

## A04.6 Streaming Binding 与 Submission Retention

- GPU Asset Residency、Binding Revision、Render Snapshot Revision 与 GPU Submission Completion 是不同概念。
- Streaming 降级或 Hot Reload 发布新 Binding 后，旧 Binding 不再被新 Snapshot 选择，但已发布 Snapshot、Recorded Command 和在途 Submission 继续保活其实际使用版本。
- 多 View 的 Residency Demand 由 Gneiss 领域 Controller 聚合。GPU 资源实际使用与物理回收仍由 Granit 负责。某个 View 不再需要资源，不代表其他 View 或 Submission 已不再使用。
- Texture Mip View 缩小不等于物理 Allocation 释放。只有表示替换且旧表示满足所有 CPU/GPU 使用边界后，才可能回收旧 Allocation。
- Device Epoch 改变后，旧 GPU Representation 不得被新 Device 使用。CPU Asset Version 可按 AOM 契约继续保留，并根据持续需求重建 GPU 表示。

## 147 视图反馈

每个 View 持有独立的 `demand_source`，在接收侧保存从该来源取得的 `feedback_cursor`。
`full(view)` 返回全部可见对象的期望 LOD，包括已驻留项。空集合撤销该来源全部贡献。
`partial(view, ids)` 只替换指定对象，范围内缺项表示撤销。跳帧不发消息。
`close()` 返回终结消息，允许跨版本撤销。每个来源单线程顺序生成，批次可独立传递。

接收侧先按对象和场景版本复核资产映射，在即将更新贡献时调用 `accept(batch, scene)`。
仅接受当前场景最新已发布且与已应用进度一致的反馈。局部更新要求序号连续且基线相同，
丢包、换场景或换代后用完整集恢复。序号属于来源，关闭后永久拒绝迟到结果。
批次只保留身份、版本和数值，释放 View 即可交还快照槽。跨来源聚合留给 Gneiss。
