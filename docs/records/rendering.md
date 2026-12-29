<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Granit contributors -->

# 场景、标准效果与独立消费者

[阶段索引](acceptance.md) · 以下为各次验证当时的环境和结果。当前操作见[验证指南](../guides/ci.md)。

## M6 材质、几何与保留场景 · GSC/GMS/GRP

120–122 已接入[几何与网格](../design/rendering/render-scene.md#120122-几何与网格)。
[可控测试](../../tests/unit/gpu/mock/lifecycle_test.cpp)核对属性、流、索引范围和共享资源寿命。
[独立消费者](../../tests/backends/common/lifecycle.cpp)释放网格后提交录制好的命令并回读索引。
顶点与索引的实际消费见[场景网格绘制](../design/rendering/render-pipeline.md#场景网格绘制)。

123–130 已接入[材质定义与发布](../design/rendering/material.md#123126-从参数到-uniform)。
[打包与迁移](../../tests/unit/rendering/material_test.cpp)核对稳定编号、布局和覆盖策略。
[独立消费者](../../tests/regression/rendering/material_case.h)验证同源 Shader 的新旧绑定与像素回读。
材质入口可用于程序化三角形，标准场景路径按几何布局准备图形管线。

131–138 已接入[场景增量、快照与视图](../design/rendering/render-scene.md#131138-增量快照与可见性)。
[场景测试](../../tests/unit/rendering/scene_test.cpp)覆盖身份失效、强保证、替换、背压和边界裁剪。
[独立消费者](../../tests/regression/rendering/material_case.h)在场景销毁后保留网格和材质版本，
验证缺级需求与驻留回退，并从快照读取绑定进行像素验证。

139–141 已接入[绘制包、排序与实例数据](../design/rendering/render-scene.md#139141-绘制包排序与实例数据)。
独立消费者验证跨设备拒绝、稳定排序、顺序边界、分批上限和矩阵字节布局。
标准不透明路径消费相同的批次，并为每个实例追加世界到裁剪变换后的矩阵。

142–146 已接入[组合管线与历史](../design/rendering/render-pipeline.md#142146-使用侧契约)。
[独立消费者](../../tests/regression/rendering/graph_case.h)通过两个特性传递逻辑版本，执行清除与回读。
[可控测试](../../tests/unit/gpu/mock/lifecycle_test.cpp)覆盖独立实例、历史发布、失效和保活。
历史输出与提交的对应关系由宿主保证，当前不自动从图导出纹理。

147 已接入[视图反馈](../design/integration/streaming.md#147-视图反馈)，按来源验证场景和版本。
接收端对局部更新检测缺号，关闭消息独立撤销来源。跨视图需求聚合由宿主负责。

148 的[综合消费者](../../tests/regression/rendering/material_case.h)让远近两个视图消费同一旧快照，
检查已驻留与未驻留的期望级别，撤销远视图后用近视图的材质验证新旧像素。
[场景测试](../../tests/unit/rendering/scene_test.cpp)验证慢视图先关闭可解除发布背压，
快视图先关闭也只释放自己的版本。场景换代并销毁后，慢视图仍可将旧快照交给新视图读取。
清除与回读另测，网格经图提交的实测范围见 M7。

## M7 标准渲染与示例 · GRP/GMS/GSC

150–151 已接入[标准颜色材质](../design/rendering/material.md#150-标准材质与自定义-slang)
和[独立无光照特性](../design/rendering/render-pipeline.md#151-独立无光照输出)。
[宿主](../../tests/shader_tools/host.cpp)校验[默认](../../include/granit/standard/slang/unlit.slang)
与[自定义](../../tests/shader_tools/custom.slang)入口的双目标布局。
[独立消费者](../../tests/regression/rendering/unlit_case.h)复用同一组参数，组合绘制与回读并核对像素。
无光照配置使用程序化三角形和只读常量。

152 已接入[独立的深度附件](../design/gpu/binding-pipeline.md#152-深度附件)
及[不透明双输出](../design/rendering/render-pipeline.md#152-不透明颜色与深度)。
[可控测试](../../tests/unit/gpu/mock/lifecycle_test.cpp)核对跨设备、尺寸、保留前初始化与管线缓存。
[独立消费者](../../tests/regression/rendering/unlit_case.h)交换远近物体的绘制次序和材质，
验证近处颜色遮挡远处颜色。目前按绘制项分别开启通道，后续项保留前一项的颜色和深度。
程序化入口与网格入口共用此绘制路径。

153–156 已接入[米制世界、光源打包和直接光照](../design/rendering/render-pipeline.md#153156-米制世界与直接光照)。
[打包测试](../../tests/unit/standard/lighting/lighting_test.cpp)核对容量、单位、方向和非法参数。
[自定义 HLSL 入口](../../tests/shader_tools/lit.slang)调用安装的光照函数，
[独立消费者](../../tests/regression/rendering/unlit_case.h)在固定着色点验证方向光、点光、聚光、
多光源、无光照自发光和金属响应。验证使用线性 UNORM 目标，这些直接光照用例未覆盖 IBL 或 HDR。

[场景网格绘制](../design/rendering/render-pipeline.md#场景网格绘制)使用[顶点流与实例](../design/gpu/binding-pipeline.md#顶点流索引与实例)。
独立消费者在释放场景后分别提交非索引、16 位及 32 位索引网格，核对两个实例与间隙的像素。
[可控测试](../../tests/unit/gpu/mock/lifecycle_test.cpp)覆盖布局缓存、错误范围、跨设备和提交前初始化。

157–158 接入[标准阴影入口](../design/rendering/render-pipeline.md#标准阴影入口)。
[视图测试](../../tests/unit/standard/shadow/shadow_test.cpp)覆盖自动分级、稳定性、光源裁剪和非法投影。
[独立消费者](../../tests/regression/rendering/unlit_case.h)用画面外遮挡物验证方向光与聚光阴影、
部分覆盖的过滤边缘、未遮挡区域和自发光，以及重复准备、分辨率改变和主动失效。
阴影与不透明接收、回读共用一个主图。未命中时逐级验证到接收 Pass 的数据依赖，
成功复用时仅保留接收与回读。投影物及接收物的实例上传仍在准备阶段提交。
当前一次接收一个投影光源，使用不透明网格、固定深度偏移和分级独立贴图。
没有遮挡材质的透明度测试、级联间渐变或多光源图集。

159–161 的[环境光与天空](../design/rendering/render-pipeline.md#159161-环境光与天空)接受解码后的
线性立方体。[离线测试](../../tests/unit/standard/environment/environment_test.cpp)核验标定、制品加载与非法输入。
[消费者](../../tests/regression/rendering/unlit_case.h)从离线制品异步上传，在同一图内组合天空、直接光、
IBL 与可选的级联阴影，回读核对倍率、旋转及遮蔽。这些环境用例使用线性 UNORM，
超过 1 的值会截断。

162 的[标准材质透明绘制](../design/rendering/render-pipeline.md#162-标准材质透明绘制)
按冻结的材质模式选择[混合管线](../design/gpu/binding-pipeline.md#颜色混合)。
[像素用例](../../tests/regression/rendering/unlit_case.h)交换半透明物体顺序，检查不同深度和相同深度、
裁剪常量、背景透明度和实心遮挡。仅处理标准网格的常量 Alpha，不包含透明纹理或相交面排序。

163 的[线性 HDR 目标](../design/rendering/render-pipeline.md#163-线性-hdr-目标)
支持 RGBA16Float 离屏绘制和传输。[消费者](../../tests/regression/rendering/unlit_case.h)
检查前向光照红通道约 3.104、蓝色自发光及 Alpha，并逐字节核对非紧密源行上传与紧密回读。
窗口仍按表面能力选择格式，曝光与色调映射单独验收。

164–166 的[手动曝光与映射](../design/rendering/render-pipeline.md#164165-手动曝光与离屏输出)
和[可选 FXAA 与编码](../design/rendering/render-pipeline.md#166-可选抗锯齿与输出编码)
通过 [post.h](../../include/granit/standard/post/post.h) 独立准备，使用[全屏采样](../design/rendering/render-graph.md#全屏采样)
连接实际颜色版本。[消费者](../../tests/regression/rendering/unlit_case.h)复用映射管线调整曝光，
验证预乘、透明黑、边缘覆盖率、单次 sRGB 编码、预算不足和输入缺失。当前为离屏输出，
未覆盖窗口的显示色彩管理。

167 的 [Canvas](../../include/granit/standard/canvas/canvas.h) 按[逻辑视口](../design/rendering/render-pipeline.md#167-canvas-逻辑视口)
独立绘制或叠加到颜色版本，无需 Scene。[列表测试](../../tests/unit/standard/canvas/canvas_test.cpp)
检查索引、颜色、裁剪和有序合批，[消费者](../../tests/regression/rendering/unlit_case.h)回读
1、1.25、2 倍目标，检查纹理混色、裁剪恢复、空层与连续叠加。当前只接受图外纹理。

168 的 [Text](../../include/granit/standard/text/text.h) 接收[已定位字形](../design/rendering/render-pipeline.md#168-text-与不可变字形)，
按批发布不可变内容。设备[故障用例](../../tests/unit/gpu/mock/lifecycle_test.cpp)覆盖冲突、缺字、
预算拒绝、放弃请求和传输失败。[消费者](../../tests/regression/rendering/unlit_case.h)回读跨页字形、
裁剪与覆盖率，换键后释放图集再绘旧图层。当前按变化页整页上传，不包含字体排版后端。

169 的[屏幕图元](../../include/granit/standard/debug/debug_draw.h)支持限量批量追加、清空复用和
按顺序转换至 Canvas。[列表测试](../../tests/unit/standard/canvas/canvas_test.cpp)覆盖拒绝和退化路径，
[消费者](../../tests/regression/rendering/unlit_case.h)回读线段、三角形与裁剪。[世界空间绘制](../design/rendering/render-pipeline.md#世界空间调试绘制)
在色调映射后叠加。两档曝光下对照半透明与实体遮挡、始终可见三角形、跨近面线段与像素宽度。

170 的[单点拾取](../../include/granit/standard/picking/picking.h)使用[独立的 1×1 图](../design/rendering/render-pipeline.md#170-单点对象拾取)，
跳过半透明和未通过遮罩测试的表面。[消费者](../../tests/regression/rendering/unlit_case.h)覆盖
双视图交错、跨字节编号、近远遮挡、多图元、背景、删除复用与放弃请求。
[模拟设备](../../tests/unit/gpu/mock/lifecycle_test.cpp)验证损坏编号、回读失败及提交后更换基线。
当前支持标准静态网格，未提供自定义变形或框选。

171 的[可选 ImGui 适配器](../design/integration/window-platform.md#171-imgui-渲染适配)
将宿主绘制转换为 Canvas 图层，负责内部纹理副本。
[独立消费者](../../tests/packaging/imgui/CMakeLists.txt)验证错误路径、真实字体图集、
业务图片借用、版本替换以及销毁后的图层重放。局部更新目前按整图上传。

172 的[标准 Forward PBR 配方](../design/rendering/render-pipeline.md#172-标准-forward-pbr-配方)
复用管线定义和场景的阴影特性，公开 HDR、深度和后处理输出键。
[安装消费者](../../tests/regression/rendering/unlit_case.h)覆盖两级阴影、IBL、天空和色调映射组合，
另验透明混合、调试叠加、FXAA 与显式编码。

173 的[桌面示例](../../examples/model_viewer/README.md#从根工程运行)通过安装接口加载静态 glTF，
使用 Forward、阴影、环境和 ImGui，验证相机交互后的离屏输出。交互模式可直接呈现，离屏回读保留用于像素测试。
跨平台窗口结果见 [063](gpu-graph.md#063-跨平台呈现与关闭) 和 [Linux 桌面复验](delivery.md#linux-桌面复验)。

### 174 标准效果与窗口组合

Windows Clang 共享 Release 根工程 10 项通过。使用该次迁移后的安装前缀离线构建
[ImGui 消费者](../../tests/packaging/imgui/CMakeLists.txt)，契约、离屏和双窗口共 3 项通过。
`imgui.live.surfaces` 在同一进程内完成双窗口生命周期、ImGui 离屏回读、材质发布、
整图比较与 Forward 像素检查，随后完成窗口绘制及关闭。另跑 `imgui_live --live startup`
得到 `startup-drained` 和 `gpu-live-ok`。以上窗口使用基础交换链。

Debug 查看器另跑模型、相机、离屏、取消和双窗呈现，得到 `viewer-pixels-ok`
与 `viewer-dual-present-ok`。各效果的拒绝路径仍按本节分项记录。上述结果没有证明
ImGui 在交换链上的逐像素输出。Linux 后续已复验独立查看器和 ImGui 消费者。

按[组合矩阵](../design/diagnostics-testing.md)补验等待与失败路径。

- Windows Clang Debug 的 [Mock 生命周期测试](../../tests/unit/gpu/mock/lifecycle_test.cpp)
  中，同键双请求只创建一次，撤回一个后另一个仍能交付。单采样基线拒绝四采样请求，
  后端创建次数不变。用 BGRA8 与 RGBA8 验证两个合法键独立延迟和交付，最后排空。
  这覆盖异格式等待，未验证多采样管线创建。
- [标准绘制消费者](../../tests/regression/rendering/unlit_case.h)第 0 轮注入等待中的可选绘制，
  核对跳过索引和原因，主视图继续绘制和回读。第 1 轮使用不兼容格式，可选 Unlit
  被跳过，必需回读因缺少输入拒绝构帧。修正格式后用原帧号重试，未跳过任何特性。
- Windows Debug 单元测试 8 项、Windows Vulkan 共享安装包 ImGui 消费者 3 项通过。
  Chrome WebGPU 另以 Emscripten Release 父工程运行双 Canvas，得到
  `image-regression-ok`、`forward-pixels-ok`、`surface-pair-ok` 和 `gpu-live-ok`。

### 查看器 WebGPU 通知与轮询实验

2026-12-29，Windows，Chrome 159.0.8154.113 无头模式，提交 `558cb522` 的 Emscripten
Release。使用 [查看器计时脚本](../../examples/model_viewer/tests/timing.js)的
`--cpu-profile` 路径，在 FlightHelmet 完整加载后连续缩放五秒。仅在本地测试页做对照，
未改变产品调度，原命令本身不会启用实验。

- 两组均旁听已有 `onSubmittedWorkDone` 和 `popErrorScope` 的 Promise，记录待定数量。
  对照组保持原调度。实验组在登记、成功或失败时重置计数并释放暂存的即时消息。
  有待定 Promise 且连续到第八次 `setimmediate` 投递时，最多暂存一条，8 ms 定时器兜底。
  该消息名来自本次 Emscripten 生成代码。拦截页面消息只用于估计收益，不能作为宿主契约。
- 运行次序为实验、对照、对照、实验、实验、对照。下表取各组三轮指标的中位数。
  无任务指执行器没有执行渲染任务，回调内时间含调度影响。

| 组别 | 平均回调次数/帧 | 平均无任务次数/帧 | 回调内耗时 P50 | 提交间隔 P95 |
|---|---:|---:|---:|---:|
| 对照 | 283 | 163 | 4.0 ms | 20.3 ms |
| 两类通知 | 55 | 9 | 3.6 ms | 20.0 ms |

三轮实验共暂存 3314 次，4 次由定时器恢复。另两轮仅用队列登记和完成信号，
分别触发 31、27 次兜底，提交间隔 P95 为 28.7、28.9 ms。不能只依赖队列完成。
在提交后和同轮刷新回调后分别注入 24 次滚轮事件，对照组和两类通知组均在下一次画布
提交看到模型区域变化。没有测量显示器延迟、功耗或整机 CPU 收益。

[设备推进](../../src/gpu/backends/webgpu/device.cpp)先分发 WebGPU 回调，
[实例轮询](../../src/gpu/core/device.cpp)再通知请求等待者，
[协程适配](../../include/granit/integrations/caors/compound_async.h)通过 Caors 完成源恢复。
仅在执行器入队时通知宿主无法覆盖最前面的等待。本次没有验证停轮询时的取消、设备丢失、
后台标签页与销毁竞态，也未验证其他浏览器。

## M8 独立消费者 · GSI/GSC/GRP

180–183 按[独立构建步骤](../guides/build.md)复验。Windows 宿主使用安装的 ShaderTools
和 Web SDK 的标准 HLSL 生成 `assets/portable.h`，与仓库基准逐字节相同。
显式指定不存在的制品时配置失败。Windows Clang Debug 共享安装消费者 6 项通过，
Web 静态安装消费者在 Node 通过 3 项，Chrome 另跑 6 组 WebGPU 场景。
[图消费者](../../tests/regression/rendering/graph_case.h)核对特性组合、可选跳过、必需输入缺失与回读。
[场景消费者](../../tests/regression/rendering/material_case.h)删除对象并销毁场景后仍从旧版本取得材质，
两端均观察到 `graph-execution-ok`、`material-publication-ok` 和 `forward-pixels-ok`。
此处验证编译期嵌入制品，不涉及 Gneiss 资源包格式。

184 在同一[安装消费者](../../tests/regression/rendering/material_case.h)中检查以下情况。

- 先上传 mip 2、3、0，观察完成后用 2–3 绘制。0–3 缺少第 1 级时提交被拒，
  采样范围覆盖写附件时录制被拒。补齐第 1 级后重提原命令，检查两个重叠只读范围。
  换版后提交旧命令与新命令，分别核对采样结果。这里只验证隐式采样所选基级，
  未直接读取着色器内的视图尺寸。
- 网格只驻留 LOD 1、3。期望 2 时实际选 3。关闭请求 0 的调试视图后拒绝迟到消息，
  游戏视图继续提交期望 2 的局部反馈。场景更新后拒绝旧版本。
- 第二设备资源预算 1 MiB。仅保留旧纹理的单级视图仍占完整分配，再申请同规格纹理被拒。
  改用较小纹理时，Windows Vulkan 的资源计费增量为 614400 + 65536 字节，
  Chrome WebGPU 为 537600 + 65536 字节。释放旧视图后只剩新分配，最后回到基线。
  这些数值来自 `resources.backing`，不代表驱动实际显存占用，也不作为跨设备常量。

185 汇总 180–184，复用 `83e0da68` 的宿主制品生成与缺文件检查。
GPU 改动后重新构建两端 SDK 和独立消费者，正常绘制场景均输出
`streaming-budget-ok` 与 `streaming-mips-lod-ok`。资产选择策略、设备重建后的资产恢复
以及真实 Gneiss 工程接入仍由宿主负责。
