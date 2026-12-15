<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Granit contributors -->

# 渲染图

[目标设计](../README.md) · GRG。以下为重建契约，具体签名和实现以各任务验收为准。

## 100–102 从导入资源开始

从 `GranitGPU` 包链接静态目标 `granit::render_graph`，它公开依赖 `granit::gpu`。
包含 `<granit/render_graph/graph.h>`。下例省略错误分支，
两个外部缓冲区由宿主持有。声明读写只描述依赖，实际复制将在录制阶段指定。

```cpp
namespace rg = granit::render_graph;
namespace gpu = granit::gpu;
rg::builder b;
auto src = b.import_buffer("src", 256, gpu::buffer_usage::copy_src).value();
auto usage = gpu::buffer_usage::copy_dst | gpu::buffer_usage::copy_src;
auto dst = b.import_buffer("dst", 256, usage).value();
auto copy = b.add_pass("copy").value();
if (b.read(copy, src.initial()).failed()) return;
auto written = b.write(copy, dst.initial(), rg::write_mode::discard).value();
auto consume = b.add_pass("consume").value();
if (b.read(consume, written).failed()) return;
auto definition = std::move(b).finish().value();

rg::binding inputs[] = {{src, from.ref()}, {dst, to.ref()}};
if (definition.validate_imports(device, inputs).failed()) return;
```

- builder 单线程构建，复制名字，槽和 Pass 分别要求非空、无内嵌零且名称唯一。
  每个 Pass 至少有一次访问。成功冻结后只读，旧 builder 拒绝继续使用。
  标识仅在所属定义中有效，不能借其他图中相同的位置访问资源。
- 槽的初始版本代表外部输入。写必须从当前末版派生，保留写需要旧内容，
  丢弃写不保证初始化。允许其他 Pass 读取旧版本，后续编译据此建立反依赖。
  同一 Pass 对同一资源只声明一次，读改写使用 preserve。注册顺序不决定执行顺序。
- 每次准备时传入完整绑定表，顺序任意。缓冲区至少满足字节数，纹理尺寸、层数、
  mip 和格式精确匹配，用途可为超集。拒绝缺失、重复、跨图、跨设备、过期及别名。
  检查仅在调用期借用，不能代替录制时重新解析和提交时的初始化校验。
  宿主按设备线程约定保活资源，直至命令取得实际引用。预检不录制或提交工作。
- 定义和导入校验错误通过 `caors::result<T, rg::issue>` 返回，失败不发布新版本。
  构建阶段的标准容器分配沿用宿主异常配置。此阶段不提供编译计划与执行器。

## 定义与资源

- GRG01：Definition、Compiled Plan、Execution 分离
- GRG02：Compiled Plan 不可变
- GRG03：允许动态构建及一次性执行
- GRG04：Plan 复用验证兼容条件
- GRG05：显式逻辑 Resource Version
- GRG06：逻辑版本不等于物理资源
- GRG07：数据依赖不默认由注册顺序决定
- GRG08：区分保留和丢弃旧内容的写入
- GRG09：Discard 不证明完整初始化
- GRG10：支持 Range/Subresource Access
- GRG11：Imported Resource 通过 Execution Slot 绑定
- GRG12：Transient Resource 由 Execution 管理

## 依赖和编译

- GRG13：跨帧 Persistent Resource 默认外部拥有
- GRG14：Export 明确输出及所有权
- GRG15：Owner 交付不等于 GPU Ready
- GRG16：Setup 与 Record 分离
- GRG17：不强制 Pass 虚基类
- GRG18：首版无全局 Pass Registry
- GRG19：复用 Caors Callable/Erased Storage
- GRG20：实际访问符合声明
- GRG21：Bindless 遵守 GBP 保守访问契约
- GRG22：明确编译分析阶段
- GRG23：不强制分析阶段插件化
- GRG24：数据依赖与顺序依赖分离
- GRG25：必要输出及显式副作用为裁剪根
- GRG26：顺序约束不默认阻止裁剪
- GRG27：确定性拓扑排序
- GRG28：首版独立临时分配

## 执行与失败

- GRG29：兼容 GPU Resource Pooling
- GRG30：Memory Aliasing 后续优化
- GRG31：Aliasing 满足真实执行及同步条件
- GRG32：区分逻辑、录制、GPU 执行寿命
- GRG33：与 RHI 共享 Access 契约
- GRG34：无第二套 Barrier 权威状态
- GRG35：CPU Recording DAG 与 GPU DAG 分离
- GRG36：可选 Caors Jobs 录制
- GRG37：不机械映射 GPU 依赖为 CPU 依赖
- GRG38：首版串行录制统一提交
- GRG39：Pass 默认不自行 Submit
- GRG40：提交前失败丢弃未提交工作
- GRG41：不回滚已接纳 GPU 工作
- GRG42：退役手动回收 Graph Recorder
- GRG43：不强制 Presentation Frame
- GRG44：Execute 便利接口复用统一 Submission

## 实施

Normalize → Validate → Dependencies → Cull → Schedule → Lifetime → Allocation → Access → Freeze。执行绑定实际资源，准备全部必要 Pass，录制并验证后统一提交。Export 转移 owner 或写入外部资源。Presentation/Readback 各自遵守完成契约。退役 serial_graph 聚合生命周期、手动 recorder 回收和强绑定 frame slot。保留 RAW/WAR/WAW、裁剪及确定性排序思想。

## A04.7 Render Graph 与 Presentation 解耦

Render Graph Execution 不强制绑定 Window、Swapchain 或 Presentation Frame。一个 Render Graph Execution 可以服务离屏目标。Presentation 是由对应 View / 宿主目标按自身 Acquisition 与完成契约接入的输出路径。不同 View 可执行独立 Graph Execution，也可在资源依赖和录制/提交约束允许时共享已准备的执行数据。不得仅因共享 Render Snapshot 就推断必须共享同一 Graph Execution 或 Frame Context。

## GRG20–41 访问事实与失败传播

| 时点 | 责任方 | 复用与失效条件 |
|---|---|---|
| 图编译 | Graph 根据声明范围、版本、读写及副作用建立依赖和裁剪结果 | 可复用拓扑与约束，不能固化某次队列的最终状态、临时分配地址或 Canvas 当前纹理。 |
| 执行准备 | Execution 为导入槽绑定实际资源，核验设备代、用途、范围、格式、采样数和初始内容需求 | 若两个槽实际别名而计划假定独立，须重建相关依赖或拒绝执行。仅改变兼容资源身份时重新绑定并检查访问。 |
| 录制 | Pass 使用获准范围，Encoder 生成实际访问摘要 | 未声明访问须诊断。动态索引无法精确推导时使用已验证的保守覆盖，无法安全覆盖则拒绝。 |
| 提交 | GPU Core 按真实提交顺序衔接状态，由后端落实同步 | 图的拓扑不代表跨队列同步。首版按既定串行路径执行，涉及跨队列时须有真实同步依据，否则拒绝该路径。 |

示例：Pass A 只写 mip 0，Pass B 读取 mip 1。若其余层无有效初始内容，应拒绝该读取，不能从 Discard 或整张纹理的身份推断全部初始化。若 A 已接纳而后续提交失败，保留 A 的记录，按[录制与状态](../gpu/command-recording.md)隔离未确定的写入，不能回滚 A 或发布无效结果。下次执行即使复用同一计划，也须依据本次导入内容与队列事实重新校验。
