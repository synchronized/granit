<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Granit contributors -->

# Caors 交接与消费边界

[目标设计](README.md) · 上游交付由 Caors 验收，Granit 负责核对实际消费结果。
两者使用独立消费者，避免循环等待。

## 上游交接基线

[Caors v0.13.0 验收记录](https://github.com/synchronized/caors-core/blob/06f7622a217ae150ea28468edef4379ab725cf74/docs/versions/v0.13.0-acceptance.md)
对应发布提交 `c60a5ebbd61550476b8b583779e352d0682ce225`。
[源码归档](https://github.com/synchronized/caors-core/releases/tag/v0.13.0) 的 SHA-256 为
`e8b4e8c79cd0c42f54d21d5f6a7a9caf7445dab7d6f85ab5cf77fe1c3516d00e`。

GRANIT-000 已核对上游版本记录。发布提交的 Linux、Windows、Emscripten、ASan/TSan
验收和安装后独立消费者 32/32 由上游记录。Granit 侧重新下载源码包，核对 SHA-256
并单独安装 CaorsBuild 组件。该版本为 MIT 许可的源码预发布，构建模块按此版本消费，
不会给 GPU Core 增加运行库或 GLM 链接要求。运行库的正式固定及验证留给 GRANIT-003。

GRANIT-002 已验证 `cmake/CaorsBuild.cmake` 与独立安装组件。GRANIT-003 核实实际解析的版本、来源、配置、
目标和 ABI。上游按组件暴露接口，但底层可共用一份运行库。分别核对源代码构建依赖、
链接需求和最终运行闭包，不能只看 Target 名称判定隔离。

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
