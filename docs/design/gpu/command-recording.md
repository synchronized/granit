<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Granit contributors -->

# 命令录制与资源状态

[目标设计](../README.md) · GCR。以下为重建契约，具体签名和实现以各任务验收为准。

## 录制与命令

- GCR01：Command Encoder 与 Command Buffer 分离
- GCR02：Encoder 独占可变录制
- GCR03：Command Buffer 默认 Move-only、One-shot
- GCR04：按接纳范围转移执行保活，已被后端消费的命令不得重提
- GCR05：公开对象寿命与原生命令存储复用分离
- GCR06：多 Encoder 并行录制作为目标能力
- GCR07：不支持同一 Encoder 无约束并发修改
- GCR08：Queue 接纳具有明确提交顺序
- GCR09：Resource Usage 与实际 Access 分离
- GCR10：Resource State 与 Barrier 分离
- GCR11：上层表达逻辑访问，Backend 实现同步
- GCR12：不强制公开 Vulkan 专属 Barrier 语义

## 访问声明与提交

- GCR13：Access 包含用途、模式及必要执行范围
- GCR14：非法 Access 组合必须拒绝
- GCR15：Encoder-local 与 Queue State 分离
- GCR16：录制不直接修改 Queue 全局状态
- GCR17：Command Buffer 保存初始及最终访问摘要
- GCR18：提交时衔接实际 Queue State
- GCR19：Scheduled State 与 Completed Point 分离
- GCR20：Backend 接纳后才提交 Scheduled State
- GCR21：Texture 支持 Subresource Range
- GCR22：必须正确处理访问范围重叠
- GCR23：Buffer API 支持 Range 表达
- GCR24：首版允许保守的整个 Buffer 同步
- GCR25：Content Validity 与 Resource State 分离
- GCR26：资源保活不替代访问同步
- GCR27：Render Graph 不作为 RHI 必需前提
- GCR28：Render Graph 与 RHI 共享访问契约

## 内容与状态

- GCR29：避免两套独立 Barrier 权威状态
- GCR30：预编译 Access Plan 作为后续优化
- GCR31：普通 Submit 不依赖 Frame Slot 等待
- GCR32：WebGPU 提供真实 GPU Completion 边界
- GCR33：Batch Submit 明确处理部分接纳
- GCR34：多线程及精细同步优化按实际验收推进

## 039–041 调用侧草案

以下是待验证的调用方式，尚未提供这些入口。示例假定 `device`、`queue`、源和目标
缓冲区已取得，源范围已初始化。两个缓冲区分别有复制源和复制目标用途。

```cpp
auto opened = device.create_command_encoder();
if (opened.failed()) return report(opened.error());
auto encoder = std::move(opened).value();

auto copied = encoder.copy_buffer(src.ref(), 0, dst.ref(), 0, 256);
if (copied.failed()) return report(copied.error());
auto finished = std::move(encoder).finish();
if (finished.failed()) return report(finished.error());
auto commands = std::move(finished).value();

auto receipt = queue.submit(commands);
```

- 创建、复制和结束使用 `caors::result`。创建和提交在宿主线程执行。原生应用可将
  独占的 Encoder 移交工作线程，完成后把命令移回宿主。借用在移交前取得。
  设备控制、公开资源 Owner 和完成观察者仍遵守各自的线程约束。
  Web 首版在同一宿主线程交错推进多个独立 Encoder，见[平台基线](../build-platform.md)。
- 复制时检查设备、代数、用途、偏移、非零范围和对齐，取得两端保活后才记录。
  任何一端失败都不能留下半条命令。已记录的依赖不因原 Owner 重置而丢失。
  新操作重新校验借用。关闭后停止新增依赖，允许放弃录制和归还未提交工作。
- `finish()` 消耗 Encoder。提交使用可修改的命令对象，调用后按
  [接纳证据](submission-retirement.md)检查命令是否仍可用、执行是否可观察。
  本地拒绝保留原命令。后端已消费的命令置空，接纳不明时由设备隔离执行保活。
  不能只按错误码决定重试。
- 验收需覆盖两个 Encoder 并行录制、逆序提交、录制中重置 Owner、关闭与最后一次归还
  竞争、跨设备与旧代借用、提前放弃和本地拒绝后重试。关闭状态应能指出未归还的录制，
  工作线程放弃录制不得导致宿主专属的清理在错误线程发生。

### 原生执行位置待定

两条路径均在实际接纳顺序确定后衔接首次访问，保持 Encoder 局部状态独立。

| 方案 | 录制时 | 提交前 | 需要验证 |
| --- | --- | --- | --- |
| 各后端直接编码 | 原生工作线程独占命令池的使用权，Web 在宿主编码 | 衔接跨命令状态，保留已录制的主体 | 原生命令池移交、前置同步、失败归还与线程亲和销毁 |
| 先保存逻辑命令 | 各 Encoder 记录参数、依赖和访问摘要 | 宿主按实际顺序生成原生命令 | 额外存储、宿主串行耗时、延后报告后端错误的影响 |

比较相同命令量下的录制时间、宿主提交时间、峰值存储和关闭排空。
不能以单线程 Web 的结果推断原生多线程收益。

## 实现方向

Encoder 局部跟踪初始、内部、最终访问。Queue 按实际接纳顺序衔接状态，明确拒绝仅撤销未接纳部分的候选状态。已接纳部分不回滚，未知范围不得继续推演为确定状态。Texture 按 aspect/mip/layer 处理重叠。Buffer 首版可保守整资源同步。Usage 是创建许可，Access 是实际用途、读写模式及执行范围。初始化有效性独立。Render Graph 组织依赖，不维护第二套 Barrier 权威。One-shot 不妨碍内部 command pool 复用。

## GCR18–20、33 部分接纳与异步校验

按[提交与退休](submission-retirement.md)先确定原生操作的最小可判定范围。若后端只报告整批结果，不凭命令索引臆测成功前缀。只有多次独立调用或后端明确给出分项证据，才能拆分归属。

例：A 写入、B 读取、C 为后续独立命令。A 已接纳，B 明确未入队，C 尚未调用。保留 A 的执行记录和计划状态。撤销 B 的候选变化。C 仍归调用方。若 B 已被消费，重新录制 B。若 B 接纳不明，先隔离 B 可能改变的范围，重新判断 C 的依赖及队列可用性，不能重放 A。

校验错误异步到达时，预测的写入不能充当内容初始化证明。标记受影响内容和依赖结果不可用，停止发布相关读回或渲染结果。已经提交的依赖命令继续安全排空，尚未提交者按修正后的状态重验。无法准确归因时保守扩大失效范围。Render Graph 依据这一结果决定后续执行，不另设第二份队列状态。

WebGPU 设备侧校验错误可以使整次 submit 参数中的命令缓冲全部失效，调用方不能依据错误消息挑出其他命令再次提交。见 [WebGPU submit 算法](https://www.w3.org/TR/webgpu/#dom-gpuqueue-submit)。

## 验收

并行录制反序提交、RAW/WAR/WAW、重叠 mip/layer、未初始化读取、本地拒绝状态不变、后端消费后报错不可重提、部分接纳安全跟踪、WebGPU 实际完成、普通提交不等待帧槽。具体访问摘要、pass 内限制及后端算法仍待验证。
