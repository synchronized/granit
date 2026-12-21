<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Granit contributors -->

# 场景同步与快照

[目标设计](../README.md) · GSC。以下为重建契约，具体签名和实现以各任务验收为准。

## 120–122 几何与网格

从 `GranitGPU` 的 `rendering` 组件链接静态目标 `granit::rendering`，包含
`<granit/rendering/geometry.h>`。下例把宿主已经上传的顶点与 16 位索引放在同一个
缓冲区中，创建时指定 `vertex | index | copy_dst`。示例省略创建错误处理。

```cpp
namespace rd = granit::rendering;
auto data = rd::geometry_buffer::adopt(device, std::move(buffer)).value();
rd::vertex_stream streams[] = {{data, 0, 12}};
rd::vertex_attribute attrs[] = {{0, 0, 0, rd::vertex_format::float3}};
rd::index_stream indices{data, 48, 6, rd::index_format::uint16};
auto quad = rd::geometry::create(device, 4, streams, attrs, indices).value();
rd::primitive parts[] = {{quad, 0, 3, 0}, {quad, 3, 3, 1}};
auto mesh = rd::mesh::create(device, parts, 2).value();
```

- `adopt` 在设备线程核对归属和用途，成功才移交唯一 GPU Owner。多个几何可共享
  一份存储的不同范围。复制几何或网格只共享不可变描述和资源所有者，不复制 GPU 数据。
  最后一个持有者释放时撤销公开引用，已录制命令按 GPU 契约继续保活。
- 顶点属性指定位置、流编号、流内字节偏移和格式。流起点与步长按四字节对齐。
  范围按最后一个顶点的实际属性末端检查。索引按 16 或 32 位元素对齐。
- Primitive 的起点和数量以索引元素计，无索引时以顶点计。材质槽为网格内从零
  开始的编号。构建检查元素范围和槽位，实际索引值由上传方保证在顶点范围内。
  网格不读取 GPU 内容，不冻结缓冲区字节。材质版本和绘制兼容性由后续绑定阶段检查。

## 131–138 增量、快照与可见性

安装包使用 `find_package(GranitGPU CONFIG REQUIRED COMPONENTS rendering)`，
链接 `granit::rendering` 并包含 `<granit/rendering/scene.h>`。示例省略错误处理。
`frustum` 为六个平面朝内的 Caors 视锥，包围体和视点都使用世界坐标。

```cpp
namespace rd = granit::rendering;
rd::scene world(2); // 同时保留两份完整快照
rd::object item;
item.bounds = caors::math::sphere{{0, 0, -5}, 1};
item.levels = {{0, std::nullopt}, {10, mesh}};
item.materials = {surface};
auto ids = world.replace({1, 0}, std::span(&item, 1)).value();
auto first = world.publish().value();
rd::visibility visible;
if (visible.consume(first, frustum, {0, 0, 0}).failed()) return;
item.levels[0].resident = mesh;
rd::change updates[] = {{rd::operation::update, ids[0], item}};
if (world.apply({1, 1}, updates).failed()) return;
auto second = world.publish();
```

- 单控制线程安装新基线和增量。宿主提供 Epoch 和 Sequence，首份基线的 Epoch
  非零。替换要求更大 Epoch，返回与输入同序的新身份。增量必须紧随已应用序号，
  只返回新增身份。同批不能重复修改同一对象。失败保留原基线和已应用进度。
- 快照按发布修订固定内容和依赖，不保留外部输入借用。容量按同时存活的完整版本计，
  同一版本的多个读者共享计费。满时只重试发布，已接纳的增量不重放。统计为快照
  自有的逻辑字节，几何、材质及 GPU 分配独立计费。
- 每个 `visibility` 独立持有快照。视锥外剔除，触边保留。LOD 按到世界包围体中心的距离选择，
  首级从零开始，阈值严格递增。优先选目标级或更粗的驻留级，再尝试更细级。
  无可用级时只报告需求。宿主负责加载和提交下一次替换，绘制前仍需复核设备归属。

## 139–141 绘制包、排序与实例数据

包含 `<granit/rendering/draw.h>`。每个有可用驻留级的可见图元形成一个拥有型包，
复制世界变换并保活几何和材质版本。调用方按本次绘制语义提供排序键。

```cpp
auto draws = rd::draw_list::collect(device, visible).value();
std::vector<std::optional<std::uint64_t>> keys(draws.packets().size());
// 只为允许重排的区间填写键，其余保持原位置。
if (draws.sort(keys).failed()) return;
// 每条记录 80 字节，矩阵从偏移零开始，单次绑定最多 128 条。
rd::instance_layout layout{80, 0, 80 * 128, rd::matrix_order::rows};
auto groups = draws.batches(layout).value();
for (auto batch : groups) {
  auto bytes = draws.pack_instances(layout, batch).value();
  // 将 bytes 上传到该批绑定范围，使用 batch.count 个实例绘制。
}
```

