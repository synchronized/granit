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

## 039–040 从录制到提交

宿主线程创建录制器并提交命令。原生应用可把不同录制器独占移交给不同工作线程，
工作线程用事先取得的借用录制，结束后把命令移回宿主。设备、公开资源 Owner 和完成
观察者仍遵守各自的线程约束。Web 首版在同一宿主线程交错使用独立录制器，见
[平台基线](../build-platform.md)。

下例两个缓冲区至少 256 字节，源具有复制源和复制目标用途，目标具有复制目标用途。

```cpp
auto opened = device.create_command_encoder();
if (opened.failed()) return report(opened.error());
auto encoder = std::move(opened).value();
auto cleared = encoder.clear_buffer(src.ref(), 0, 256);
if (cleared.failed()) return report(cleared.error());
auto copied = encoder.copy_buffer(src.ref(), 0, dst.ref(), 0, 256);
if (copied.failed()) return report(copied.error());
auto finished = std::move(encoder).finish();
if (finished.failed()) return report(finished.error());
auto commands = std::move(finished).value();
auto receipt = device.default_queue().submit(commands);
```

- 创建、清零、复制和结束使用 `caors::result`。两个缓冲区必须不同，字节偏移和非零长度
  必须四字节对齐。提交时检查整个源范围，允许先录制读取，再提交初始化。
  两端借用在同一临界区校验并取得保活。失败时不记录该操作，已录制依赖在 Owner
  重置后继续有效。空录制不能结束为有效命令。`finish()` 无论成功失败都消耗录制器。
- 对有效命令，`submit_status::rejected_reusable` 保留原命令，修正队列等条件后可重试。
  `rejected_consumed` 没有可重试的命令，重复提交空对象也归入此类。
  `indeterminate` 由设备隔离保活，禁止重放。仅 `accepted` 提供 `receipt.observer`。
  用 `instance.poll()` 推进，分别检查单项 `status()` 和队列 `reached(point)`。
  接纳不能证明异步校验成功，见[提交与退休](submission-retirement.md)。
- 关闭后停止新增依赖，仍允许析构或重置未提交对象。`close_blocker::recording`
  提示宿主归还录制器和未提交命令。工作线程发布归还信号，宿主在推进中回收。
  [消费者](../../../tests/backends/common/lifecycle.cpp)演示双录制器反序提交与关闭归还。

### 已确认的直接录制方案

每个 Vulkan 录制器独占命令池和原生命令缓冲，直接编码清零、复制和保守的传输同步；
Web 在宿主线程直接使用 WebGPU 编码器。两端都不要求提交时重放逻辑命令。
提交前准备执行保活，按真实队列接纳结果移交。原生命令池复用与精细同步属于后续优化。
原生端对缓冲区的传输与计算读写使用保守同步，颜色附件按选定层和 mip 转换布局。

## 通道录制与提交检查

录制器一次只能打开一个通道。下例省略资源创建和提交，`check` 在错误时结束当前录制。

```cpp
check(encoder.begin_render_pass(color.ref(), gpu::attachment_load::clear));
check(encoder.draw(graphics.ref(), 3));
check(encoder.end_pass());
check(encoder.clear_buffer(storage.ref(), 0, 16));
check(encoder.begin_compute_pass());
check(encoder.dispatch(kernel.ref(), group.ref(), 1));
check(encoder.end_pass());
```

