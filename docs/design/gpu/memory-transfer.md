<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Granit contributors -->

# 内存、上传与回读

[目标设计](../README.md) · GMT。以下为重建契约，具体签名和实现以各任务验收为准。

070–078 的调用示例、接入状态和失败处理见[传输公共 API](transfer-api.md)。

## 分配与资源

- GMT01：GPU Resource 与内部 Allocation 职责分离
- GMT02：首版不强制公开 GPU Heap
- GMT03：Backend 自主选择实际分配策略
- GMT04：Memory Intent 表达预期访问方式
- GMT05：不假设所有 Backend 具有相同内存模型
- GMT06：区分 Resource、Staging、Readback 预算
- GMT07：预算与实际 Backing Allocation 寿命关联。Pool Backing 只计一次，内部 Slice 复用不归还实际分配预算。Page Trim 由领域策略决定，实际释放才归还
- GMT08：区分逻辑、估算及实际物理内存统计。未知不得填零，CPU/GPU 共享物理内存不得简单相加。Pool、逻辑子分配、在途保活等重叠指标不直接求和。
- GMT09：Granit 不负责游戏资产驱逐策略
- GMT10：首版 Staging 优先采用 Page Pool
- GMT11：Ring Buffer 作为后续优化
- GMT12：支持独立大块 Staging Allocation

## 暂存与传输

- GMT13：Staging Page 由实际在途工作保活
- GMT14：Upload Batch 作为 Transfer Work 构建设施
- GMT15：Transfer Work 进入统一 Queue Ordering
- GMT16：Upload 不绕过 Resource State Tracking
- GMT17：Span 输入不要求调用后继续保活源数据
- GMT18：支持拥有型 Shared Byte Buffer 输入
- GMT19：不承诺跨 Backend 零拷贝上传
- GMT20：Source Consumed 与 GPU Completion 分离
- GMT21：GPU Completion 与 Upload Success 分离
- GMT22：Upload Success 与 Asset Publication 分离
- GMT23：保留 Batch 字节及操作数限制
- GMT24：增加全局 Staging 及 Submission 接纳限制
- GMT25：预算不足不阻塞普通提交。Streaming 有界接纳，保留必要普通渲染、Completion 与 Retirement 路径，不保证底层资源不足时渲染必然成功
- GMT26：异步容量等待通过可选 Integration 实现
- GMT27：Texture Region 与 Data Layout 分离
- GMT28：Backend 负责必要的复制布局转换

## 预算与回收

- GMT29：验证格式、范围、对齐及整数溢出
- GMT30：Mapping 采用明确的拥有型 Lease
- GMT31：Mapping 不默认具有事务回滚语义
- GMT32：Readback Operation 与 Submission 分离
- GMT33：GPU 完成不自动表示 CPU Readback Ready
- GMT34：Readback 默认交付拥有型 CPU 数据
- GMT35：Readback 零拷贝作为后续优化
- GMT36：Granit Transfer Service 不依赖 AssetManager。提供合法接纳结果及容量信息，不反向依赖 Gneiss。Source Consumed 仅解除本次操作保活，取消观察不提前释放 Staging
- GMT37：Gneiss 负责 Mip / LOD 发布及驱逐策略
- GMT38：已接纳上传取消后仍安全排空

## 基础上传与回读

044–045 在命令录制器内构建传输。缓冲区输入可以是 `std::span<const std::byte>`
或 `caors::shared_byte_buffer`。成功录制就已复制输入。目标需要复制目标用途，
回读源需要复制源用途。缓冲区字节偏移和非零长度均为四的倍数。

```cpp
check(encoder.upload_buffer(buffer.ref(), 0, bytes));
check(encoder.read_buffer(buffer.ref(), 0, bytes.size()));
auto commands = std::move(encoder).finish().value();
auto receipt = queue.submit(commands);
```

示例假设 `bytes` 为字节视图，已检查录制与结束结果。每条命令至多一次回读。
纹理使用 `encoder.read_texture(view.ref())`，要求具备复制源用途、单层、单 mip 且已初始化的颜色纹理视图。
接纳后保存 `receipt.download`。放弃观察不撤回工作。后续宿主事件中分别观察提交和回读。

```cpp
instance.poll();
auto result = download.status();
if (!result) return;
if (result->failed()) return report(result->error());
auto data = result->value();
consume(data.bytes.view(), data.width, data.height);
```

`status()` 可重复读取。提交完成、连续成功前缀和映射分别判断。
生产失败、设备丢失或映射失败时不交付尚未发布的数据。
缓冲区宽高为零，纹理按源格式返回连续 RGBA8、BGRA8 或 RGBA16Float 行，首行对应图像上方。CPU 数据在设备关闭后仍有效。
Vulkan 使用主机可见暂存、显式刷新和失效操作，WebGPU 在队列完成后异步映射。
两端均剥离纹理暂存的行尾填充。上传使用[暂存页](transfer-api.md#071072-预算池和接纳)，回读仍按操作单独分配。

## 实现与验收

Page Pool 支持独立批次和大块分配。页大小及算法待测。Span 成功接纳后不借用原始数据。shared_byte_buffer 可延迟复制，源消费后释放，staging 保留至安全完成。预算区分池物理保留和可复用空间，避免重复统计。Mapping 显式 commit 报告 flush 失败，析构安全清理，不承诺撤销写入。Readback 在 GPU 完成后仍需 CPU mapping/invalidate，默认复制到拥有型 CPU 数据并保留布局。测试预算耗尽、取消、布局溢出、提交失败、源寿命、回读结果寿命及跨后端完成。流式配额见[传输接纳](transfer-api.md#076078-回读接纳和多级上传)，池大小仍需按真实负载调优。验收 Slice 复用与实际 Page Trim 分离、取消观察、部分 Mip 不减少完整分配、Streaming 耗尽时必要清理仍推进

## C01 物理归属

GPU Transfer 物理归 gpu/，具体子目录及 Target 留 C02/C03。

## GMT 失败与局部回收

按[提交与退休](submission-retirement.md)区分未调用、已接纳和不明范围。提交前复制已完成即可解除本次源借用。延迟复制仍保留真实 backing。暂存切片仅在对应使用安全结束后复用。部分批次失败不能归还整个页。读回必须同时满足生产结果有效、GPU 使用完成、映射及必要的缓存同步成功，才可发布数据。取消观察或设备丢失后仍须结清映射与外部回调。