相同键保持原顺序，空键隔断重排。分批不改变顺序，仅合并相邻且几何版本、
绘制范围和实际材质绑定一致的图元。分批结果只适用于相同绘制条件，使用方仍须
复核管线。可直接给出最大实例数，也可按字节预算除以步长向下取整。预算需结合
设备的 Storage 绑定上限设置，不足一条记录时分批失败。排序后须重新取得批次。

矩阵默认按列写入四个 float4。入口读取四行时选择 `matrix_order::rows`。
步长和矩阵起点按 16 字节对齐，填充清零。省略批次时打包整个列表。
指定批次时只打包该非空范围，越界或超过预算即失败。每批首实例为零，
`batch.first` 仅用于定位 CPU 包。共用缓冲区时，按设备对齐要求设置绑定起点，
着色器只使用批内索引。

## 场景与几何

- GSC01：Granit 不实现第二套通用游戏 ECS
- GSC02：Render Scene 是派生渲染状态
- GSC03：首版直接支持 Retained Render Scene
- GSC04：支持增量更新及全量重建
- GSC05：Retained Scene + Immutable Snapshot 为正式基础架构
- GSC06：完整输入与增量输入共享 Scene Publication 契约
- GSC07：不管理游戏 Transform Hierarchy
- GSC08：不依赖 EnTT Entity
- GSC09：Geometry 与 Draw 分离
- GSC10：Mesh 支持多个 Primitive
- GSC11：Primitive 表达 Geometry Draw Range
- GSC12：Geometry 内部保活 Buffer
- GSC13：支持共享 Buffer Range
- GSC14：不强制全局 Geometry Pool
- GSC15：Geometry 迁移版本发布
- GSC16：Render Object Identity 独立于 Entity
- GSC17：校验 Scene 归属及 Generation
- GSC18：Snapshot Index 与持久 ID 分离
- GSC19：GPU Object Index 非游戏身份
- GSC20：Picking 验证 Generation

## 同步与快照

- GSC21：批量增量更新。独立于 World Transaction。优先强失败保证，不要求复制整个 Scene。若部分修改失败则明确标记基线失效，拒绝后续普通增量并 Full Sync。仅发布完整合法 Snapshot。已发布 Snapshot 按实际依赖独立保活。接纳或验证失败不推进已应用 Sequence。强保证失败可按契约重试。新基线拒绝旧 Epoch Packet。
- GSC22：明确 Control Domain
- GSC23：可从权威数据重建
- GSC24：不可变不强制完整复制
- GSC25：Snapshot 保活渲染依赖。有界保留完整 Snapshot，尚未接纳者可按策略替换。不得任意跳过增量 Packet，已接纳 Recording/Submission 按实际寿命保活
- GSC26：View 与 Snapshot 分离
- GSC27：多 View 共享 Snapshot。共享 Backing 不重复计费，View-local 资源与寿命独立
- GSC28：Visibility 独立于 PBR
- GSC29：保留 Frustum Culling 与 Visible List
- GSC30：首版 Sphere/AABB
- GSC31：允许 Linear Scan
- GSC32：空间索引按性能引入
- GSC33：Desired 与 Resident LOD 分离
- GSC34：Granit 输出 LOD Demand
- GSC35：Gneiss 管 Streaming/Residency
- GSC36：Draw 选择合法 Resident Geometry

## 可见性与绘制

- GSC37：Draw Packet 为中间数据
- GSC38：不实时查询 ECS
- GSC39：执行数据保活资源
- GSC40：Sorting/Batching/Instancing 分离
- GSC41：最终 Sort Key 由渲染任务生成
- GSC42：Instancing 非 Mesh 固定属性
- GSC43：GPU Scene 与 CPU Scene 分离
- GSC44：GPU Driven 渐进扩展
- GSC45：Portable 不强制 Bindless/GPU Driven
- GSC46：退役旧 Scene PBR/Serial Graph 适配
- GSC47：Scene 不依赖具体 PBR
- GSC48：不负责游戏场景持久化
- GSC49：原 Gneiss 通用 Scene 职责下沉
- GSC50：Gneiss 不再维护重复完整 Render World Storage
- GSC51：保留 Extraction 与 World Integration
- GSC52：Entity/Render Object Mapping 归 Gneiss
- GSC53：Sync Packet/Epoch/Sequence/恢复归 Gneiss
- GSC54：Full Sync Snapshot 与 Immutable Render Snapshot 分离
- GSC55：首版允许完整复制
- GSC56：COW/共享 Page 为内部优化
- GSC57：不强制继承 EnTT Registry
- GSC58：资源关联支持 Residency 降级替换
- GSC59：旧 Snapshot 与 Submission 保活实际版本
- GSC60：原 RND 按职责迁移而非整体废弃