- 当前支持单层、单 mip 的 RGBA8、BGRA8 或 RGBA16Float 颜色附件，绘制管线须匹配实际格式。默认清除为透明黑，
  `load` 保留已有内容。不同视图按底层纹理的层与 mip 判断是否访问同一份内容。
  `begin_render_pass(view, load, inputs)` 可在开始时指定多组只读输入，
  包括缓冲区、单层连续多级采样视图和采样器。提交时按视图完整范围校验初始化，
  中间缺级时拒绝并保留命令，补齐后可重试。整个通道沿用这些组，每次绘制可切换
  [动态偏移](binding-pipeline.md#动态偏移与小常量)。拒绝同时采样和写入
  同一子资源。同一只读采样子资源可重复绑定，布局转换按子资源去重。图形管线布局必须与声明匹配。
  两端均以图像首行为顶部，裁剪空间正 Y 向上。
- 计算管线使用零组布局或第零组缓冲区绑定。前者调用 `encoder.dispatch(kernel.ref(), 1)`。
  检查布局、设备工作组上限和可写别名。
  存储缓冲区可能先读后写，要求整个绑定范围已初始化。分派本身不证明完整写入。
- 通道内不能复制或清零缓冲区。操作类型不符、重复结束或嵌套请求在编码前被拒绝。
  原生编码失败或通道未结束时不能生成有效命令。浏览器异步校验仍须查看提交结果。
- 每条命令保存访问范围和依赖。提交时从已接纳的范围开始，按录制顺序合并写入，
  检查读取。缺少初始化返回 `rejected_reusable` 和 `issue == gpu::submit_issue::uninitialized_read`。
  只有实际接纳才发布整条命令的候选范围。此前已接纳的其他命令不受本地拒绝影响。
  接纳不明或异步失败时隔离设备，不能据预测范围发布读取结果。

[消费者](../../../tests/backends/common/lifecycle.cpp)在释放原纹理后继续用视图录制，
在提交前释放视图、绑定组和管线。还覆盖跨提交补写、相邻范围合并及错误通道调用。
[故障注入](../../../tests/unit/gpu/mock/lifecycle_test.cpp)覆盖失败清理和重叠范围，
[提交测试](../../../tests/unit/gpu/mock/commands.inc)区分各类拒绝。

## 实现方向

Encoder 局部跟踪初始、内部、最终访问。Queue 按实际接纳顺序衔接状态，明确拒绝仅撤销未接纳部分的候选状态。已接纳部分不回滚，未知范围不得继续推演为确定状态。Texture 按 aspect/mip/layer 处理重叠。Buffer 首版可保守整资源同步。Usage 是创建许可，Access 是实际用途、读写模式及执行范围。初始化有效性独立。Render Graph 组织依赖，不维护第二套 Barrier 权威。One-shot 不妨碍内部 command pool 复用。

## GCR18–20、33 部分接纳与异步校验

按[提交与退休](submission-retirement.md)先确定原生操作的最小可判定范围。若后端只报告整批结果，不凭命令索引臆测成功前缀。只有多次独立调用或后端明确给出分项证据，才能拆分归属。

例：A 写入、B 读取、C 为后续独立命令。A 已接纳，B 明确未入队，C 尚未调用。保留 A 的执行记录和计划状态。撤销 B 的候选变化。C 仍归调用方。若 B 已被消费，重新录制 B。若 B 接纳不明，先隔离 B 可能改变的范围，重新判断 C 的依赖及队列可用性，不能重放 A。

校验错误异步到达时，预测的写入不能充当内容初始化证明。标记受影响内容和依赖结果不可用，停止发布相关读回或渲染结果。已经提交的依赖命令继续安全排空，尚未提交者按修正后的状态重验。无法准确归因时保守扩大失效范围。Render Graph 依据这一结果决定后续执行，不另设第二份队列状态。

WebGPU 设备侧校验错误可以使整次 submit 参数中的命令缓冲全部失效，调用方不能依据错误消息挑出其他命令再次提交。见 [WebGPU submit 算法](https://www.w3.org/TR/webgpu/#dom-gpuqueue-submit)。

## 几何裁剪

每次几何绘制可指定左上原点的像素矩形，录制时按颜色附件实际 mip 尺寸检查。
空范围、越界和加法溢出均拒绝，后续绘制仍可录制。省略裁剪恢复整个附件范围。
Vulkan 与 WebGPU 均逐次设置裁剪，清屏不受几何裁剪影响。

## 验收

并行录制反序提交、RAW/WAR/WAW、重叠 mip/layer、未初始化读取、本地拒绝状态不变、后端消费后报错不可重提、部分接纳安全跟踪、WebGPU 实际完成、普通提交不等待帧槽。具体访问摘要、pass 内限制及后端算法仍待验证。
