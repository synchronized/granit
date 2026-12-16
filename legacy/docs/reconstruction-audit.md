<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Granit contributors -->

# 切换前基线与模块处置审计

## GRANIT-000 首轮只读核对

基线为 [c9a8d09b](https://github.com/synchronized/granit/tree/c9a8d09bf85d650858be168d7a283b581828a2c9)。
核对时 main 工作区干净，工程版本为 0.74.1。以下事实用于确定迁移范围，
未开展新 Core 构建或设备验收。开始实施时重新核对增量和实际解析结果。

| 范围 | 已核对的入口 | 对任务的影响 |
|---|---|---|
| API 与身份 | [C++ 创建入口](../../legacy/include/granit/renderer/renderer.hpp)调用 `granit_renderer_create`，当前通过 C ABI 隔离 | 001、010–016 定义新设备域，保留现行接口检查直至获准切换 |
| 构建 | [现行产品配置](../../legacy/CMakeLists.txt)加载平台、着色器、资产和安装模块，[库目标](../../legacy/src/CMakeLists.txt)为 `granit::granit` | 002 证明不依赖窗口或离线工具的独立入口。003 核对真实消费者 |
| 依赖 | [第三方目标](../../3rd/CMakeLists.txt)使用 Vulkan-Headers 与 Volk 1.4.350、VMA 3.3.0。现有构建未接入 Caors | 002/003 记录 CaorsBuild 来源、运行库身份与直接依赖，不能以相邻目录的 HEAD 代替固定版本 |
| 平台与测试 | [预设](../../legacy/CMakePresets.json)提供 windows-clang-debug、linux-clang-debug 和 emscripten-debug。[测试入口](../../legacy/tests/CMakeLists.txt)注册 CTest，依赖由[专用模块](../../legacy/cmake/granit_test_dependencies.cmake)处理 | 004–007 验证错误、接纳和故障清理。023/024 实测后端。211–213 验证各配置和安装消费者 |
| 窗口 | [v0.70.0](../../legacy/docs/versions/v0.70.0.md) 已将原生窗口与 Surface 解耦，现有 Window 仍可用 | 050–063 验证宿主借用和独立关闭。214 再核对旧入口退役 |
| 图与渲染 | [v0.71.0](../../legacy/docs/versions/v0.71.0.md) 的 S-113 已交付实验性图。[v0.74.1](../../legacy/docs/versions/v0.74.1.md) 的 S-120 修复对象拾取相关释放 | M5–M7 保留访问错误、对象拾取和资源释放作为回归场景，不能继承旧所有权或认定新任务已通过 |

尚未批准具体复用项。正式处置需在 001 补齐各调用方及资产路径，按需核对独立算法。
未选择实际配置前，源码声明无法证明离线解析、最终链接或运行时隔离。

## 模块处置矩阵

GRANIT-001 以 [48ad200a](https://github.com/synchronized/granit/tree/48ad200ad0cfe558f1ea4144dcfe27056b0b5145)
为可恢复基线。与首轮审计相比仅文档及工程规则变化。下表给出现有消费场景和新契约的验收去向，
不表示目标已经实现。根目录构建新 Core，现行产品从 legacy 独立配置，两者不互相链接。
表中的退役表示目标范围。源码隔离不改变已发布产品的支持范围，删除另行授权。

| 领域 | 现有场景 | 处置 | 后续验收 |
|---|---|---|---|
| 设备、资源、句柄 | [buffer_test](../../legacy/tests/renderer/buffer_test.cpp) | 重建 Device 域和 Owner/Ref | 010–016 跨设备与代次、释放后失效 |
| 提交、完成与退休 | [render_view_submission_test](../../legacy/tests/pipeline/render_view_submission_test.cpp) | 重建队列及在途记录 | 017–025 无帧推进、设备丢失和安全回收 |
| 命令与资源状态 | [command_recorder_test](../../legacy/tests/renderer/command_recorder_test.cpp) | 重建录制和提交状态 | M2 拒绝、部分接纳、重用 |
| 传输与帧资源 | [readback_batch_test](../../legacy/tests/renderer/readback_batch_test.cpp) | 重建上传、回读与独立帧寿命 | 044–048、M4 回读结果与预算 |
| 绑定与缓存 | [pipeline_warmup_test](../../legacy/tests/renderer/pipeline_warmup_test.cpp) | 重建布局、绑定和创建服务 | M2、M4 显式布局、取消、缓存失效 |
| 渲染图 | [render_graph](../../legacy/tests/render_graph) | 重建逻辑访问与执行绑定 | M5 循环、别名、回滚 |
| 材质 | [material_hot_reload_test](../../legacy/tests/material/material_hot_reload_test.cpp) | 重建不可变版本和发布 | M6 失败保留旧版本 |
| 渲染场景 | [multi_view_submission_test](../../legacy/tests/scene/multi_view_submission_test.cpp) | 重建快照与同步 | M6 慢视图不阻塞其他视图 |
| 渲染管线 | [render_pipeline_api_test](../../legacy/tests/pipeline/render_pipeline_api_test.cpp) | 重建通用管线和视图 | M7 拾取、资源释放、独立 Unlit |
| 显存、Surface 与呈现 | [window](../../legacy/tests/window) | 重建生命周期，仅独立原生操作可审查 | M3、M4 最后一代释放和实际预算 |
| Vulkan 与浏览器 WebGPU | [backend](../../legacy/tests/backend) | 隔离旧状态机，仅审查独立参数转换与能力查询 | 023、024、211 真实后端分别运行 |
| 着色器与编译 | [pipeline_test](../../legacy/tests/renderer/pipeline_test.cpp) | 离线工具独立，仅审查编译与反射算法 | M2 固定输入，M4 双目标产物 |
| 可见性与裁剪 | [scene_visibility_test](../../legacy/tests/scene/scene_visibility_test.cpp) | 仅审查独立算法 | M6 不同视图分别验证 |
| 标准效果 | [forward_pipeline_graph_test](../../legacy/tests/lighting/forward_pipeline_graph_test.cpp) | 重组标准技术，仅审查数学和着色算法 | M7 图像、光照与阴影 |
| 资产工具 | [asset_tools](../../legacy/tests/asset_tools) | 隔离旧归档，仅审查独立编码算法 | 181 独立工具消费者 |
| SDL3 与 ImGui | [integrations](../../legacy/tests/integrations) | 按需适配，不把宿主依赖传给 Core | 060、213 关闭集成后仍能安装消费 |
| 完整窗口后端 | [window](../../legacy/tests/window) | 从新架构退役，宿主拥有窗口，保留 Surface | M3 双目标关闭，214 核对退役 |
| 基础设施 | [core](../../legacy/tests/core) | 构建模块和运行库分开接入 Caors | 002、003 核对来源和传递依赖 |

资产与示例单独处置。保留 [第三方来源](../../3rd/README.md)、[示例资产](../../legacy/examples/assets)
及授权信息，旧生成产物与原始素材分离。示例公共辅助代码不进入核心，迁移时对照
[现有教程](../../legacy/examples/tutorials)验证真实场景。旧 C ABI 和安装消费者继续由原产品测试覆盖，
214 按调用方核对退出情况。当前没有批准复制的代码或需要转换的数据。

核心模块按新契约独立设计。核对现状可以查公共入口、调用方、测试及构建边界，
不要依据旧核心实现复刻所有权或执行模型。选择性复用只开放审查资格。
逐项在对应任务记录来源、许可、独立性、适配和新测试。没有复用需要时停止审读旧实现。
