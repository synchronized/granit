<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Granit contributors -->

# 从宿主采集 GPU 耗时

已有应用只需链接 `granit::gpu`。宿主负责设备推进、采集控制和消费。使用新头文件时
一起重编库与调用方，创建函数新增可选名称，检查结果的布局也有变化。

## 选择能力

| 能力 | 桌面 Vulkan | 浏览器 WebGPU |
|---|---|---|
| 原生标签 | 有 debug utils 入口时写入 | 编码器或当前通道 |
| Render / Compute 单通道耗时 | 队列支持有效时间戳时可用 | 协商 timestamp-query 成功后可用 |
| 自定义和执行区间计时 | 依设备能力 | 跳过，仍可写调试分组 |
| CPU Tracy 与完成样本曲线 | 宿主可选 | 无 Client，直接消费样本 |

`GRANIT_ENABLE_GPU_DEBUG_LABELS` 与 `GRANIT_ENABLE_GPU_PROFILING` 默认 ON，
由安装头传递。运行时默认停止。创建前设 `device_desc::request_timestamps=false`
可放弃计时。设备就绪后读 `profiling_capabilities()`，分别判断 render、compute、
encoder_scope 和 inside_pass。无法计时仍照常提交。Web 建议只开 passes。

独立桌面示例在[构建环境](build.md)中使用以下配置。

```powershell
cmake --preset windows-clang-release -B build/trace -DCAORS_PROFILING_BACKEND=TRACY -DCAORS_PROFILING_LEVEL=DETAILED -DTRACY_STATIC=OFF
cmake --build build/trace --target granit_profile_benchmark
```

宿主统一配置 Caors。需要埋点的目标私有链接 `caors::profiling`。共享部署让宿主和
插件加载同一 TracyClient 动态库，使用相同的 Caors 和 Tracy 配置。全静态单程序可选
`BUILD_SHARED_LIBS=OFF` 和 `TRACY_STATIC=ON`。关闭 CPU 采集使用
`CAORS_PROFILING_BACKEND=NONE`。无需将 Tracy 类型传给 Granit。

### 设备轮询与线程调度

启用 Tracy 和 `CAORS_PROFILING_LEVEL=DETAILED` 后，沿 `gpu.poll` 查看原生推进、
资源请求、录制清理、提交检查、退休和通知。各区间为包含子区间的墙钟时间，不要重复相加。
Vulkan 的 `gpu.vk.check_fence` 使用零超时。区分 `gpu.vk.reset_commands`、
`gpu.vk.destroy_commands` 和 `gpu.vk.release_uses`，后者可能触发图像或缓冲销毁。
`forward.try_take` 下可比较上传、阴影、天空和不透明准备。管线请求次数不等于
`gpu.vk.create_pipeline` 次数。请求模块时可比较 `gpu.shader.lookup` 与 `gpu.shader.copy`。

要区分线程实际执行与离开 CPU 的时间，宿主统一构建 Tracy Client 时显式设置
`TRACY_NO_SYSTEM_TRACING=OFF` 和 `TRACY_NO_CONTEXT_SWITCH=OFF`。需要等待栈时还应
设置 `TRACY_NO_CALLSTACK=OFF` 和 `TRACY_NO_WAIT_STACKS=OFF`，保留符号。检查客户端实际编译定义，预装 Client 需要相同配置。
Windows 内核事件采集通常需要给被测进程管理员权限。在时间线检查线程运行区间、
切换原因和就绪后等待调度的时间。缺少调度事件时，不能仅凭长区间推断驱动阻塞。
详见 [Tracy 手册](https://github.com/wolfpld/tracy/blob/v0.15.0/manual/tracy.tex)。

## 录制与消费

```cpp
// 设备协调线程开始。这里仅采物理通道，图和直接录制走同一入口。
auto started = device.start_profiling({true, false, false});
{
  GRANIT_GPU_SCOPE(encoder, "Shadow");
  GRANIT_GPU_MARKER(encoder, "Prepare");
  // 按原流程录制完整通道。
}
// 完成录制和提交，或归还放弃的命令。
if (started.ok()) {
  const bool stopped = device.stop_profiling(started.value());
  // false 表示当前没有匹配的采集。旧请求无法停止新一代。
  (void)stopped;
}
```

需要自定义区间时开启 custom，执行区间开启 executions。普通调用用
`encoder.debug_scope(name)` 和 `insert_debug_marker(name)`。区间严格嵌套，
独占录制器且不跨线程，关闭通道前先销毁通道内区间，finish 前结束所有区间。
标记无持续时间。宏在相关功能全部裁剪时不求值，运行时关闭仍可能求值。
创建资源、录制器、通道和命令时可传可选尾参数。使用 1–255 字节无内嵌零的 UTF-8，
无效名称省略。名称在调用中复制，命中共享资源时保留首次名称。

```cpp
// 在宿主循环外分配一次，避免占用 Web 的小栈。
std::vector<granit::gpu::profile_sample> buffer(256);
// 以下每轮执行一次。浏览器须交还事件循环。
instance.poll();
auto batch = device.collect_profiles(buffer);
for (std::size_t i = 0; i < batch.count; ++i) {
  const auto& sample = buffer[i];
  if (sample.duration && sample.kind == granit::gpu::profile_kind::render) {
    // 仅用于启用 Caors profiling 的宿主，横轴为发布时刻。
    CAORS_PROFILE_PLOT("GPU Render (ns)", sample.duration->count());
  }
}
```

控制和消费串行。单设备只允许一代处于采集中。停止不等待，旧结果可晚于新代到达。
按 capture、submission、execution、scope 和 parent 关联。duration 为空表示无效，
零纳秒有效。样本自有文本，可脱离设备保存。collect 消费已返回项，空输出不消费，
has_more 只描述此刻的就绪队列。示例见[安装消费者](../../tests/backends/common/lifecycle.cpp)。

渲染图按物理通道计时。同一条 `draw_opaque` 或 `draw_layer` 命令内，连续绘制的绑定组
逐槽相同时共用一个通道，切换管线仍可共用。绑定组改变后开启新通道并保留已有附件内容。
例如绑定顺序为 A、A、B、A 时，四次绘制对应三个渲染通道样本。

每设备最多 32 个录制块，每块 64 个区间，最多缓存 1024 条就绪结果。满池跳过，
满队列丢弃新结果。未饱和时 accepted_scopes 等于 pending_scopes、valid_samples
和 invalid_samples 之和。discarded_samples 与终态重叠。严格基准要独占采集，
停止并交接全部录制后继续推进和消费，直到 pending_scopes 和 ready_samples 同时为零。
核对每条预期身份，拒绝饱和、跳过、无效或丢失的批次。关停仍按原流程推进至排空。
