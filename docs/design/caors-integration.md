<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Granit contributors -->

# Caors 交接与消费边界

[目标设计](README.md) · 上游交付由 Caors 验收，Granit 负责核对实际消费结果。
两者使用独立消费者，避免循环等待。

## 公开 C++ 接口的已确认边界

公共 C++ API 直接使用 Caors 类型。通用结果和错误沿用 `caors::result<T, E>`
与 `caors::error`，GPU 领域定义自己的错误分类、操作信息和恢复条件。具体签名见
[使用侧评审](public-api.md)。

- 由公开类型决定目标依赖。公开 Base 类型时，`granit::gpu` 应公开传递 `caors::base`
  的头文件、编译要求和必要链接项。场景公开 Caors 数学类型与槽位身份，`granit::rendering`
  传递 `caors::math` 和 `caors::containers`。仅消费 GPU Core 时不引入 GLM 配置。
  内部使用容器、日志或模拟后端不会自动使这些组件成为公开依赖。
- 渲染与标准效果的坐标、方向、颜色和材质向量使用 `caors::vec2`、`caors::vec3`、
  `caors::vec4`。固定数量的元素集合仍用 `std::array`。顶点格式由 GPU 枚举表达，
  [材质打包](rendering/material.md#123126-从参数到-uniform)遵守实际反射布局。
- 应用只链接 `granit::gpu` 即可消费其签名，不必手工补 Caors 路径或宏。独立使用其他
  Caors 能力的应用自行声明对应依赖。安装包仍须解析固定版本与匹配的链接方式。
- 公共 C++ 类型涉及工具链、标准库、运行库和异常配置。错误值持有分类身份，
  分类提供方需活过错误对象及取出的 `std::error_code`。跨插件卸载前须核对存活对象，
  不能用数值相等推断错误同类。跨模块分配、销毁及异常边界仍需单独验证。

### 设备接口的安装边界

[GPU Core](../../src/gpu/CMakeLists.txt)公开链接 `caors::base` 和 `caors::core`。
[传输接口](gpu/memory-transfer.md#基础上传与回读)使用 Core 的 `caors::shared_byte_buffer`。
[包配置](../../cmake/packaging/GranitConfig.cmake.in)解析固定版本和链接方式。
[目标检查](../../tests/packaging/gpu/CMakeLists.txt)要求公开传递 Base 和 Core，
拒绝聚合目标、无关组件、后端 SDK 和私有警告选项。
GPU Core 私有链接 `caors::platform`、`caors::containers` 和 `caors::diagnostics`。
静态包通过 `LINK_ONLY` 为最终链接解析这三个直接依赖，共享包不导出这些私有依赖。
[消费程序](../../tests/packaging/gpu/main.cpp)按 Caors 实际链接模式检查
`CAORS_STATIC_DEFINE`，并检查没有无关的 GLM 配置。

[设备消费者](../../tests/backends/common/lifecycle.cpp)只链接 `granit::gpu`，
验证公开头、移动成功值、失败的分类和值、队列失效与销毁。结果容器在调用方构造，
内部状态在库内创建和释放。各平台实际覆盖见[实施清单](../plans/implementation.md)。

### GPU Core 能力复用

- **平台与编译器**。按[构建与平台设计](build-platform.md)，CaorsBuild 探测目标系统、
  C++ 编译器并解析链接方式。[编译期检查](../../src/gpu/core/runtime.cpp)用 Caors C++ 的
  `target_os` 和 `target_compiler` 核对系统与已映射的编译器。后端用 Caors 配置检查
  后台线程和动态库等前提。窗口系统头文件、驱动与设备扩展仍需分别检查。
- **公共容器**。渲染图、渲染层和 Shader Tools 的拥有型集合使用 `caors::containers`。
  依赖随对应目标传递。仅构建宿主工具仍无需目标设备、图形后端或数学库。
  分配器和探测规则见[开发指南](../guides/development.md#caors-基础设施)。
- **容器与内存**。[资源表](../../src/gpu/core/resource_table.h)用 `caors::slot_map` 管理槽位和代数，
  支持注入 `caors::memory_resource`。Granit 负责并发访问和在途资源保活。
  [暂存空间](../../src/gpu/memory/staging.h)的对齐、预算和回收取决于 GPU 提交进度，
  通用 CPU 分配器不能单独决定何时复用。
- **诊断**。生产路径通过[诊断适配](../../src/gpu/diagnostics/diagnostics.h)使用 Caors 默认路由，
  每次写入解析并保活当前路由。宿主负责接收端与回调生命周期，见[后端诊断日志](../reference/gpu.md#后端诊断日志)。
  未完成排空就销毁实例的警告仍写入标准错误。

## 上游交接基线

[构建入口](../../cmake/dependencies/granit.cmake) 优先复用宿主运行库，独立构建锁定 Caors 0.20.0。
[自举脚本](../../cmake/dependencies/caors_build.cmake)负责加载工具和配置缓存，
[版本锁](../../cmake/dependencies/caors_pin.cmake)统一维护运行库和 CaorsBuild 的版本与摘要。
安装包按构建时运行库版本与链接类型校验，
无法仅凭版本证明来源。宿主和插件应共享同一动态库，测试比较两侧的错误域地址。

GRANIT-000 核对了上游记录的 Linux、Windows、Emscripten、ASan/TSan 和独立消费者结果。
GRANIT-002 验证了 CaorsBuild 源码与安装入口。GRANIT-003 从已核对摘要的源码包、
预置的 GLM 缓存离线构建。003 阶段的 Core 私有链接 `caors::base`。静态消费者通过导出目标获得
最终链接依赖。多个组件共用物理运行库，不能由接口隔离推断二进制不含 Jobs 或 Async。

[包消费者](../../tests/packaging/gpu/main.cpp)核对编译后端和实际加载的运行库版本。
[数学消费者](../../tests/packaging/gpu/math.cpp)单独请求 `caors::math`，检查紧凑布局、
右手系、近远平面深度和错误分类。此处未验证 GPU 字节布局或着色器执行。
版本相符也不能代替 ABI、插件卸载和运行库身份验证。

## 任务与能力

| 能力 | 适用范围 | 失败场景及验收 |
|---|---|---|
| CaorsBuild、基础类型与 Math | GRANIT-002/003，按实际 Target 引入 | 在没有 SDL3、Gneiss、Jobs 和 Async 的配置下构建 GPU Core。对比 source/install 导出依赖。验证 GLM 配置、投影深度与 CPU/GPU 布局不一致时能定位差异。 |
| 存储、错误与诊断 | 006/007、018–022 | 资源创建中途失败只释放已取得的所有权。错误分类与回调跨模块有效。诊断关闭、丢弃或满载不得吞掉必要完成。 |
| CPU backing 与上传 | 044、070–078 | 暂存切片共享实际分配。提交前撤销与提交后取消分别检查。源数据释放取决于实际读取结束，暂存退休取决于 GPU 安全条件。GPU 分配另计。 |
| Jobs 与 Async 适配 | 仅启用相应集成时 | 使用宿主提供的执行设施，CPU 录制结束后仍跟踪提交。取消观察不撤回已接纳提交。没有业务帧时也能推进完成与退休。 |
| CPU Trace 与 GPU 时间戳 | 007、092/093 | 记录时钟域，能力缺失允许禁用可选分析。禁止把 CPU 返回、Job 完成或帧序号当作 GPU 完成。 |

## 必须由 Granit 证明的行为

- [提交与退休](gpu/submission-retirement.md)归 GPU 领域。每队列追踪实际完成，设备丢失、接纳不明和超时都不能证明原生资源可释放。
- [呈现](gpu/frame-presentation.md)额外要求呈现系统释放。单窗口退出不等待其他目标空闲。宿主窗口由调用方管理。
- Web 关闭测试应在停止普通帧后延迟外部回调。验证宿主每次推进都能返回事件循环，恢复回调后只清理一次。调度模拟用于复现交错，真实浏览器与真实 Backend 分别留证。
- [测试与诊断](diagnostics-testing.md)需区分模拟失败、真实 GPU 完成和实际像素结果。离屏路径无需 Gneiss 启动。

## 固定版本核对表

| 消费能力及原编号 | 下游必须验证的可观察行为 |
|---|---|
| CPB、DEP、CMB、DPM、TGT、API、PKG | 按[构建与平台约定](build-platform.md)验证 source/install 两条消费路径、直接依赖、安装重定位、离线来源及宿主工具与目标隔离。仅用构建模块不强制链接 Runtime。 |
| CNP、CCE | 区分目标名称与已发布 API。按 CCE45–49 验证目标 error 仅用 ok()/failed()、无 bool，result 显式 bool 为成功。固定版本若仍支持旧 error 转换，逐调用点迁移，禁止沿用隐式真假判断。跨模块分类、回调、析构及分配器必须活到最后使用者。 |
| CBS、CBE | 实际 backing 计费，切片不重复计费。可写别名存续时不得假定能安全冻结。等待额度不可忙轮询，失败和取消不得重复归还或提前回收。 |
| CAE、CJ、CJI | 区分提交失败、执行终态、完成交付、领域应用与清理。取消一个等待者不证明外部生产者已停止。验证跨域恢复、关闭期间必要回调及无异常路径。 |
| CDI、Meta | 进程内类型身份与持久身份分开。Value Ref 限于借用范围，Schema 和引用扫描不自动提供领域迁移、加载或事务保证。 |
| CMA | 固定 GLM 配置、布局、矩阵约定及精度。CPU 类型与 GPU 字节布局分别验证，使用已知变换和近远平面投影测试。 |
| CDL、CTM | 通用诊断只消费有界、寿命有效的数据。关闭保留必要交付，Web 宿主有限推进。CPU 与 GPU 时间域单独标识。 |
| PLT、TST、CI、BM、EVD | Native、浏览器与 Node 分开记录。编译、实际运行、压力与性能证据按声明范围检查。缺测配置不得计为通过。 |

## 如何交接

1. 在上游完整版本验收后记录发布版本、不可变提交或制品摘要、来源和实际解析结果。浮动分支不作为正式 Pin。
2. 消费者记录工具链、选项、公共 Target、异常模式、ABI、测试命令和结果。核对宿主与插件是否共享所需身份域。更新 Pin 时按受影响能力重验。
3. 缺口记录在消费方原任务，写清触发条件、期望、实际结果与影响范围。上游请求由 Caors 仓库处理。不在此重建其待办。可选能力缺失只影响对应配置，必需能力缺失保留阻塞。
4. 上游以独立消费者完成自身验收。真实 Granit/Gneiss 的接入验收由各自项目承担，避免循环等待。