## 实施与边界

首版直接实现 retained scene、批量增量更新、全量重建、固定 revision 的拥有型 snapshot（B02：不自动冻结外部 GPU 资源字节，GRO22/23 仍适用）。内部可完整复制。后续 COW、空间索引、GPU Scene 按测量推进。Gneiss bridge 拥有 scene 关联、代理映射、同步恢复及资产需求。不再持有第二套完整渲染 Registry。Full Sync Snapshot 用于初始化/恢复，Render Snapshot 用于渲染消费。Geometry/Material 实际版本由 scene/snapshot/recording/submission 分阶段保活。降级时更新关联，旧版本自然退休。

[scene](../../../include/granit/rendering/scene.h) 用 `replace` 安装更高 Epoch 的完整基线，
用 `apply` 原子提交下一批创建、更新和移除，最后用 `publish` 取得拥有型快照。
发布槽满时已应用的进度仍然有效。释放旧读者后重试发布，不能重复应用同一批变化。

## GSC21–27 同步推进与快照背压

World 保存游戏状态。Gneiss Bridge 只保存提取、映射、版本比较、需求和恢复所需信息。Granit 保留绘制所需的派生数据。Bridge 不长期镜像第二套几何、可见集或完整 Render Registry。Full Sync 是恢复输入，Immutable Snapshot 是渲染输出，二者分别计入容量。

| 事件 | 同步基线 | 渲染端可见结果 |
|---|---|---|
| 增量应用前拒绝或强保证失败 | 已应用 Sequence 不变。原输入仍有效时允许重试。 | 旧快照不变。 |
| 应用中断且无法恢复原状态 | 标记基线失效，拒绝普通后继增量，通知 Bridge 重建。 | 不发布部分场景。旧快照在依赖仍有效时可继续消费。 |
| 增量已完整应用，发布槽满或构建快照失败 | 保留已应用进度，不能重放已生效的结构命令。 | 发布版本不变。按容量稍后从完整状态生成新快照。 |
| 新 Epoch 的全量输入验证并安装 | 以明确截点建立基线，按新 Epoch 顺序处理截点之后的变更，拒绝旧包。 | 只发布一致的完整版本，旧读者独立结束。 |

已应用 Sequence、已发布 Snapshot Revision 和每个 View 的消费进度独立。若实现选择应用与发布一起提交，则两者都未生效时才能按未应用重试。发布失败不产生虚假的消费确认。已发布快照不含来自可变 ECS 的借用。

容量控制覆盖待发布、已发布且仍被读者持有、正在构造的完整版本。共享分配计一次，记录持有者及峰值。预算不足先停止新增快照或合并未接纳的完整帧请求，必要时向同步入口施加背压。先保证必要清理继续运行。不能跳过结构增量、覆盖在用槽位或强制撤销已交付引用。慢速 View 可在合法边界主动释放旧引用，恢复时选取最新完整版本。没有可用容量时允许报告停滞，不保证无限进度。

首版可用一次完整复制服务多个 View，按实际复制字节、峰值、持有时间和发布成本决定是否改用共享页。快照固定的是所选版本。对外部可写数据仍须执行[材质发布](material.md)和资源访问约束。

## GSC26–27 消费者验收补充

同一 Snapshot 可供 Game View 与 Debug View 同时消费，各自 Camera/Target。不引入 Gneiss World 或 Editor RPC 依赖。

## A04.6 Render Snapshot 与 Submission 的分段保活

Render Snapshot 固定渲染数据及其所需的资源 Binding/Representation 版本。其生命周期覆盖 CPU 侧 View 消费、命令录制及相关借用。成功提交后，Submission Retention 独立覆盖 GPU 在途使用。不得要求 Render Snapshot 必须活到 GPU 完成，也不得因 Render Snapshot 已释放就推断 GPU 资源可回收。多 View 共享 Snapshot 时，各自的 Recording/Submission 分别建立保活关系。一个 View 的完成不影响其他 View 的在途使用。实际 GPU 销毁仍由 Granit Submission & Retirement 契约决定。

## A04.7 Snapshot 与 View 的消费关系

同一不可变 Render Snapshot 可被多个 View 消费。View 的刷新频率可以不同。Snapshot 的共享不合并各 View 的 Camera、View State、Temporal History、Target、Recording 或 Submission 生命周期。低频或暂不可见 View 可以保留最近一次有效 Snapshot 引用，但其资源保活仍遵循 Snapshot 与 Submission 的既有契约。
