<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Granit contributors -->

# 变更记录

本文件记录面向使用者的公共接口、行为、构建和兼容性变化。项目当前仍处于 0.x；版本兼容规则见
[版本与兼容策略](https://github.com/synchronized/granit/blob/5416b6d21e10ec63f9804a3400130942998dc426/legacy/docs/reference/compatibility.md)。

## Unreleased

## 0.101.0 - 2027-01-02

- 修复 Forward 深度预处理下共面材质错色。新增 `forward_recipe::paths()` 查询实际渲染路径
  和回退原因，直出配方可用 `direct_readback()` 离屏重放并回读。
- 新增 `queue::wait_for`。Vulkan 可限时等待指定队列点，普通轮询仍非阻塞。
- Forward 可选视深分段排序、深度预处理和终端窗口输出。环境上传可选硬件立方体
  采样。升级时重编调用方、库与着色器归档，旧归档沿用中间颜色和图集路径。

## 0.100.0 - 2027-01-02

- 标准着色器减少环境光和阴影采样的重复展开，双目标归档缩小约 46%。
  `standard` 命令在单次构建内复用相同阶段代码的外部验证结果。

- 渲染图新增 `recorder::draw_depth`。Forward 在新归档和设备支持时自动采用纯深度阴影，
  内部用四次线性比较采样实现九点等权过滤。独立阴影缓存和旧归档仍使用 RGBA8。

- Forward 延后绘制天空，支持线性半精度环境图集硬件过滤、单方向光特化和级联选层优化。
  默认保留预过滤环境，六方向近似需显式设置 `light.sampling = environment_sampling::ambient_cube`。
- 排队上传可用 `extra_cache_bytes` 限制额外缓存。Vulkan 即时呈现可用
  `try_acquire({.max_presented_frames = 2})` 允许双帧交叠，默认仍为单帧。
- `recipe.to_surface(encode)` 可合并标准色调映射与 sRGB 编码。显式缩放支持最近邻或
  `surface_filter::bilinear`。使用新版标准着色器时请重新生成归档并重新编译调用方。

## 0.99.0 - 2027-01-01

- Forward 按视图复用场景常量、实例缓冲、绑定布局和天空绑定组。
  一次准备内合并相同的管线请求，保留原绘制顺序和材质绑定。

- 动态阴影在同一设备、分辨率和层数下，每层最多额外保留一张贴图。
  旧帧释放且提交连续成功后复用存储，内容变化仍重新绘制。

- 详细 CPU 采集可区分设备推进、提交检查、退休、原生资源销毁与 Forward 准备。
  Vulkan 复用安全退休的命令池，同设备重复请求着色器模块时优先核对近期版本。

- 优化标准 Forward 的环境图集采样和级联阴影 3×3 PCF。保持 RGBE 线性空间插值和
  阴影边缘规则，沿用原资源布局。使用预编译着色器的项目需要重新生成归档才能获得优化。

- 新增[预烘焙顶点动画](docs/reference/standard.md#预烘焙顶点动画)，按几何共享帧表，逐实例插值。
  支持直接从蒙皮几何或同源多材质网格派生动画版本，保留图元范围和材质槽。
  新增对象与绘制包字段，需同步更新头文件、库和着色器归档。见[版本页](docs/versions/v0.99.0.md)。

## 0.98.0 - 2026-12-31

- 持久场景在等长更新时复用对象存储，发布快照时集中分配嵌套数组，保留旧快照的独立性。
- Forward 按视图跨帧复用实例分批范围。阴影层独立裁剪后可共享匹配的主视图绘制列表。
- 增加动态场景更新和发布基准。升级步骤与测试范围见[版本页](docs/versions/v0.98.0.md)。

## 0.97.0 - 2026-12-31

- 独立快照直接冻结对象，集中分配 LOD 和材质数组。单级 LOD 省去距离计算。
- 绘制列表复用相邻实例的设备校验和批次状态。新增千人和万人蒙皮准备基准。
- ImGui 渲染器可选同队列提前消费几何上传。查看器复用静态 Forward 场景，逐帧更新界面。
- 升级步骤与测试范围见[版本页](docs/versions/v0.97.0.md)。

## 0.96.0 - 2026-12-31

- 姿态、几何和纹理支持 `try_take_queued` 与 `caors_as_queued_task`，统一交付 `gpu::queued<T>`。
- Forward、阴影、拾取、Debug 和 Canvas 创建请求时可选同队列提前消费内部上传。
- 独立绘制请求通过带默认值的配置结构指定上传策略、着色器、预算和缓存。
- Caors 协程可用 `co_await queue.wait_until(point)` 等待队列连续成功。
  原有 `try_take` 与协程仍等待上传完成。
- 同批关键帧可用 `joint_palette::interpolate` 在 GPU 上逐实例插值，支持循环播放、
  独立快照、投影和拾取。自定义绘制须读取两个关节起点及插值权重。
- 方向光逐级剔除接收区下游的投影物，减少重复绘制，保留逆光遮挡。
- 单姿态和批量蒙皮上传可传入 `palette_cache`，跨帧复用空闲的缓冲、布局和绑定组。
- 蒙皮姿态批次共享绑定组，兼容的连续图元可以在独立动画下合批绘制和拾取。
  整批矩阵须适合单个存储绑定。自定义绘制逐实例使用 `joint_palette::first_joint()`。
  升级时重编调用方并重新生成含 `skinning` 的着色器归档和嵌入头。

## 0.95.0 - 2026-12-30

- Web 查看器根据 SDL 移动事件间隔调整拖动等待窗口。Forward 合并场景、天空和阴影实例上传。

- `geometry::select_attributes` 复用原缓冲和索引，保留已验证的蒙皮信息。
- `palette_batch_request` 支持整批上传和按序取得不可变姿态。单姿态也按实际关节数传输，
  每个关节保留 12 个 FP32 分量，共 48 字节。
  蒙皮使用顶点只读存储绑定，须重编调用方并重新生成标准着色器归档和嵌入头。

## 0.94.0 - 2026-12-30

- 标准渲染支持四影响 GPU 蒙皮。颜色、深度、投影和拾取共用逐实例姿态，旧快照可跨帧使用。
  裁剪程序库时追加 `skinning`。每个姿态支持 1–256 个关节。
- ImGui 跨帧复用字体绑定和已完成的几何缓冲，顶点与索引分别更新。Canvas 可选用 `canvas_cache`。
- 优化渲染图临时资源和 Forward 常量上传。查看器异步加载资源并在后台处理模型与环境贴图，
  增加帧率显示和拖动延迟测量。部署 Web 查看器时需一并提供解码 Worker 和模型资源。
- WebGPU 支持进展通知。宿主可用 `pending_wakeup()` 判断是否有已登记唤醒的在途操作，
  据此短暂减少轮询。关闭期间仍须持续推进。
- 新增 `surface_options` 和无设备的四参数 `check_forward_layout`，按最终贴图用途预检网格。
- `standard_surface::apply_full` 可一次更新常量、贴图、坐标、Alpha 和面向。失败保留候选，
  实际变化只增一次修订。原有 `apply` 保持局部更新语义。Model Viewer 已采用完整更新。

## 0.93.0 - 2026-12-28

- 独立构建升级至 Caors Core 0.24.0。父工程需统一到 0.24.x，重编宿主和插件并共享运行库。

- 标准 Forward 支持贴图遮罩、单面剔除、双面光照和逐槽 UV 变换。阴影与拾取沿用基色遮罩。
- 贴图材质支持 UV1。离线布局包可按最终贴图用途选择模板、预检网格并生成坐标参数。
- 修复只有贴图材质混合时仍要求纯色混合入口的问题。
- Model Viewer 读取 glTF 透明模式、面向及 `KHR_texture_transform`。
- 贴图常量块从 48 扩到 208 字节。升级时同步更新头文件与库，重新生成标准着色器归档、
  嵌入头及缓存的贴图材质数据，并重新编译消费者。纯色常量块仍为 48 字节。

## 0.92.0 - 2026-12-28

- 新增 `gpu::texture_upload_request`，支持共享与借用源、轮询和 Caors 直接等待。
- 按块行自动分批上传多层、多级纹理，全部完成才交付。手动批次额度和首写规则保持不变。
- Model Viewer 支持单级超过 16 MiB 的贴图，仍受设备尺寸和可用内存限制。
- 升级时请同步替换运行库和头文件并重新编译消费者。

## 0.91.0 - 2026-12-28

- Model Viewer 按 glTF 贴图槽应用缩放过滤和寻址设置，同一图像可使用不同采样器。
- 需要多级过滤时在后台分别生成颜色、线性数据和法线的 mip 链，按完整级别分批上传。
- 单图损坏或单级超过上传容量时保留原有材质，提示跳过并继续加载。设备故障仍会结束会话。
- 本版未更改 Granit 公共 API。Web 查看器需同步更新 Worker，见[接入与升级](docs/versions/v0.91.0.md#接入与升级)。

## 0.90.0 - 2026-12-27

- `gpu::sampler_desc` 末尾增加独立的 `min_lod`、`max_lod`，默认范围为 0 到 32。
  更新动态库时须同步重编调用方。仅采样基础级的配置见[采样级别](docs/reference/gpu.md#限制采样级别)。
- 标准 Forward 新增 `mapped_no_normal`，仅使用基色、金属粗糙度、遮蔽或自发光时无需切线。
  穷举 `forward_inputs` 的调用方需处理新枚举值。已有材质模板和参数 GUID 保持不变。
- `standard_surface::select_inputs` 可按最终贴图需求选择布局。新增异步
  `create_surface_defaults`，返回按设备复用的白色纹理、平坦法线及采样器。
- `pbr` 增加无切线程序。使用新布局前请重新生成标准归档和内嵌头，
  详见[接入说明](docs/versions/v0.90.0.md#接入与升级)。

## 0.89.0 - 2026-12-26

- 标准 Forward 支持 `co_await state.wait()`，天空与不透明绘制可直接等待。
  新增 `gpu::submit_request`，队列容量不足时按设备推进通知重试，交付原始回执。

- 几何上传、绘制管线、后处理、环境贴图和材质准备统一使用 `co_await std::move(request)`，
  移除逐类等待函数。原设备可以移动，宿主仍须推进原实例并显式发布就绪材质。
- 从根工程构建 Web 查看器时自动构建宿主 Shader Compiler 并生成 WebGPU 着色器，
  仍可用 `GRANIT_STANDARD_SHADER_HEADER` 提供预生成头。
- 独立构建升级至 Caors 0.22.0。父工程需同步升级至 0.22.x 并重编宿主与插件。
- 桌面模型查看器新增模型、环境、曝光和窗口尺寸选项。着色器编译器支持子命令帮助和
  命名路径，保留原位置参数。离线编译这两个程序需准备 [CLI11](docs/guides/third-party-dependencies.md)。
- 模型查看器默认展示 FlightHelmet，支持逐部件显示、后台解码和逐张更新贴图。
  Web 部署需附带 `viewer_decoder.<SHA256>.js`，离线轻量构建可用 `-DGRANIT_VIEWER_HELMET=OFF`。
  详见[查看器指南](examples/model_viewer/README.md)。

## 0.88.0 - 2026-12-24

- 标准 Forward 支持基色、金属粗糙度、法线、遮蔽和自发光贴图。无设备时可预检贴图参数、
  UV 和切线布局。仅基色贴图使用 `forward_inputs::textured`，无需切线。纯色网格仍可省略 UV。
- 环境光照在立方体面边界和粗糙反射末级连续采样。
- Render Graph 绘制支持有序多组绑定。标准光照入口将材质移至组 1。升级须重编译宿主和
  运行库，并重新生成标准归档与嵌入头，见[升级说明](docs/versions/v0.88.0.md#接入与升级)。
- 透明与不透明程序共享片元代码。直接创建混合管线时须设置 `granit_blend`，
  见[标准材质](docs/reference/standard.md#标准贴图材质)。
- 着色器工具新增 `--features` 按需编译标准程序、`inspect --stats` 统计归档体积和可选的
  `--spirv-opt` 优化。`standard_surface::create(library, inputs)` 可从裁剪库创建材质。
- [模型查看器](examples/model_viewer/README.md)在桌面 Vulkan 与浏览器 WebGPU 共用
  异步渲染流程，支持 glTF/GLB 贴图、可选 FlightHelmet 和 Radiance HDR。

## 0.87.0 - 2026-12-23

- `granit::rendering::object_id` 可直接作为 Caors 和标准库哈希容器的键，
  便于[按可见对象反查代理](docs/reference/rendering.md#按对象身份反查代理)。
- 新增[异步几何上传](docs/reference/rendering.md#几何与绘制)，支持多条顶点流、
  可选 16/32 位索引及 Caors 协程等待。
- `granit::material_layout` 提供[标准表面与 Forward 布局检查](docs/reference/standard.md#无设备预检)。
  更新配套运行库和工具包，避免混用旧布局签名。嵌入头只依赖标准库，使用运行时
  `shader_library` 的代码请直接包含 `<granit/gpu/shader_library.h>`。
- 着色器程序可按当前运行目标查询。新增 `granit_embed_shader_library`，支持多库独立命名空间。
- GPU 请求与提交可输出诊断，提交回执可判断是否应在推进后重试。
- 渲染图支持直接清零、回读和编译，增加循环及录制故障定位。请重新编译消费者。
- 新增完整网格、标准表面常量批量编辑、独立场景快照和管线纹理回读。
  接入限制见[升级说明](docs/versions/v0.87.0.md#接入与升级)。
- 独立构建升级到 Caors 0.20.2 和 CaorsBuild 0.3.0。父工程请同步升级预加载的
  CaorsBuild，使用 Caors 0.20.2 或同一小版本的更新补丁。离线构建需预先缓存新版归档。

## 0.86.0 - 2026-12-23

- 运行库完整校验着色器归档，只保留当前目标的代码和反射。缺少当前目标时加载失败。
  跨目标检查可用宿主工具的 `shader_tools::library_reader` 按完整程序键查询。
- 编译器新增自定义程序编译和依赖输出。旧命令改用 `standard`、`compile` 和 `embed`，
  见[迁移说明](docs/versions/v0.86.0.md#接入与升级)。输出失败时保留已有文件。
- 修复 Web SDK 迁移后材质布局包查找失败的问题，并拒绝混用宿主静态库。

## 0.85.0 - 2026-12-22

- 增加 R8、RG8、RGBA8 sRGB 和 BC1/3/5/7、ASTC LDR、ETC2 纹理。
  压缩纹理沿用现有上传与回读入口，按设备能力选择。计算数据范围使用
  `compute_texture_layout`，压缩格式的 `texture_format_size` 返回零。
- 增加设备限制与格式查询、面剔除、绕序、深度偏移、数组和 Cube 视图及二维深度比较。
  将 `binding_kind::texture_2d` 更新为 `binding_kind::texture` 并复制反射中的采样描述。
- 可单独消费 `granit::material_layout`。Cook 和运行时共用 GUID 映射、布局校验和打包。
  严格类型校验需要重新生成带字段的阶段。更新运行库后再部署 GRSH v4、v5 归档。
- Shader Tools 支持按实际依赖复用编译结果、批量筛选与去重。标准 Slang 光照、
  阴影和颜色变换可独立使用，自定义 Pass 可以读取标准阴影输出。
- 公共结构和安装依赖发生变化。更新 SDK 后请重编调用方、宿主和插件。

## 0.84.0 - 2026-12-22

- 独立构建升级至 Caors 0.20.1 和 CaorsBuild 0.2.2。父工程同步更新并重编宿主与插件，
  离线构建请更新 Caors 源码归档和构建工具。
  Catch2 继续使用小写缓存名，Core 新增[归档清单与校验](docs/guides/third-party-dependencies.md#core-归档缓存)。
- 渲染图、场景、材质和着色器工具的动态集合与字符串改用 Caors 分配器。请重新编译所有
  消费者和插件。显式声明的返回类型、矩阵数组和源码读取回调需改用 `caors::vector`、
  `caors::string`。借用接口仍可传标准视图，详见[开发指南](docs/guides/development.md#caors-基础设施)。
- 宿主工具和渲染图通过导出目标传递 `caors::containers`。宿主与插件须共享同一 Caors Runtime。
- 图编译复用线程临时存储。场景纯更新批次只复制变更对象，快照仍独立持有完整版本。
  每个场景可保留最多 1 MiB 的[空闲数组](docs/reference/rendering.md)，不占快照槽位。

## 0.83.0 - 2026-12-22

- GPU 故障接入 Caors 默认日志路由，宿主可通过 [granit.gpu 频道](docs/reference/gpu.md#后端诊断日志)
  观察设备丢失和提交异常。原生生命周期测试超时后报告推进阶段和设备关闭阻塞原因。
- 独立构建升级到 Caors 0.20.0 和 CaorsBuild 0.2.0。父工程须同步更新构建工具，
  在 0.20.x 内统一运行库版本，重编宿主和插件。离线构建请按
  [依赖指南](docs/guides/third-party-dependencies.md)更新两份归档。

## 0.82.0 - 2026-12-21

- 原生安装探针随运行目录部署着色器归档，支持[隔离复验](docs/guides/ci.md#独立复核候选-sdk)。
- [原生基准](docs/guides/ci.md#原生模块基准)增加资源生命周期计时、原始样本及多轮分位数校验。

## 0.81.0 - 2026-12-21

- **接入不兼容**。材质参数 ID 改为调用方提供的非空 GUID。窗口来源改用静态工厂，
  着色器格式、绑定类型和阶段统一为 GPU 公共类型。请按[迁移说明](docs/versions/v0.81.0.md#接入与升级)
  更新调用方，并一起重编宿主、插件和运行库。
- 增加 GRSL v1 程序库、单目标裁剪和分块加载。材质可直接持有完整程序。
  唯一的 default 程序可在重新验证通过后切换自动和显式配对。
- 材质支持数值与采样资源同批设置或清除，设备重建后按参数身份重新关联。
  支持 3×3、4×4 浮点方阵及其定长数组。含矩阵的阶段使用 GRSH v3，其他阶段仍用 v2。
- 父工程可选择仅运行库、仅宿主工具或同时构建，复用已加载的 CaorsBuild 和 Caors。

- Caors Core 升至 [0.19.1](https://github.com/synchronized/caors-core/releases/tag/v0.19.1)。
  父工程最低版本同步上调至 0.19.1，离线构建需更新源码缓存。CaorsBuild 仍为 0.1.2。
- GPU 增加 [`shader_code::from_native`](docs/reference/gpu.md#接入原生目标代码)，
  可直接借用已验证的 SPIR-V 字序列或 WGSL 文本。

## 0.80.0 - 2026-12-21

- **构建接入不兼容**。运行库包名从 `GranitGPU` 改为 `Granit`，运行库和宿主工具
  均从根目录配置。取消 `src/gpu` 和 `src/shader_tools` 独立入口。
  C++ 头文件和 `granit::*` 目标名保持不变。见[0.80.0 迁移指南](docs/guides/migrate-0.80.0.md)。
- 移除旧版 Vulkan Runtime Bundle 脚本（`cmake/vulkan/`）和 `cmake/assets/embed_binary.cmake`。
  直接调用这些脚本的源码使用者可从 `v0.79.0` 取回。这些脚本未随 SDK 安装。
- 源码构建升级到 CaorsBuild 0.1.2。父工程请同步升级工具，离线环境按[缓存说明](docs/guides/third-party-dependencies.md#宿主工具缓存)准备归档。Caors 运行库仍为 0.19.0。
- [安装包](docs/reference/modules.md)拒绝未知必需组件，支持显式请求默认的 `gpu` 和 `render_graph`。
  Tint 可从已校验的归档离线恢复。

## 0.79.0 - 2026-12-21

- 新增[六篇教程](docs/README.md#教程)与[五组公共 API 参考](docs/README.md#公共-api-参考)，
  覆盖设备退出、资源寿命、渲染图执行、视图状态和 Slang 制品交接。
- 查看器说明移至[示例目录](examples/model_viewer/README.md)。原无窗口指南拆为
  [无窗口示例](examples/headless/README.md)、[着色器示例](examples/shader_program/README.md)
  和[异步推进指南](docs/guides/async.md)。
- [活动清单](docs/plans/implementation.md)与[历史验收](docs/records/acceptance.md)分开查询。
  公共 API、运行库实现、依赖版本和分发方式保持不变。

## 0.78.0 - 2026-12-20

- 按模块选择 CTest 单元测试，分别报告呈现、读回、材质和标准效果。
  原有依赖大组名称的脚本请改用[测试标签](docs/guides/ci.md)。
- 示例在各自目录注册测试。桌面检查增加无窗口示例、宿主着色器程序、会话和基准构建。
- 安装与父工程保留消费验证，原生实机压力改由单独的 `granit.gpu.stress` 执行。
  保持公共 API、运行库行为与 SDK 消费方式不变。

## 0.77.1 - 2026-12-20

- 修复 0.77.0 精简源码包缺少 `tools/shader_compiler` 导致宿主着色器工具无法配置的问题。
  [从解包目录构建](docs/guides/build.md#使用发布源码包)时关闭测试。运行库 API 和 Caors 依赖不变。
- 修复 GCC 13 Release 严格构建的宿主编译错误，按需保留 Slang 入口特化对象。
- 候选验收增加同一源码包的宿主编译器构建，并检查命令行工具所需的两个源码文件。

## 0.77.0 - 2026-12-20

升级顺序见[从 v0.76.0 迁移到当前开发版](docs/guides/build.md#从-v0760-迁移到当前开发版)。

- 修复重复选择相同有效纹理和采样器会使正在准备的材质候选过期的问题。
- 新增 [material_instance::try_publish](docs/reference/rendering.md#材质发布)，可在
  推进候选时发布并取得材质快照。需要控制发布时机的调用方可以继续使用分步接口。
- [通用视图](docs/reference/rendering.md#相机与视图)统一相机、全幅视口和可见性。
  原 `view::consume(snapshot, frustum, eye)` 迁至 `visibility`，调试绘制的同名枚举改为
  `debug_visibility`。新增前向入口通过 `forward_input.scene_view` 接收通用视图。
- 材质模板的长参数创建接口改为 `material_template_desc`，调用方需迁移到
  [具名字段](docs/design/rendering/material.md)。新增 `find_parameter` 查询逻辑 ID。
- 宿主工具新增 `build_session::compile_program`，用于自动初次导入默认 Program。
- 标准前向渲染支持共享 `forward_renderer` 并按视图持有 `forward_view_state`。
  [无窗口示例](examples/headless/README.md)展示上传、图执行和可组合前向渲染。

- 宿主着色器工具统一使用 Slang 源码。`build_session` 支持按 Program 联合编译
  SPIR-V 和 WGSL，`program_cache` 按实际读取的 include 和 import
  [复核依赖](docs/design/rendering/shader.md#宿主增量编译)，失败保留上次成功制品。
- [阶段制品](docs/design/rendering/shader.md#从-program-到运行库)升级至 v2。
  运行库拒绝旧格式，请使用配套宿主工具重新生成制品。图形管线支持按名称设置
  `i32` 特化常量。材质可跨 Program 映射参数和资源，场景更新失败时可继续使用旧快照。

- 渲染与标准效果的浮点向量统一使用 `caors::vec2/3/4`。移除 `granit::rendering` 下的
  `float2/3/4` 数组别名。调用方需同步更新材质参数、颜色和坐标类型并重新编译。
  顶点格式枚举与着色器数据布局保持不变。

- GPU 请求、提交观察和回读支持[直接协程等待](docs/guides/async.md#在-caors-协程中等待-gpu)。
  移除开发期的 `gpu_async` 对象和额外轮询。具名请求使用 `co_await std::move(request)`。
- Caors 升级至 [0.19.0](https://github.com/synchronized/caors-core/releases/tag/v0.19.0)。
  父工程请统一使用 0.19.x，宿主与插件使用相同版本重新构建，动态部署时共享一份运行库。

- GPU 关闭快照新增 `format_fault()`，可在无日志时查看首错、设备丢失和排空进度。

- 常规发布改为[源码包](docs/guides/build.md#使用发布源码包)、发布清单和校验文件。
  七个二进制 SDK 保留在 CI 内部验收，宿主着色器工具链继续独立分发。

- 渲染图新增 `compiled_plan::pass_decisions()` 与 `execution::allocations()`，
  可核对通道裁剪、临时资源预算、异步分配和复用原因。执行跟踪默认关闭。
  `execution` 的构造签名和对象布局变化，使用方需要重编。

## 0.76.0 - 2026-12-17（预发布）

- GPU Core 支持异步采集 Render 和 Compute 通道耗时，按设备能力降级。
  提供命名、调试区间和标记，渲染图保留执行与通道关联。
- 桌面源码构建可通过 Caors 接入 Tracy CPU 区间，宿主可发布已完成的 GPU 耗时曲线。
  预编译 SDK 不含 Tracy Client。原生 GPU 时间线暂缓。
- 设备描述、资源检查布局与部分创建签名变化，宿主和插件均须重编。
  参见[迁移说明](docs/versions/v0.76.0.md)。

## 0.75.0 - 2026-12-17（预发布）

- 新版 C++20 运行库使用 GranitGPU 包。设备、资源、提交和关闭接口发生破坏性变化，
  旧版二进制、头文件和调用方式无法混用。见[接入说明](docs/versions/v0.75.0.md)。
- 提供桌面 Vulkan 和浏览器 WebGPU 运行库，按需链接 GPU、渲染图、通用渲染与标准效果。
  着色器以 HLSL 为源码入口，宿主工具独立构建。

- Caors 升级至 0.17.0。父工程需同步升级到 0.17.x 并重建宿主与插件。
  桌面查看器支持[可选的 Tracy CPU 分析](examples/model_viewer/README.md#cpu-分析)。

旧版 SDK 停止常规发布。源码、历史版本文档和旧工具保存在 `archive/legacy`。
当前根项目使用 GranitGPU 包，迁移时请按[公共入口](docs/reference/modules.md)重新接入和构建。

## 0.74.1 - 2026-11-21

- 修复 RenderPipeline 销毁时遗漏释放 object-ID graphics pipeline 的问题，避免 Gneiss 等调用方在
  首次拾取后关闭 Renderer 时残留 GPU 资源。
- 补充 object-ID pipeline 生命周期资源统计回归。

## 0.74.0 - 2026-11-21

- 新增 RenderPipeline 可选对象 ID 输出，标准 Opaque/MASK 路径写入 `R32_UINT` attachment，背景和
  不可拾取像素保持为 0。
- 新增 Texture View 异步回读入口，可读取 1x1 原始整数像素，不做颜色转换或 Y 翻转。
- 修复 object constants 片元阶段绑定可见性，确保对象 ID 从 GPU uniform 正确传递到 picking attachment。
- 补充对象 ID 生命周期、无输出回归和真实 GPU 像素回读测试；详见
  [S-119 计划](https://github.com/synchronized/granit/blob/2b9a6fd55a21ca07dc1b0bd7d3ba97cc6853647a/docs/plans/S-119-0.74.0-object-picking.md)和
  [v0.74.0 验收记录](https://github.com/synchronized/granit/blob/5416b6d21e10ec63f9804a3400130942998dc426/legacy/docs/versions/v0.74.0-acceptance.md)。

## 0.73.2 - 2026-11-20

- 修复标准 PBR 材质未读取方向光阴影贴图的问题；实例级接收阴影开关现在会影响物体表面的
  直射光，同时保持环境光和自发光不变。

## 0.73.1 - 2026-11-20

- 重新生成并发布与当前 `pbr_standard.grshlib` 匹配的 `pbr_standard.grmat`，同步公共 PBR
  Material 内容哈希，修复下游引擎资产版本不匹配。

## 0.73.0 - 2026-11-20

- 新增 `GRANIT_CMAKE_TARGET_FOLDER`，允许父项目将 Granit 的 IDE 目标挂到统一父目录，同时保留
  `Modules`、`Tests`、`Examples` 等现有子分类；默认值为空，不改变现有布局。
- 修复 RenderPipeline 没有阴影通道时固定 Timestamp 查询组长期 pending，导致 GPU 指标样本停止更新；
  无阴影场景现在会提交零耗时阴影查询对，并补充有光照/无光照交替回归。
- 新增 `granit_scene_renderable` 实例级阴影标志；默认投射并接收阴影，可分别关闭投射或接收，
  并补充 Shadow Caster、PBR Object 常量和 Shader 变体回归。

## 0.71.0 - 2026-10-31

- 新增实验性的公共 Render Graph component，可独立依赖核心 Renderer，支持外部资源导入、临时资源、
  Pass 读写声明、显式依赖、离屏执行和窗口 Frame 执行；
- 新增 C11 `types.h`/`graph.h` 与 C++20 `types.hpp`/`graph.hpp` 公共入口，以及安装 SDK 外部
  Consumer 示例；
- 补充 Render Graph 的资源所有权、生命周期、错误诊断和 Vulkan Subpass 边界文档；
- 公共 Render Graph API、头文件路径和 C++ 名称仍属于 0.x 实验性接口，后续版本可能调整。

## 0.70.0 - 2026-10-28

- Window C API 的窗口标志宏统一为 `GRANIT_WINDOW_FLAG_*`；原
  `GRANIT_WINDOW_*_BIT` 名称已移除，迁移方式见
  [Window API 迁移指南](https://github.com/synchronized/granit/blob/5416b6d21e10ec63f9804a3400130942998dc426/legacy/docs/guides/migrate-window-api.md)；
- 新增带后端标签的 `granit_window_get_native` 及对应 C++ 包装，统一读取原生窗口快照。
- C++ 原生窗口快照改为带默认构造函数的包装类型，自动初始化 `struct_size`，避免误用 C 初始化宏。
- 移除 Window 对 Renderer 的直接依赖；调用方使用 Window native 快照和
  `granit_surface_create` 组织 Surface，SDL3 通过可选集成层创建 Surface。

## 0.69.0 - 2026-10-25

- 修复资源和共享句柄表 generation 回绕可能复活旧句柄的问题，耗尽的槽位永久退役。

- 新增仅手动触发的跨工具链版本、Debug 与 Linux Sanitizer 验收矩阵；完整平台工作流不再由 PR 触发。
- Windows 矩阵显式固定 MSVC 标准库工具集；Clang 18 使用兼容的 14.38 工具集。
- 将 MSVC 标准库和 ImGui 头文件明确归为外部依赖，保留 Granit 自有代码的严格警告检查。
- Windows Clang preset 显式使用 LLVM 资源编译器，避免与 Windows SDK rc.exe 的预处理格式混用。
- 统一 CTest 本地验证入口、环境身份、JUnit 和失败日志归档；新增默认关闭的真实 GPU 长测。
- 本地薄入口保留 CTest 数值退出码；并发状态测试仅在原生构建注册，Linux C Window Consumer
  实际验证可用后端的创建和销毁。
- 修复 quick 与 preset 的标签筛选叠加后误选图形用例的问题，默认集合继续排除长测。
- 修复长 Shader 逻辑名称导致 Windows 缓存路径膨胀、静态链接教程退出时的资源析构顺序问题。
- 修复 MSVC 严格警告下的测试变量遮蔽，并消除 Unlit 像素测试对 UNORM 舍入边界的依赖。

v0.69.0 发布范围已收口，验收与已知环境限制见
[版本文档](https://github.com/synchronized/granit/blob/5416b6d21e10ec63f9804a3400130942998dc426/legacy/docs/versions/v0.69.0.md)。Linux 真实 GPU 与扩展长测未覆盖项单独跟踪，
不将 Arch 软件驱动的泄漏诊断记为通过。

## 0.68.1 - 2026-10-20

- 修复独立 Emscripten Web Consumer 未继承测试依赖策略和 `vendor/cache` 源码缓存目录的问题；
- 统一 Catch2、Unity 测试依赖的 CMake 集成入口，并移除 `3rd/` 中已迁移的源码副本；
- 补齐补丁版本的构建验证、文档索引和发布验收记录；不新增公共 API、ABI 或运行时行为变化。

## 0.68.0 - 2026-10-20

- 统一 Catch2、Unity 与下载型依赖的源码缓存、SHA-256 校验、并发锁和离线配置；
- 测试目标改用 `granit_test_*` 私有 target，避免父项目同名测试框架 target 影响强制下载策略；
- 修复 Windows 长路径下 Shader Object 缓存原子写入失败的问题。

## 0.67.0 - 2026-10-19

- 新增安装 SDK AssetTools C++ Consumer，实际验证 Shader Library、Material、Texture 和 Environment
  的构建、检查与失败诊断边界；
- 补齐 AssetTools 安装包的 shared Consumer 运行验证，并在提供锁定 Shader Toolchain 时验证从 manifest
  构建 Shader Library；
- 保持 AssetTools 为实验性组件，不新增稳定 ABI 或 Vulkan 公共头依赖。

## 0.66.1 - 2026-10-19

- 将 Linux Runtime Release 构建迁移到标准 Ubuntu Runner，修复缓存恢复不稳定导致的重复编译；
- 保留缓存未命中时的完整 Runtime 构建、SHA-256 和公开制品校验路径。

## 0.66.0 - 2026-10-18

- CI Release 流程新增按 Vulkan-Headers、Loader 和 ValidationLayers 锁定提交复用 Runtime 制品缓存，
  依赖版本不变时跳过重复编译；
- 收口 `v0.65.0` 发布文档状态，并完成 `v0.66.0` Runtime 缓存与 ImGui Consumer 回归验收。

## 0.65.0 - 2026-10-17

- v0.65.0 将发布 ImGui Window/Input 适配，保持不使用 `granit::window` 的核心 ImGui 路径独立；
- v0.65.0 将 cgltf、stb_image、SDL3 和 ImGui 的锁定源码依赖统一接入共享缓存和校验流程；
- v0.65.0 新增第三方依赖与缓存指南，不新增 C ABI 或公共 Vulkan 类型。

## 0.63.0 - 2026-10-16

- 新增 Tutorial 13 `Vertex Streams`：验证拆分/交错 Vertex Buffer、实例 Vertex Stream、共享
  Index Buffer 和 Rendering 前绑定约束；
- 新增 Tutorial 14 `PBR Vertex Attributes`：展示 POSITION、NORMAL、TANGENT、UV0/UV1，并接入
  无纹理、纹理、Normal Map 和缺少 Tangent 的 PBR 布局矩阵；
- 复用程序化几何和既有 CC0 Suzanne 资产，不新增公共 ABI 或未审计外部资源。

## 0.62.0 - 2026-10-15

- Tutorial 09 升级为 Particle Generator：使用实例化 Mesh、Storage Buffer 和 ImGui 参数面板展示
  球体、正方体、长方体粒子及生命周期，并默认显示发射器、方向、加速度和方向光 Gizmo；
- Tutorial 10 升级为 Transparency Gallery：使用轨道相机和共享立方体 Mesh 展示 Opaque、Mask、
  Blend 与对象级透明边界；
- Tutorial 11 增加 mip 纹理、Sampler 和 Indirect Buffer 的实际创建探测，并显示不支持结果；
- 修复 Tutorial 10 Release 构建中顶点属性 span 指向临时数组导致管线创建失败的问题；
- 补齐 Tutorial 11 的 Emscripten 浏览器 Smoke 状态导出，覆盖多帧、特性状态和 Resize 验证。

## 0.61.0 - 2026-10-14

- v0.61.0 Resource Table Vulkan 变体通过材质常量传递 5 个纹理和 5 个采样器数组索引；
- Tutorial 12 已升级为 32 材质、32 Draw、64 张确定性纹理的真实多材质场景，并完成 Resource Table/
  Bind Group CPU/GPU 压力对照；Bind Group 继续是默认路径。
- WebGPU 资源初始化已停止加载 Vulkan 专用 Resource Table Shader Library，并显式回退 Bind Group；
  Tutorial 02/12 的 Chrome 初始化和 Bind Group 回退路径已通过回归。
- Tutorial 12 已增加可自动退出的 Resource Table/Bind Group 对照入口，支持 4/16/32/64 档压力数量，
  输出资源创建、场景初始化 CPU 时间和 Vulkan GPU Timestamp。
- 示例资产部署新增目录级预加载，修复 Tutorial 12 的 Emscripten Windows 链接命令行过长问题。
- 新增 `read_only_storage_buffer` 绑定类型；WebGPU Tutorial 09/10 的顶点 Storage Buffer 使用只读布局，
  避免 `read-write storage buffer` 可见性校验错误，同时保留 Vulkan 和计算管线的可写 Storage Buffer。
- 重新生成并提交 PBR 安装材质归档，修复 Emscripten 继续嵌入旧归档、导致 Tutorial 02/12 初始材质
  纹理索引参数缺失和 `GRANIT_ERROR_INVALID_ARGUMENT` 的问题；Chrome 两个教程回归通过。

- 补齐 Tutorial 09/10 的 WebGPU 浏览器验收导出，修复 Tutorial 10 Resize 时深度纹理未按新尺寸重建的问题。
- Windows Clang Debug/Release 回归均通过；Release 全套 CTest 113/113 通过，并修复 SDL3 共享运行库
  未部署到示例 `bin` 目录的问题。
- Chrome WebGPU Tutorial 02、09、10、12 的多帧、特性状态、输入/Canvas 和 Resize 验收通过；原生
  开发 preset 改为自动复用 `vendor/cache` 中已校验的 Shader Toolchain。
- GitHub Actions 已补齐 Linux Lavapipe Resource Table/Bind Group 验收，并通过 Windows、Linux、Quick
  Check 与 Emscripten 全套版本验证矩阵。

## 0.60.0 - 2026-10-12

- 完成实验性 Resource Table 绑定模型与 Material 公共入口接线；
- Vulkan 原生路径绑定 Resource Table，WebGPU 和不支持设备合法回退到 Bind Group；
- 增加 GPU 完成序列保护，拒绝在途 Resource Table 更新；
- 将 Tutorial 12 收敛为 Suzanne/多纹理 Resource Table 场景，并增加 64 表压力入口；
- Windows Clang 全量 112 项测试和 Emscripten Tutorial 12 目标构建通过；
- 后端分化的 Resource Table 数组 Shader 实际采样延期到后续版本，不改变默认 Bind Group 路径。

## 0.59.0 - 2026-10-12

### 新增

- 增加实验性的 Resource Table C/C++ API、能力查询、槽位更新和批量更新；
- Vulkan Descriptor Indexing 后端支持 Sampled Texture View、Sampler 和 Storage Buffer descriptor 更新；
- Pipeline Layout 与 Command Recorder 支持将 Resource Table 绑定到末尾 descriptor set；
- Tutorial 12 改为展示 Resource Table 能力和自动模式槽位更新。

### 边界

- Bind Group 仍是默认绑定路径；WebGPU 当前保留逻辑回退，显式原生 Resource Table 不支持时返回错误；
- Shader/Material 绑定模型变体、真实跨平台压力和 GPU 在途更新安全性延期到 v0.60.0；
- Resource Table 仍为 0.x 实验性 API，后续可删除或重设计。

## 0.58.0 - 2026-10-12

### 修复

- WebGPU recorder 在异常销毁活动 Render/Compute Pass 时先结束原生 Pass 再释放，避免 Dawn 命令缓冲失效；
- 增加 Render Pass 异常销毁浏览器回归、Chrome WebGPU smoke 和 tutorial-06 验收；
- 固化 RenderDoc CLI `.rdc` 捕获与缺失时继续运行的 no-op 诊断路径。

### 边界

- WebGPU Timestamp 明确保持不支持；Vulkan Timestamp 保持现有支持；
- 不新增公共 ABI、RenderDoc/Vulkan/Dawn 依赖、Bindless、SVT 或纹理驻留能力。

## 0.57.0 - 2026-10-09

### 改进

- 固化内部 Frame Trace schema、丢事件/flush 失败摘要和事件顺序校验；
- 增加 Frame Trace 校验器契约测试，覆盖有效、截断、未知 schema 和乱序序列；
- 统一 Linux/Windows CI 失败诊断附件，保存 Trace、资源测试日志和运行元数据；
- 保留 WebGPU tutorial-06 多帧、时间戳和命令缓冲有效性门禁，并补充 RenderDoc 手动验收清单。

### 边界

- 不新增公共诊断、Frame Trace、RenderDoc、Vulkan、Dawn 或 Bindless ABI；
- RenderDoc 仍是用户安装的可选开发工具，不随 SDK 或 Runtime Bundle 发布；
- Windows Vulkan 硬件上的实际 RenderDoc capture 未在本次托管环境完成，需后续手动补验。

## 0.56.0 - 2026-10-09

### 新增

- 增加默认关闭的内部 Frame Trace，关联帧上下文、命令、资源生命周期、时间戳和诊断事件；
- 增加 Vulkan Debug Label、对象命名和可选 RenderDoc 动态桥接，不引入公共 RenderDoc/Vulkan/Dawn 依赖；
- 增加 WebGPU Debug Group、错误诊断和能力缺失记录；
- 增加 Model Viewer 诊断参数、RenderDoc 测试替身、Frame Trace 校验器和 CI 失败附件路径。

### 边界

- Frame Trace 是 0.x 开发期 JSONL 格式，不属于公共 ABI，也不承诺跨版本持久化兼容；
- RenderDoc 仅作为开发期可选工具，不随 Granit SDK 或 Runtime Bundle 发布；
- WebGPU 不模拟 RenderDoc 捕获，Bindless 继续是 Vulkan 内部实验，传统 Bind Group 和 WebGPU 回退保持不变。

## 0.55.0 - 2026-10-08

### 验证

- 增加 Vulkan 内部 Bindless Descriptor 的 8/64/512 逻辑槽位压力、批量更新、延迟回收和容量耗尽验证；
- 增加 Bindless 与传统 Bind Group 的真实 compute dispatch GPU timestamp 对照和 readback 校验；
- Linux CI 显式执行 Bindless 专项并在缺少 `glslc` 时明确 skip；Windows/Linux SDK、Vulkan Runtime、
  Emscripten browser smoke 和安装 Consumer 全部通过。

### 边界

- 传统 Bind Group 继续是默认路径，WebGPU/Emscripten 不模拟 Vulkan Bindless；
- 不新增公共 Bindless ABI，不进入 Descriptor Buffer、SVT/纹理驻留或 Vulkan 公共接口；
- 当前 GPU 时间结果没有跨平台稳定收益证据，Bindless 继续留在 Vulkan 内部实验范围。

## 0.54.0 - 2026-10-08

### 验证

- 增加仅供 Vulkan 后端内部使用的 sampled texture/sampler Descriptor Indexing 实验，验证索引采样、
  显式 Shader/Pipeline 变体和 GPU 完成点后的资源槽位回收。
- 完成传统 Bind Group 与 Bindless descriptor 更新基线；当前数据未证明 Bindless 有稳定收益，
  因此传统 Bind Group 继续是默认路径。

### 边界

- 不新增公共 Bindless ABI，不改变 WebGPU/Emscripten 的 Bind Group 模型；Linux/Lavapipe 的重复
  基准和真实大规模端到端对照留待后续版本。

## 0.53.0 - 2026-10-07

### 新增

- 增加内部 CPU Resource Table 原型，验证索引 generation、类型、Renderer 归属、容量和延迟回收。
- 增加后端无关 Descriptor Indexing 能力位和 `12_bindless_probe` 教程，明确显示传统 Bind Group
  回退状态。

### 边界

- 本版本不启用默认 Bindless，不新增资源表公共 ABI；真实 Vulkan Descriptor 数组采样因资源索引、
  Shader/Pipeline 变体契约尚未稳定而延期。

## 0.52.0 - 2026-10-07

### 验证

- 增加真实 `pbr_textured` 片元采样压力基线，覆盖 8/64/512 材质规模、五类纹理绑定和实际 Draw。
- 传统 Bind Group 继续作为默认路径；基于本轮数据暂不启动 Resource Table/Bindless 原型，不新增公共 ABI。
- Windows/Linux SDK、锁定 Vulkan Runtime Bundle、SHA-256 校验和公开 Release 资产复核全部通过；
  Emscripten WebGPU 目标编译通过。

## 0.51.0 - 2026-10-07

### 变更

- 完成 RenderPipeline 的独立 Consumer、资源生命周期和跨 Renderer 契约验收；本版本不新增公共 ABI。
- 明确 Material、Scene、Mesh、Canvas、Text Draw List、Debug Draw 和 Environment Map 的所有权、
  错误与录制边界。

### 验证

- Windows Clang shared/static 的 RenderPipeline API、实际渲染、安装 Consumer、发布准备和
  Vulkan Runtime Bundle 检查通过。
- 继续保持 Bindless、Clustered Forward、SVT/纹理驻留和 Vulkan SDK/驱动分发在版本范围之外。

## 0.50.0 - 2026-10-07

### 变更

- 明确 Core、Math、Renderer 和 Window 的长期候选范围；RenderPipeline 保持观察候选，AssetTools 和
  第三方 Integration 保持实验性。
- 明确 0.x component 兼容策略、C ABI 结构扩展规则和 C++ 包装迁移规则；本版本不冻结整个 ABI。

### 文档

- 增加 API/ABI 稳定候选、兼容策略和稳定候选证据的统一索引。

## 0.49.0 - 2026-10-07

### 修复

- `copy_readback_result` 对非零长度结果拒绝空目标缓冲区，并保持容量不足时返回所需大小。

### 文档

- 增加 Readback Batch Reference，明确 `buffer::map`、异步回读、容量查询、取消和资源生命周期契约。

## 0.48.0 - 2026-10-07

### 新增

- 增加 Runtime Bundle 部署指南，明确 Windows/Linux 目录布局、SHA-256 校验、Loader 选择和
  Validation Layer 诊断。
- 增加安装 SDK 的 C11/C++20 Consumer 失败模式测试，并在 Windows/Linux shared/static CI 中使用
  已发布 Runtime Bundle 验证 Consumer 启动路径。

### 验证

- 收口 `09_particles`、`10_transparency` 和 `11_capabilities` 的现有能力回归，不新增公共 ABI。
- 明确 Vulkan Loader/Validation Bundle 的部署边界，以及 SVT/纹理驻留职责继续由 Gneiss 管理。

## 0.47.0 - 2026-10-06

### 新增

- Vulkan Loader 支持 `system`、`bundled`、`auto` 和 `none` 运行时选择，并支持显式 Loader 路径。
- 增加独立的 Windows/Linux Vulkan Runtime Bundle 构建、许可证、manifest 和 SHA-256 校验流程。
- 增加 `GRANIT_VULKAN_VALIDATION=off/auto/on` 与私有 Validation Layer 路径配置，不改变公共 ABI。

### 修复

- 验证层缺失时，`auto` 模式会降级为无验证层并发出诊断；`on` 模式会明确返回不支持。

## 0.46.0 - 2026-10-06

## 0.45.0 - 2026-10-05

## 0.44.0 - 2026-09-30

### 新增

- 新增以所选 Texture Asset 变体为基址的完整负载上传入口，支持直接上传非零偏移的局部变体；旧入口
  的完整 Payload 基址语义保持不变。

## 0.43.0 - 2026-09-30

### 修复

- 修正 MASK 阴影 MaterialConstants 的顶点/片元阶段可见性，消除 Vulkan `VUID-07988`。
- Vulkan 设备选择现在查询并启用标准 Alpha Cutoff Shader 所需的
  `shaderDemoteToHelperInvocation`；不支持该特性的设备不会创建非法逻辑设备。

## 0.42.0 - 2026-09-29

## 0.41.0 - 2026-09-29

### 新增

- 标准 PBR 支持 OPAQUE、MASK 和 BLEND、双面材质、逐贴图 UV0/UV1 与独立 Sampler，以及可选
  `COLOR_0` 顶点色；Model Viewer 的 glTF 导入路径直接映射这些核心语义。
- 自动 RenderPipeline 增加线性 HDR 透明阶段，按 View 从远到近稳定排序，使用预乘 Alpha 混合，
  并从阴影投射列表排除 BLEND 材质。

### 修复

- 修正负缩放和反射实例的切线空间手性、正面绕序与奇异变换处理，避免法线贴图和剔除方向错误。

### 变更

- 标准 PBR Material 模板升级为 v9；复制或缓存旧模板的调用方需要使用随 SDK 发布的新
  `pbr_standard.grmat` 与 `pbr_standard.grshlib` 重新构建材质资产。

### 文档

- 明确透明 PBR 的排序、深度、混合、阴影、指标和对象级排序限制，并同步后端能力矩阵。

## 0.40.0 - 2026-09-29

## 0.39.0 - 2026-09-28

### 新增

- Command Recorder 新增单次 Draw、Indexed Draw 与 Dispatch Indirect，Vulkan 和 WebGPU 均校验
  Indirect Usage、对齐、范围、资源所属关系和 Pass 状态。
- Frame Context 新增按真实在途槽复用的 Transient Buffer Slice，支持一帧内 Compute 生成并由
  Vertex、Index 或 Indirect 阶段消费临时数据。
- 新增 GPU Marching Cubes 跨后端教程，以 Compute、Atomic、Transient Buffer 和 Draw Indirect
  生成并绘制动态 Metaballs 网格；六个教程统一使用交互面板、相机和确定性 Smoke。

### 变更

- Example Asset System 收敛为异步 `asset_manager::load<T>()`，平台 Source 与格式 Loader 通过注册
  组合，并统一资源及批次进度、取消、依赖与缓存语义。
- Instancing 教程可以在单次实例 Draw 与逐对象 Draw 之间切换，并通过动态实例范围只改变提交数量。

### 文档

- 增加 GPU Marching Cubes 教程，并记录 Indirect 命令、Transient Buffer 生命周期、跨后端同步及
  Fragment SDF Raymarch 与显式网格生成的差异。

## 0.38.0 - 2026-09-28

### 新增

- 新增正式的 Vulkan/WebGPU Backend Capability Matrix，并公开 `max_color_attachments`，调用方可在
  创建多颜色附件管线前查询设备限制。
- WebGPU 补齐 Point/Line/Triangle 非索引拓扑、多个颜色附件、独立 Blend/Write Mask、R8/RG8、
  sRGB、D16 格式，以及 Write-Only RGBA8/RGBA16F Storage Texture。

### 变更

- Storage Texture Layout Entry 直接携带格式和访问方式；当前 0.x 开发阶段只维护最新公共 API，
  不再保留尚未稳定的历史结构与导出符号兼容测试。
- WebGPU Pipeline 与 Render Pass 的内部描述统一为附件数组，无法准确映射的能力继续明确返回
  `GRANIT_ERROR_UNSUPPORTED`。

### 修复

- 修正 WebGPU 多颜色附件、格式映射、Storage Texture 绑定和命令录制路径，并补充浏览器 MRT、
  Storage Texture 与异步 Readback 像素验收。
- 软件 WebGPU 异步 Pipeline 创建失败时继续回退到同步创建；Linux CI 的外部 Instance 限制不再
  导致后续验收误报。

### 文档

- 更新 Shader、Surface、Pipeline、Renderer 与兼容策略文档，明确两个后端已支持和明确不支持的
  能力边界。

## 0.37.0 - 2026-09-25

### 新增

- 新增 Instancing、Raymarch 与 Metaballs 三个跨后端特性教程；桌面 Vulkan 与浏览器 WebGPU
  编译同一份 C++ 主体源码，并通过 HLSL-first Shader Library 提供对应后端 Shader。
- 三个教程均提供确定性 Smoke 模式与浏览器多帧、特性状态、Resize 和 WebGPU validation 验收，
  Instancing 使用单次索引实例绘制，Raymarch 与 Metaballs 使用全屏三角形展示程序化效果。

### 文档

- 新增三个特性教程的连续说明与 API 能力审计；现有接口可以表达本轮效果，Indirect
  Draw/Dispatch 作为后续独立设计候选，不在本版本扩展公共 API。

## 0.36.0 - 2026-09-25

### 新增

- 新增公共 C++20 数学函数头 `granit/math/functions.hpp`，提供渲染常用的向量、矩阵、变换、
  右手观察矩阵以及 `[0, 1]` 深度范围投影函数，并明确无效输入的失败语义。
- 新增公共 API 稳定等级清单与自动分类检查，区分长期保留候选、观察期、实验性和内部接口；
  Window 平台能力矩阵与弃用规则现在具有统一的权威来源。
- Core、RenderPipeline 与 Window 新增 0.36.0 精确 ABI 快照；安装 SDK Consumer 扩展双窗口、
  Surface 重建和无效原生句柄输出保持不变等生命周期契约。

### 变更

- Renderer、Model Viewer、Tutorial 与相关测试统一使用公共数学接口，移除源码树中含义重叠的
  私有数学实现。

## 0.35.0 - 2026-09-25

### 新增

- Core、RenderPipeline 与 Window 新增按 component 维护的 0.35.0 x86_64 C 结构布局快照，覆盖
  Windows/Linux 上的 MSVC、Clang 和 GCC，并与同版本精确导出符号快照共同形成稳定候选证据。
- 新增稳定候选负向行为契约，固定非法描述、无效所有者和创建失败清空输出句柄的结果语义；安装
  SDK Consumer 新增 Window C++20 RAII 生命周期路径。

### 修复

- `scripts/msvc.ps1` 现在显式选择 Visual Studio `link.exe`，避免 Ninja 配置受 PATH 中 GNU
  `ld.exe` 或 Git `link.exe` 干扰。

### 文档

- 新增稳定候选契约证据入口，分别记录 Core、Window、RenderPipeline 和 AssetTools 的当前结论；
  本版本仍处于 0.x，不宣布 ABI 冻结。

## 0.34.0 - 2026-09-25

### 新增

- Core、RenderPipeline、Window 与 AssetTools 新增统一的 0.34.0 导出快照和跨版本 ABI 门禁；稳定
  候选 component 禁止删除历史符号，实验性 component 的移除必须与显式清单完全一致。
- 安装后的 AssetTools C11/C++20 Consumer 会编译统一结果信息结构与查询路径，并由 ABI 测试锁定
  公开结构布局。

### 变更

- Material、Texture、Environment 和 Shader Library 的构建结果统一通过强类型 `result_info` 与单个
  `result_get_info` 查询；C++ 包装统一提供 `info()`，原有语义化便利访问器复用该查询。
- 示例公共 C++ 路径继续使用 `renderer_ref`、`window_ref` 等强类型引用，裸句柄只保留在明确的
  C ABI、原生互操作和身份验证边界。

### 移除

- 实验性的 AssetTools component 删除 0.33.0 中 Material、Texture、Environment 的十个分散结果
  getter。迁移方式见[0.33 到 0.34 迁移指南](https://github.com/synchronized/granit/blob/5416b6d21e10ec63f9804a3400130942998dc426/legacy/docs/guides/migrate-0.33-to-0.34.md)。

## 0.33.0 - 2026-09-25

### 新增

- Shader Library 源构建新增可拥有的结果句柄和 C++ RAII 包装；缓存命中、失败 Shader 逻辑名称与
  DXC/Tint 诊断现在可由 API 查询，`granit_asset_tool` 会输出同一诊断。
- 安装后的 AssetTools component 新增 `granit_SHADER_ASSETS_MODULE`，独立 CMake Consumer 可通过
  `granit_add_hlsl_shader_library()` 复用源码树的 HLSL-first Library 构建声明。

### 变更

- Windows、Linux 与 Release Workflow 统一通过仓库内 Action 恢复和校验 Shader 工具链，并消费
  动态返回的根目录，不再硬编码工具链版本目录。
- 纯文档和版本身份 Pull Request 由 Quick Check 验证，不再自动启动完整平台矩阵；手动矩阵和正式
  Release 的完整验证保持不变。

## 0.32.0 - 2026-09-25

### 新增

- 新增只依赖安装后 SDK 的 Triangle Consumer，使用同一 HLSL 清单与逻辑 Shader 名称覆盖
  `.grshlib` 重建、Graphics Pipeline、Draw、Present 和确定性像素回读。
- Windows/Linux shared SDK 现在包含实验性的 AssetTools component 与 `granit_asset_tool`；锁定的
  DXC、Tint 工具链保持独立按需下载，不成为应用运行时依赖。

### 修复

- 发布准备脚本只更新 README 的当前版本提示和 Release 链接，不再误改历史版本说明；PowerShell
  与 Bash 入口共享同一个带唯一锚点校验的变更器。

### 变更

- 安装包验收新增 Window Triangle、HLSL Shader Library 重建和上下异色像素方向检查；正式 Release
  在打包前执行相同 Consumer 矩阵。

## 0.31.0 - 2026-09-25

### 新增

- 新增只依赖安装后 `granit::window` CMake component 的独立 C++ Window Quickstart，展示 Window、
  Surface、Swapchain、Frame Context、清屏提交与 Present 的完整公共 SDK 路径。

### 变更

- shared SDK 安装验收现在会配置、构建并运行独立 Window Quickstart，验证动态库定位和真实三帧
  呈现；Linux CI 在虚拟显示环境中执行相同消费端程序。
- 示例私有 Asset System 明确 Mount、逻辑路径、Desktop/Web Source、glTF 相对资源与 Shader
  Library 的职责边界，并锁定规范化诊断位置。
- Model Viewer 的场景值和采样配置统一使用 C++ 强类型包装；裸句柄只保留在 C ABI 浏览器验收钩子
  和资源身份单元测试中。

## 0.30.0 - 2026-09-25

### 新增

- Window 描述新增可扩展 Target，可在 Emscripten 上通过 Canvas selector 创建多个 Window；几何、
  输入、原生查询和 Surface 创建共享同一目标身份，重复 selector 会返回资源占用。
- Window component 新增可选 SDL3 后端；桌面与 Emscripten 应用可继续使用同一套 Window、Input、
  Surface 和托管 Loop 接口，SDL3 类型不会进入公共头或基础依赖面。
- 新增仓库私有的 Example Application 与统一 Asset System，示例业务使用逻辑 Mount 和请求模型，
  文件系统、打包资产与 Web Fetch 的来源差异由内部实现处理。
- 教程收敛为 01 Cube 与 02 PBR Assets 两个特性入口，分别使用原创 CC0 木箱纹理和 Khronos CC0
  Suzanne 资产；完整异步 Model Viewer 回到 Samples。

### 变更

- Model Viewer 的 Desktop/Web 入口现在共享唯一 `viewer_application` 状态机、Viewer Session、
  Render Service、ImGui 前端和帧构造；平台入口只选择 Window/Renderer 后端、资产位置及
  threaded/inline 执行策略。
- 文档新增 Frame、Frame Context、Command Recorder、Swapchain 与 Render Pipeline 的统一分层
  说明，并将教程学习路线收敛到单一索引。
- 正式 Release 只提供 Windows 与 Linux x64 的共享库 SDK；静态库继续支持源码构建，并由平台 CI
  和安装 Consumer 验证。

## 0.29.1 - 2026-09-23

### 修复

- Render Pipeline 在方向光阴影体积内没有投射物时会清除并继续使用有效阴影图，场景清屏、可见
  物体、后处理、Debug Draw 与 Canvas/UI 可以继续提交和呈现，不再持续返回
  `GRANIT_ERROR_NOT_READY`。

## 0.29.0 - 2026-09-23

### 新增

- 新增 02 Triangle、03 Texture、04 Depth/Camera、05 Mesh、06 Material/Lighting、07 Render
  Pipeline 和 08 ImGui 线性教程；每章都有独立可运行源码和桌面 Smoke，完整学习路径从窗口清屏
  延伸到 PBR 场景与交互式工具界面。
- Tutorial 08 复用统一 Window Loop、输入事件和 Canvas 路径验证浏览器 WebGPU，覆盖 Font Atlas、
  自定义 Texture ID、多帧渲染、指针输入与 Resize。
- 新增 09 Model Loading 教程，使用离线 glTF 与外部 Buffer 演示 CPU Scene 解析、GPU Mesh、完整
  PBR Material、节点变换、自动相机取景和 Render Pipeline 提交。
- Mesh API 新增命令录制期间使用的 `bind` 和 `draw`；C++ 包装直接接受 `command_recorder&`，
  低层自定义绘制无需提取 Mesh 或 Recorder 的 C ABI 句柄。

### 变更

- Shader Library 归档现在直接保存 Library 与 Shader 逻辑名称；运行时可按名称创建 Shader，
  Material Builder 直接读取 `.grshlib`。独立 `.grshidx.json`、`index-ids` 和生成 Shader ID include
  已删除，内容 ID 只保留为缓存、Material 包与高级接口的内容身份。
- 教程和 Model Viewer 的普通 C++ 路径统一使用 RAII 对象、`renderer_ref` 及 Mesh、Material、
  Scene、Texture View、Canvas 等强类型引用；原始句柄转换集中保留在 C 回调和 Web C 平台壳边界。
- Model Viewer 已迁移为 Tutorial 10，并由 `granit_tutorial_10_model_viewer`、
  `granit_tutorial_10_model_viewer_web` 和 `granit_tutorial_10_model_viewer_offscreen_acceptance`
  接管桌面、浏览器与离屏入口；`examples/samples` 只保留独立的 ImGui 集成示例。
- 删除已由 Tutorial 01/02 和自动测试覆盖的 Minimal Renderer 与离屏 Triangle 重复示例。

### 兼容性与迁移

- `.grshlib` 已升级到 schema 2，旧归档需要重新生成；按内容 ID 创建 Shader 的旧入口、Shader
  索引 API、`--index` 与 `--shader-index` 参数已经删除或改名。完整步骤见
  [从 0.28 迁移到 0.29](https://github.com/synchronized/granit/blob/5416b6d21e10ec63f9804a3400130942998dc426/legacy/docs/guides/migrate-0.28-to-0.29.md)。

## 0.28.1 - 2026-09-23

### 修复

- Vulkan 后端现在把公开的 Y 向上逻辑裁剪空间转换为负高度原生 Viewport，并同步转换 Front Face；
  RenderPipeline 主场景、Tone Mapping、Debug Draw 与 Canvas 因此保持相同方向，调用方无需按后端
  修改相机或 UV。

## 0.28.0 - 2026-09-23

### 新增

- Window component 新增可选跨平台托管 Loop；Win32、XCB、Wayland 与 Emscripten 可以复用同一个
  应用 Tick 和 Shutdown 生命周期，同时保留已有的手动事件循环入口。
- 新增从 Renderer、Window、Surface、Swapchain 到清屏呈现的 Tutorial 01，并使用同一份应用 Tick
  验证 Windows/Linux 桌面与 Emscripten 浏览器流程。

### 变更

- C++ 基础资源及 Mesh、Material、Scene、Render Pipeline、Canvas、Debug Draw、Text 等高层包装
  可直接以 `renderer&`、`surface&`、`texture&`、`window_system&` 等父对象初始化；常规使用路径
  不再要求提取 C ABI 句柄，`native_handle()` 继续用于显式 C API 与第三方互操作。
- C++ Texture 与 Texture View 新增不可销毁的 `texture_ref` / `texture_view_ref`；Swapchain 可按
  `acquired_frame` 返回带帧生命周期约束的 `swapchain_backbuffer`，Rendering Attachment 统一接收
  借用 View。
- C++ Graphics/Compute Pipeline 描述使用强类型 Shader 与 Pipeline Layout 引用；Command Recorder
  可直接绑定拥有型 Pipeline，不再要求普通渲染路径提取其 C ABI 句柄。
- C++ Bind Group 资源限制为 Buffer、Texture View 和 Sampler 借用引用；Pipeline Layout 与
  Recorder 的单组绑定支持强类型 Layout/Group，不再要求手工建立裸句柄数组。
- Window C++ 包装不再把 `window_event` 和 `input_event` 直接别名到 C ABI 结构；事件类型、按键动作、
  物理键和逻辑键使用 scoped enum，并由 `window_system::poll` 在 ABI 边界完成转换。C API 与布局
  保持不变。
- Window 原生互操作改为 Win32、XCB、Wayland 与 Emscripten 各自的版本化快照结构；每次查询返回
  同一平台的一组关联值，XCB Window 保持整数类型，C++ 重载直接接收 Window RAII 对象。

### 兼容性与迁移

- C++ 事件循环需使用 `window_event_type`、`input_event_type`、`key_action`、`physical_key` 和
  `logical_key`，不再把 C 宏与 C++ 事件字段混用；使用者重新编译并替换比较表达式即可。
- 原生窗口调用需把 `granit_window_get_win32/xcb/wayland` 替换为对应的
  `granit_window_get_native_*`，并从输出快照读取字段；旧接口不再保留。

## 0.27.0 - 2026-09-21

## 0.26.0 - 2026-09-21

### 新增

- Window component 新增 Emscripten 后端；浏览器应用可以通过与 Win32、XCB、Wayland 相同的
  Window System、Window、输入轮询和 `granit_window_create_surface` 接口管理默认 Canvas。

### 变更

- Emscripten 安装包现在提供 `Window` component；浏览器 Model Viewer 已移除私有 DOM 输入和
  Canvas Surface 创建路径，统一使用公共 Window 接口。

## 0.25.0 - 2026-09-16

### 变更

- Window System 现在统一管理窗口与输入事件，显式 `process_events` 同时填充两套队列；
  Granit Window 可以直接创建 Renderer Surface。
- Renderer 创建描述以平台无关的呈现模式开启 Surface 能力；原生 Window getter 和原生
  Surface 描述移至显式包含的高级头。

### 兼容性与迁移

- 删除独立 `Input` component、运行时和旧公共头；`surface_types` 改为
  `presentation_mode`，SDL3 `query_surface_type` 入口也已删除。使用者需重新配置、编译，
  并按[0.24 到 0.25 迁移指南](https://github.com/synchronized/granit/blob/5416b6d21e10ec63f9804a3400130942998dc426/legacy/docs/guides/migrate-0.24-to-0.25.md)更新事件循环和呈现创建。
- 当前版本仍处于 0.x，不承诺 Core、RenderPipeline、Window 与 AssetTools 的稳定 ABI。

## 0.24.0 - 2026-09-15

### 变更

- 开发测试将简单 Smoke 收敛为离屏 GPU 与窗口 Render Pipeline 两条端到端路径；Window
  component 统一覆盖 Win32、XCB 与 Wayland 的 Surface、Swapchain 和帧生命周期。
- AssetTools 公共头统一移至 `<granit/asset_tools/...>`，正式 CLI 与 SDK、私有格式实现和测试
  Fixture 工具按交付边界分目录组织；AssetTools 六类结果句柄统一校验资源类型、generation 与槽位。

### 修复

- 修正 Web ImGui Canvas 材质常量缓冲区大小，避免 WGSL 绘制因缓冲区不足而显示黑屏；嵌套
  ImGui 折叠项的悬停背景改为低对比度灰色。
- 修正 Shader Library 在 GPU 延迟回收已销毁 Shader 时的资源占用误判，防止示例关闭时报告
  级联释放。

### 兼容性与迁移

- 使用旧 `<granit/tools/...>` 公共头或 `granit::tools` 命名空间的源码需改用
  `<granit/asset_tools/...>` 和 `granit::asset_tools` 后重新编译；C ABI 函数名和已发布资产格式不变。
- 当前版本仍处于 0.x，不承诺 Core、RenderPipeline、Window、Input 与 AssetTools 的稳定 ABI；
  SDL3 和 ImGui Integration 继续作为实验性 component 提供。

## 0.23.0 - 2026-09-14

### 变更

- Render Pipeline 现在接受没有可见 Renderable 的有效 View，仍会清除场景目标、执行 Tone Mapping、
  绘制 Canvas 与 Overlay，并提交调用方提供的 Frame。
- 空 Opaque pass 会建立 clear-only Rendering，并在 1x/4x MSAA 下完成确定的 Color、Depth 和
  Resolve 输出；自定义 Opaque 回调仍按阶段执行并接收空数组。
- 仓库资产按作者输入、已提交生成快照和测试 Fixture 分目录保存；SDK 安装资产目录与内容
  保持不变。

### 修复

- 修复旧 CMake 缓存分别保存 DXC 与 Tint 路径时，Render Pipeline 错误启用源码 Shader 生成并因
  缺少统一 Toolchain 根目录而配置失败的问题。
- 仓库 Shader Library、索引、内容 ID 与 Material 快照已使用锁定 Shader Toolchain 重新生成，
  并将 PBR Material 模板版本更新为 4。

## 0.22.0 - 2026-09-14

### 新增

- 新增可安装的 `AssetTools` component、`granit::asset_tools` 目标和统一 `granit_asset_tool`，覆盖
  Shader、Material、Texture 与 Environment 的确定性构建、检查、诊断和调试导出。
- Shader Toolchain 新增 `off`、`system`、`auto`、`download` 四种获取模式，以及可安装的 CMake
  解析模块、锁定发布身份和带双层摘要校验的并发安全下载缓存。

### 变更

- ShaderTools API、目标与 CLI 迁入 AssetTools，Compiler 和 Library Builder 统一接收 Toolchain
  根目录；Material、Texture 和 Environment 不依赖 DXC/Tint。
- Texture 离线编码从 Core 迁入 AssetTools；GRENV 格式实现移入共享私有资产层，旧 Material 和
  Model Viewer Environment 独立工具已删除。

### 兼容性与迁移

- 0.21 Consumer 必须重新编译并更新工具目标、符号和命令名。完整步骤见
  [从 0.21 迁移到 0.22](https://github.com/synchronized/granit/blob/5416b6d21e10ec63f9804a3400130942998dc426/legacy/docs/guides/migrate-0.21-to-0.22.md)。

## 0.21.0 - 2026-09-13

### 新增

- 新增确定性的 `.grshlib` v1、公共 Shader Library C/C++ API，以及由 Renderer 按后端和能力选择、
  校验并缓存 Shader 载荷的路径。

### 变更

- Shader Object 已退出 Core 公共接口和源码资产目录；Material 源直接记录 Shader 内容 ID、阶段与
  入口，公共及内建 Shader Library 由构建过程生成 Object 后确定性链接。
- Material 改为接收 Shader Library 句柄；`.grmat` v5 显式声明 Frame、Material、Object、Lighting
  绑定组，删除按后端回调 Shader resolver 和按 Pass 名称推断布局。
- `granit_shader_desc` 统一为 `code_format + code + code_size`，一次直接创建只接收一种代码格式；
  跨后端选择由 Shader Library 完成。
- 静态 Shader 功能由 Pass 与 Feature 选择，数值、纹理和 Sampler 更新不创建 Pipeline；
  Canvas 在内部处理左上原点投影，材质和应用无需按后端修改坐标。
- Canvas、Model Viewer、构建树和安装包直接消费 `.grshlib`。`.grshaderobj` 与 sidecar 只作为离线
  中间结果，不再作为 RenderPipeline 运行时资产发布。
- 浏览器 WebGPU 内部删除历史 Provider ABI、查询符号、函数表和 dispatch；domain adapter 直接
  调用后端私有 Context，并使用互不混用的强类型资源句柄。
- ShaderTools 统一 WGSL/HLSL Compiler API，并移除 GLSL/glslang 前端、工具链配置和打包内容。
- ShaderTools 将编译结果与反射拆为独立句柄和头文件；C++ 反射字段改用强类型枚举，编译结果可直接
  查询 SPIR-V 与 WGSL 载荷。
- ShaderTools 将 `.grshaderobj` 收敛为 Library Builder 私有缓存格式；公共 Compiler 只负责编译和
  诊断，标准 CLI/CMake 作者入口只接受 HLSL 与 Library 源清单。
- Shader Object 导入、低层链接和 Object ID 命令移入仅测试构建的 fixture 工具，不再编入标准
  `granit_shader_tool`。
- `assets/shaders`、`src/pipeline/shaders` 和 `examples/assets` 删除已提交的 SPIR-V/WGSL 派生载荷；
  无工具链构建所需的后端快照集中到不安装的测试夹具目录。
- ShaderTools 新增独立 Library Builder C/C++ API；`granit_shader_tool` 按命令拆分实现，Library
  命令只负责把参数转换为 SDK 描述并映射退出码。
- Shader、Texture、Environment、Material Archive 和 Pipeline Warmup 共用 Core 内容摘要类型与
  SHA-256 实现；领域 API 保留各自的内容 ID 和缓存键名称。

### 兼容性与迁移

- Core 新增五个 Shader Library 相关 C ABI 导出，Material 创建描述的保留字段改为 Library 句柄。
  0.20 Consumer 必须重新编译并重建 `.grmat` 和 Shader 资产；完整步骤见
  [从 0.20 迁移到 0.21](https://github.com/synchronized/granit/blob/5416b6d21e10ec63f9804a3400130942998dc426/legacy/docs/guides/migrate-0.20-to-0.21.md)。

## 0.20.0 - 2026-09-10

### 新增

- 新增按 `examples/common` 与 `examples/samples` 分层的示例框架；Model Viewer 和 ImGui 提供
  Vulkan 桌面与 WebGPU 浏览器入口，并可独立构建和验收。
- ShaderTools 的 HLSL 编译描述支持末尾追加的预处理宏定义；宏集合进入确定性缓存身份。

### 变更

- 仓库 Shader 统一由构建过程生成 `.grshader` 清单及目标后端 sidecar；材质特性在生成阶段选择
  textured/untextured 等变体，运行时只加载打包结果。
- Model Viewer 在渲染背压期间保留输入增量并消费最新状态，桌面与浏览器共享相机、状态和加载
  语义；Web 面板补齐光照、进度、取消和诊断。
- Emscripten 分别验证平台 Smoke、正式 Model Viewer 和 ImGui，避免软件 WebGPU 外部实例在多个
  浏览器会话之间串扰。

### 修复

- 修复 WebGPU Canvas 的 Y 轴投影与左上原点裁剪不一致，以及 Canvas WGSL 未采样字体和自定义
  纹理导致文字方块、纹理纯白的问题；新增 ImGui 固定画面的 Vulkan/WebGPU 视觉回归。
- 开发 preset 现在会获取 Model Viewer 锁定的 glTF 私有依赖，修复全新构建目录无法直接配置的
  问题。

### 兼容性与迁移

- Frame 信息查询统一为 `granit_frame_get_info(renderer, frame, info)`，不再要求 Swapchain 句柄；
  删除 `granit_frame_get_slot_info` 导出。0.19 Consumer 必须改用新签名并重新编译；完整说明见
  [从 0.19 迁移到 0.20](https://github.com/synchronized/granit/blob/5416b6d21e10ec63f9804a3400130942998dc426/legacy/docs/guides/migrate-0.19-to-0.20.md)。

## 0.19.0 - 2026-09-07

### 新增

- 新增版本化 Texture Asset Manifest、确定性编码和严格检查接口，稳定描述逻辑纹理、GPU 格式
  变体、内容 ID、负载摘要及逐 mip/数组层布局。
- 新增 Renderer 驱动的纹理变体选择，按清单顺序、设备格式能力、用途和 feature 要求选择首个
  兼容变体，缺少能力时明确返回 `UNSUPPORTED`。
- 新增逐 mip Texture Asset 写入 Upload Batch 的公共 C/C++ 接口，复用既有同步或异步提交、取消、
  背压及资源保活契约。

### 变更

- Manifest 检查拒绝未知版本、截断、尾部数据、整数溢出、重复或重叠子资源、不完整 mip 链及
  与格式块布局不一致的数据。
- Granit 只处理调用方持有的 Manifest 与已转码 GPU 负载；文件、网络、缓存、容器解析、运行时
  转码和最终资源切换仍由上游资产系统负责。

### 兼容性与迁移

- Core 新增四个 C ABI 导出和五个公共值结构。项目仍处于 0.x，Consumer 应重新编译并将 CMake
  请求版本更新为 0.19；Texture Asset Manifest v1 是新格式，不替代 KTX2、DDS 或图片容器。

## 0.18.0 - 2026-09-07

### 新增

- 新增 BC1、BC3、BC5、BC7、ETC2 RGBA8 与 ASTC 4×4 压缩纹理格式，并提供 UNORM/SRGB
  颜色空间变体。
- 新增格式块 Footprint、紧密数据布局计算和设备格式能力查询；上游可依据真实设备支持选择资产
  变体，无需复制 Granit 私有布局规则。
- Vulkan 与浏览器 WebGPU 的同步写入、Upload Batch、异步上传和 Command Recorder 复制统一支持
  压缩块布局、边缘 mip 与数组层跨度。

### 变更

- 开发工作流新增按改动范围选择的 `Quick Check`，并统一 Emscripten、Shader 工具链及正式打包的
  编译缓存。
- Release 改为不可变候选晋级：手动候选构建记录 tag、commit、run ID 与 SHA-256，正式标签只
  发布完全匹配的已验证产物，不再重复构建四套 SDK。
- Emscripten Chrome 验收显式覆盖软件 WebGPU 适配器的异步 Pipeline 已知失败与同步创建降级。

### 兼容性与迁移

- Core 新增格式枚举、能力结构和两个 C ABI 导出。项目仍处于 0.x，Consumer 应重新编译并将
  CMake 请求版本更新为 0.18。压缩纹理读回和运行时 Mipmap 生成暂不支持。

## 0.17.0 - 2026-09-06

### 新增

- 浏览器 WebGPU 使用原生异步 Render/Compute Pipeline 创建，Vulkan 后台任务与 WebGPU Future
  通过同一私有 HAL 接入公共 Pipeline Warmup 状态机。
- 新增从公共 Material 把实际变体加入 Pipeline Warmup 批次的入口，浏览器 Model Viewer 在首帧
  前预热标准 PBR 变体并显示真实进度。

### 变更

- 异步操作在完成、取消或 Renderer 销毁前保留 Shader、Pipeline Layout 和创建描述，两个后端
  使用一致的逐项结果和资源生命周期。
- 严格非阻塞能力只在后端完整满足契约时报告；软件 WebGPU 无法异步编译时明确降级并返回诊断。

### 兼容性与迁移

- 0.16 Consumer 可以继续使用原有 Pipeline Warmup API；使用材质变体入口或 WebGPU 原生异步
  预热时按[从 0.16 迁移到 0.17](https://github.com/synchronized/granit/blob/5416b6d21e10ec63f9804a3400130942998dc426/legacy/docs/guides/migrate-0.16-to-0.17.md)处理事件推进和资源生命周期。

## 0.16.0 - 2026-09-06

### 变更

- Vulkan 异步 Upload/Readback Batch 在后端槽位饱和时立即返回可重试的 `NOT_READY`，不再等待
  调用线程；批次数据和资源保活状态保持完整，可在事件推进后重新提交。
- Vulkan Pipeline Warmup 在私有后台任务中执行冷创建，事件推进仅轮询完成状态，并据此报告
  `NON_BLOCKING_PIPELINE_WARMUP`；WebGPU 在具备原生异步创建链路前继续准确降级。
- 修正异步提交遇到背压时的临时操作回收和批次失败状态，避免操作泄漏或把暂时饱和误判为永久
  失败。

### 兼容性与迁移

- 本版本不新增 C ABI 符号和结构字段，只收紧既有异步 API 的非阻塞行为。调用方应把
  `NOT_READY` 视为背压并在推进 Renderer 事件后重试。完整说明见
  [从 0.15 迁移到 0.16](https://github.com/synchronized/granit/blob/5416b6d21e10ec63f9804a3400130942998dc426/legacy/docs/guides/migrate-0.15-to-0.16.md)。

## 0.15.0 - 2026-09-06

### 新增

- Core 新增有界异步 Readback Batch，统一读取 Buffer 与 Texture 多区域，支持紧密或后端原始布局、
  结果元数据、显式复制和安全取消。
- Core 新增 Pipeline Warmup Batch、逐项结果、缓存命中信息及 32 字节稳定键；Vulkan 与 WebGPU
  通过同一 API 在加载阶段预热图形和计算 Pipeline。
- Renderer Limits 新增异步回读、Pipeline 预热和严格非阻塞预热能力位；调用方无需根据后端名称
  猜测行为。

### 变更

- Model Viewer 离屏验收和纹理回读 Smoke 改用异步 Readback，不再通过同步 Texture Readback 阻塞
  CPU。
- Renderer 资源统计追加 Readback/Pipeline Warmup Batch，取消后的可中止工作进入明确的
  `CANCELLED` 终态。

### 兼容性与迁移

- Core 新增 C ABI 导出、资源类型和 Renderer 能力位；资源统计结构尾部追加字段。0.x Consumer 应
  重新编译。完整步骤见[从 0.14 迁移到 0.15](https://github.com/synchronized/granit/blob/5416b6d21e10ec63f9804a3400130942998dc426/legacy/docs/guides/migrate-0.14-to-0.15.md)。

## 0.14.0 - 2026-09-06

### 新增

- Upload Batch 新增异步提交入口和 move-only C++20 包装；调用方可通过统一异步操作查询完成、失败
  与取消请求状态。
- Upload Batch 描述新增最大暂存字节数和操作数，查询接口可读取当前占用与容量，用于在复制上传
  数据前实施背压。
- Renderer 资源统计追加公开异步操作数量，并将其计入 `total_live_count`，使关闭前泄漏检查覆盖
  Timestamp 和上传操作句柄。

### 变更

- 参考 Render Pipeline 的 GPU 指标改用 0.13.0 异步 Timestamp API，按帧槽轮询并只发布最新完成
  样本，不再同步读取 GPU 结果。
- Vulkan 异步上传通过 fence 非阻塞查询完成；WebGPU 在队列复制输入数据后按相同公共契约完成。
  提前销毁异步操作或目标资源仍由 Renderer 保留到 GPU 工作安全结束。
- Model Viewer 的几何与纹理批次改为异步提交；浏览器验收覆盖渲染、取消回滚、外部资源失败和
  关闭前资源归零。

### 兼容性与迁移

- Core 新增两个 C ABI 导出，并在 Upload Batch 描述尾部追加可选容量字段。0.x Consumer 应重新
  编译并将 CMake 请求版本更新为 0.14。完整步骤见
  [从 0.13 迁移到 0.14](https://github.com/synchronized/granit/blob/5416b6d21e10ec63f9804a3400130942998dc426/legacy/docs/guides/migrate-0.13-to-0.14.md)。

## 0.13.0 - 2026-09-06

### 新增

- Core 新增后端无关的异步操作句柄、非阻塞状态查询、取消请求、结果查询和 move-only C++20
  RAII 包装。
- Timestamp Query 新增异步结果入口；Vulkan 与支持 `timestamp-query` 的浏览器 WebGPU 均通过
  相同公共契约返回 GPU 纳秒结果。
- 浏览器 Model Viewer 增加下载、解析、CPU 资产准备、GPU 上传和 Mipmap 的真实分阶段进度、
  取消及错误阶段报告。

### 变更

- 浏览器 WebGPU 仅在 Adapter 实际暴露且 Device 成功启用 `timestamp-query` 时报告对应能力；
  不支持设备稳定返回 `GRANIT_ERROR_UNSUPPORTED`。
- 浏览器加载阶段在 CPU/GPU 资源边界让出事件循环，加载期间页面可持续重绘并响应取消；失败或
  取消会回滚临时资源。
- Vulkan/WebGPU Smoke 统一验证异步状态、结果码、Timestamp 单调性、共享像素 Fixture 和关闭前
  资源归零。

### 兼容性与迁移

- Core 新增 C ABI 导出及异步操作资源类型，既有持久化资产格式不变。0.x Consumer 应重新编译并
  将 CMake 请求版本更新为 0.13。完整步骤见
  [从 0.12 迁移到 0.13](https://github.com/synchronized/granit/blob/5416b6d21e10ec63f9804a3400130942998dc426/legacy/docs/guides/migrate-0.12-to-0.13.md)。

## 0.12.0 - 2026-09-06

### 新增

- Core 新增 `granit_shader_asset_inspect` 及 C++20 包装，无需创建 Renderer 即可校验 `.grshader`
  并取得内容 ID、缓存键、Stage、Entry Point 和后端变体摘要。
- RenderPipeline 新增公共标准 PBR Schema，稳定公开参数名、常量偏移、纹理特性、Binding、Vertex
  Location 和布局验证接口。
- RenderPipeline 安装标准 `materials/pbr_standard.grmat`，并公开模板版本与内容哈希。

### 变更

- Model Viewer 改为复用公共标准 PBR 材质，不再拥有示例私有模板。
- Package、FetchContent 与 `add_subdirectory` 统一提供 `granit_RENDER_PIPELINE_ASSET_DIR`，构建树
  Consumer 不再需要推导 Granit 源码目录。

### 兼容性与迁移

- Core 与 RenderPipeline 新增 C ABI 导出和公共头文件，既有函数语义及持久化格式不变。0.x
  Consumer 应重新编译并将 CMake 请求版本更新为 0.12。完整步骤见
  [从 0.11 迁移到 0.12](https://github.com/synchronized/granit/blob/5416b6d21e10ec63f9804a3400130942998dc426/legacy/docs/guides/migrate-0.11-to-0.12.md)。

## 0.11.0 - 2026-09-06

### 新增

- 浏览器 WebGPU 补齐 Buffer/Texture 双向复制、Texture 复制、Buffer 填充和运行时 Mipmap；紧密
  行跨度由后端内部适配，不向公共 API 泄漏 256 字节编码约束。
- Emscripten 构建新增正式 `granit_model_viewer_web`，默认加载 Khronos Flight Helmet，支持通过
  URL 参数覆盖模型，并提供浏览器质量面板。
- Renderer Limits 新增 Timestamp Query 能力位和 C++ 便捷查询。

### 变更

- 浏览器 WebGPU 明确报告不支持现有同步 Timestamp Query 契约；Vulkan 报告支持。调用方不再需要
  通过后端名称猜测能力。
- 浏览器自动化扩展到真实传输、线性及 sRGB Mipmap、非二次幂、部分范围和 Cube 六面回归。

### 兼容性与迁移

- `granit_renderer_limits` 追加 `supported_features`。Granit 仍处于 0.x，Consumer 应重新编译并将
  CMake 请求版本更新为 0.11。完整步骤见[从 0.10 迁移到 0.11](https://github.com/synchronized/granit/blob/5416b6d21e10ec63f9804a3400130942998dc426/legacy/docs/guides/migrate-0.10-to-0.11.md)。

## 0.10.0 - 2026-09-05

### 新增

- RenderPipeline 新增后端无关的 `granit_environment_map` C API 与 move-only C++20 RAII 包装，
  统一拥有 Irradiance Cube、Prefiltered Cube 和 BRDF LUT，并提供确定性内建降级环境。
- 正式发布 GRENV v3 环境资产格式，固定 RGBA16F 布局、推荐强度/曝光与 payload SHA-256；安装包
  在 `environments` 目录提供经过锁定的 Studio Small 03 资产及来源清单。
- Model Viewer 渲染执行器新增构造前容量提示和 `skipped_frame_builds` 统计。

### 变更

- Model Viewer 删除私有环境资源实现，桌面 Vulkan 与浏览器 WebGPU 统一消费公共 Environment Map。
- 桌面主线程在渲染队列满载时继续处理事件和控制状态，但跳过 Scene Snapshot、Draw Binding、
  ImGui Capture 与 Frame Packet 的昂贵构造。

### 兼容性与迁移

- RenderPipeline C ABI 兼容新增 Environment Map 导出；GRENV v2 不再受支持，环境资产必须重新生成
  为带 SHA-256 的 v3。完整步骤见[从 0.9 迁移到 0.10](https://github.com/synchronized/granit/blob/5416b6d21e10ec63f9804a3400130942998dc426/legacy/docs/guides/migrate-0.9-to-0.10.md)。

## 0.9.0 - 2026-09-05

### 新增

- RenderPipeline component 随安装包提供标准 PBR 顶点、片元 `.grshader` 清单及 Vulkan SPIR-V、
  WebGPU WGSL sidecar；CMake package 通过 `granit_RENDER_PIPELINE_ASSET_DIR` 暴露稳定资产目录。
- 增加标准 PBR 资产反射契约测试，固定逐帧、材质、对象和光照四组 Binding 以及 Buffer 最小尺寸。

### 变更

- Model Viewer 删除示例私有 PBR Shader，改为直接消费公共标准 PBR 资产；材质包继续通过稳定内容
  ID 引用同一 Shader Asset。
- 标准 PBR 顶点资产补齐逐帧渲染选项字段，使 CPU 常量布局、WGSL 和 SPIR-V 反射保持一致。

### 兼容性与迁移

- 公共 C/C++ API 和 Shader/材质持久化格式相对 0.8.0 没有变化；0.x Consumer 仍应重新编译并把
  CMake 请求版本更新为 0.9。完整步骤见[从 0.8 迁移到 0.9](https://github.com/synchronized/granit/blob/5416b6d21e10ec63f9804a3400130942998dc426/legacy/docs/guides/migrate-0.8-to-0.9.md)。

## 0.8.0 - 2026-09-05

### 新增

- Core 新增后端无关的运行时 Shader Asset 创建入口；调用方提供 `.grshader` 清单和当前后端
  sidecar 的内存字节，Renderer 负责能力匹配、摘要验证与 Shader 创建，不接管文件 I/O。
- `.grshader` schema 4 自描述 Shader 阶段、入口点和稳定内容 ID；ShaderTools 新增 `pack`，可将
  已验证的 SPIR-V/WGSL 载荷打包为统一资产。

### 变更

- `.grmat` 升级至 v4，改为保存 Shader Asset ID，并通过同步 resolver 获取资产；材质包不再内嵌
  一套独立的 SPIR-V/WGSL 双载荷。
- 内置 Canvas、Model Viewer、Smoke Fixture 与相关测试统一消费 `.grshader` 资产，桌面 Vulkan
  与浏览器 WebGPU 共用相同清单并只部署各自需要的 sidecar。

### 兼容性与迁移

- 本版本修改公共 C ABI 和持久化 Shader/材质格式；0.7 Consumer 必须重新编译，旧资产必须重新
  打包。完整步骤见[从 0.7 迁移到 0.8](https://github.com/synchronized/granit/blob/5416b6d21e10ec63f9804a3400130942998dc426/legacy/docs/guides/migrate-0.7-to-0.8.md)。

## 0.7.0 - 2026-09-05

### 变更

- CMake 包的 0.x 兼容选择由“相同主版本”收紧为“相同次版本”；请求 0.6 的 Consumer 不再静默
  接受 0.7 SDK，调用方必须完成迁移并更新 `find_package` 请求版本。
- 安装包门禁新增 Core-only 隔离以及 RenderPipeline、Window、Input、ShaderTools 的独立请求、
  依赖闭包和缺失 component 检查。
- 明确各可安装 component 的职责、直接依赖和 0.x 成熟度；Core 与高层 RenderPipeline 继续保持
  可组合边界，不把上游场景、任务系统或示例 glTF 加载器纳入公共 SDK。

### 兼容性与迁移

- 公共 C ABI、C++ API 和持久化 Shader/材质格式相对 0.6.0 没有变化，仍要求重新编译 0.x
  Consumer。
- 0.6 Consumer 必须将 CMake 请求版本更新为 0.7；完整步骤见
  [从 0.6 迁移到 0.7](https://github.com/synchronized/granit/blob/5416b6d21e10ec63f9804a3400130942998dc426/legacy/docs/guides/migrate-0.6-to-0.7.md)。

## 0.6.0 - 2026-09-05

### 变更

- ShaderTools 的确定性资产改为 `.granit-shader` 反射清单及同名 `.wgsl`、`.spv` 后端载荷；
  缓存恢复会校验三个文件的长度和 SHA-256，旧的单文件内嵌格式不再读取。
- Shader 资产清单新增后端、代码格式、能力档位和特性位变体表；ShaderTools 和命令行可导出
  全量、仅 Vulkan 或仅 WebGPU 载荷，清单只声明实际发布的变体。
- Renderer 新增后端无关的 Shader 能力快照，公开实际后端、portable 档位和已验证的可选特性位，
  并可按后端、档位、必需特性和确定性优先级为调用方选择兼容 Shader 变体。
- ShaderTools 新增内置目标档位能力查询；CLI 可列出 `vulkan-portable`、`webgpu-portable` 并查询
  其静态特性契约，查询结果不依赖构建机 GPU。
- Shader 资产生成描述可声明必需特性；特性进入缓存键和变体记录，所选目标档位不支持时会在
  写入前返回 `unsupported`。CLI 通过 `--features` 提供相同门禁。
- ShaderTools 新增 HLSL portable 双产物编译入口，通过调用方指定的 DXC 生成 Vulkan 1.3 SPIR-V，
  并以独立的 portable 中间 SPIR-V 经锁定 Tint 生成 WGSL；转换失败时返回完整工具诊断并清理
  不完整产物。命令行 `compile` 可生成并按发布后端裁剪对应资产。
- Shader 资产缓存身份新增原始源码语言与内容；HLSL 全后端资产命中时可在启动 DXC/Tint 前恢复
  Vulkan SPIR-V 和 WebGPU WGSL。
- ShaderTools 新增 GLSL portable 编译入口，并接受满足兼容策略的编译器版本；工具版本、输入、
  目标档位和特性共同参与确定性缓存身份。
- 提供带完整许可证与 SHA-256 清单的 Windows/Linux 离线 Shader Toolchain 包，以及下载、校验、
  原子解压和缓存复用脚本；官方 CI 使用严格锁定的工具链包。

### 兼容性与迁移

- Shader 资产格式不再兼容 0.5.0 的单文件内嵌载荷，必须使用 0.6.0 ShaderTools 重新生成。
- Core C ABI 仅兼容新增 Shader 能力查询和变体选择接口，既有导出未删除或改名。
- 完整迁移步骤见[从 0.5 迁移到 0.6](https://github.com/synchronized/granit/blob/5416b6d21e10ec63f9804a3400130942998dc426/legacy/docs/guides/migrate-0.5-to-0.6.md)。

## 0.5.0 - 2026-09-05

### 新增

- Window 新增后端无关的当前状态查询，返回最近已知的内容尺寸、Framebuffer 尺寸与内容缩放，
  便于宿主在首个缩放事件前初始化 UI 和呈现状态。

### 变更

- C++ `granit::result` 改为轻量值结构，新增 `ok()`、`failed()`、`native()`、`message()` 和显式
  `operator bool()`，并移除 `succeeded()`、`failed()` 自由函数；布尔上下文中的 `true` 表示成功，
  C ABI `granit_result` 保持不变。
- 桌面端移除实验性的 Dawn WebGPU Provider、插件 ABI 与依赖构建流程；桌面继续使用 Vulkan，
  WebGPU 支持收敛为 Emscripten 浏览器路径。
- 私有 HAL 集中后端能力发现与 Registry 依赖，并拆分 Render Pipeline 的视图、光照、阴影、
  Tone Mapping 和 Draw 录制职责；公共 C API 不暴露内部后端类型。
- 项目开发版本提升到 0.5.0；0.4.0 SDK 使用者升级当前开发版本时必须重新编译。

### 兼容性与迁移

- 0.5.0 功能范围、完整平台发布矩阵和版本发布均已完成。
- C++ Result、描述结构大小宏和桌面 WebGPU 配置存在源码迁移要求，详见
  [从 0.4 迁移到 0.5](https://github.com/synchronized/granit/blob/5416b6d21e10ec63f9804a3400130942998dc426/legacy/docs/guides/migrate-0.4-to-0.5.md)。

## 0.4.0 - 2026-09-03

### 新增

- Core Renderer 新增 Vulkan、桌面 Dawn WebGPU 与 Emscripten WebGPU 的统一后端选择、能力查询和
  运行状态接口；内部使用私有 HAL 隔离资源、命令、Queue、呈现与 Provider 生命周期。
- Shader 工具链以 WGSL 为权威输入，可生成 Vulkan SPIR-V、反射清单和确定性资产，并提供编译、
  校验与诊断接口。
- WebGPU 后端补齐 Buffer、Texture、Sampler、Bind Group、Graphics Pipeline、Indexed Draw、
  上传、回读、Canvas Swapchain 与浏览器帧循环所需能力。
- Renderer 支持 Dynamic Uniform Buffer Binding，并为 Graphics/Compute Bind Group 绑定增加统一
  的版本化描述、动态 Offset 数组及数量、对齐和范围校验。
- Render Pipeline 新增设备限制查询、MSAA Render/Resolve、FXAA、Specular AA、Mipmap 与各向异性
  过滤质量配置。
- 增加跨后端 Model Viewer，使用示例私有 glTF 加载器、PBR 材质、动态 Uniform Arena、轨道相机、
  ImGui 面板与离线预处理环境光，覆盖 Vulkan、桌面 Dawn 和浏览器 WebGPU。

### 改进

- Renderer Registry 与资源记录改为后端无关实现，Vulkan/WebGPU 平台差异下沉到私有后端目录和
  Provider 工厂；公共源文件不再包含原生图形 API 类型。
- Model Viewer 增加环境光强度与旋转、曝光、质量选项、固定布局、帧时间统计和确定性截图比较。
- Windows、Linux、Dawn 与 Emscripten 工作流覆盖共享/静态安装 Consumer、真实后端 Smoke Test、
  浏览器输入与资源归零检查。

### 兼容性与迁移

- `granit_command_recorder_bind_graphics_groups` 和
  `granit_command_recorder_bind_compute_groups` 改为接收 `granit_bind_groups_desc`；旧参数需要迁移
  到初始化后的描述结构。详见[从 0.3 迁移到 0.4](https://github.com/synchronized/granit/blob/5416b6d21e10ec63f9804a3400130942998dc426/legacy/docs/guides/migrate-0.3-to-0.4.md)。
- 项目开发版本已提升到 0.4.0；0.3.0 使用者必须重新编译，不承诺二进制兼容。
- 新增的 WebGPU、Model Viewer、材质资产与示例环境包仍属于 0.x 实验性范围；不承诺原生 WebGPU
  互操作、glTF 公共 SDK、浏览器多线程渲染或 Android 平台支持。

## 0.3.0 - 2026-08-26

### 新增

- Core 新增 Frame Context、帧槽查询和显式 Buffer flush；RenderPipeline 新增 Canvas 批量追加，
  用于复用真实在途帧槽并减少逐项跨 ABI 调用。
- Renderer validation 诊断可定位代表性的 Buffer 描述错误、失效句柄和跨 Renderer 句柄；结果码
  仍是程序逻辑的稳定依据。

### 修复

- RenderPipeline component 的创建接口把空 Renderer 统一归类为
  `GRANIT_ERROR_INVALID_HANDLE`，并在失败时保持输出句柄为零。
- Buffer、Command Recorder、Frame Context、Sampler、Texture 和 Timestamp Query Pool 的创建接口
  同步采用相同的空 Renderer 语义，C++ 包装与 C 接口保持一致。
- Surface、Swapchain、底层 Pipeline、Window 和 Input 创建接口统一把空父资源及资源字段归类为
  `GRANIT_ERROR_INVALID_HANDLE`，并保持失败输出为零。
- Texture View、Shader、Upload Batch、Recorder 批量提交和 Pipeline Cache 操作补齐相同的
  无效句柄语义，保留空批次等参数形状错误为 `GRANIT_ERROR_INVALID_ARGUMENT`。
- C++ RAII 包装在底层句柄或父资源已失效时，`reset()` 返回 `INVALID_HANDLE` 的同时清空本地
  状态，避免对象继续表现为有效或在析构时重复销毁。

### 工程化

- 独立安装 Consumer 注册为 CTest，并自动补充安装共享库的运行时搜索路径；构建指南可用一条
  `ctest` 命令验证 Core、RenderPipeline、Window 和 Input 的七条 C/C++ 路径。
- RenderPipeline C++ 安装 Consumer 通过公开阶段回调执行真实离屏渲染图，覆盖 Scene Snapshot、
  输出纹理、阶段录制、提交和清理，不依赖源码树资源。
- 文档检查锁定 README、安装 Consumer 和 RenderPipeline 教程的关键 CMake/CTest 命令，避免
  文档入口随构建配置漂移。
- Windows/Linux Actions 的安装 Consumer 统一使用与构建指南相同的 CTest 入口，覆盖共享与静态
  安装矩阵并由测试自身设置运行库路径。

### 兼容性与迁移

- 未删除或改名 0.2.0 的公共 C 导出；新增导出属于兼容扩展。
- `granit_canvas_draw_list_desc` 将一个原保留字段定义为 `frame_slot_count`，
  `granit_canvas_record_desc` 新增 `frame_slot` 并扩大 V1 尺寸。旧代码必须使用当前初始化宏重新编译，
  不应手写结构大小或复用 0.2.0 二进制描述布局。
- 空父资源、失效句柄和跨对象归属错误现在统一返回 `GRANIT_ERROR_INVALID_HANDLE`；只比较
  `GRANIT_ERROR_INVALID_ARGUMENT` 的旧错误分支需要同步接受新分类。
- 完整迁移步骤见[从 0.2 迁移到 0.3](https://github.com/synchronized/granit/blob/5416b6d21e10ec63f9804a3400130942998dc426/legacy/docs/guides/migrate-0.2-to-0.3.md)。0.3.0 仍不承诺稳定
  C ABI 或 C++ 二进制 ABI。

## 0.2.0 - 2026-08-24

### 新增

- 核心 Renderer C ABI、C++20 RAII 包装及 Windows/Linux 共享、静态安装 Consumer 验证。
- RenderPipeline、Window、Input、SDL3 Integration 和 ImGui Integration component。
- Granit 0.1.0 基线上的 Core、RenderPipeline、Window 和 Input C ABI 回归快照，以及
  component 级所有权、错误、线程和扩展契约。

### 修复

- RenderPipeline 的公开描述结构提供固定 V1 尺寸，未知尾部可以按统一规则忽略。
- Input 事件与状态输出按调用方 `struct_size` 容量写入，避免旧结构缓冲区越界。
- 核心 Pipeline 销毁接口统一为空句柄返回 `GRANIT_ERROR_INVALID_HANDLE`。

### 兼容性

- 0.2.0 仍是非稳定版本；0.x 次版本可包含有迁移说明的破坏性变更。
