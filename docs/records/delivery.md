<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Granit contributors -->

# 安装、退役与交接预审

[阶段索引](acceptance.md) · 以下为各次验证当时的环境和结果。当前操作见[验证指南](../guides/ci.md)。

## M9 交付与分发

### 211–213 安装与部署

在 `8a0b4968` 上应用本次安装和测试改动，使用 Caors 0.16.0，按
[迁移步骤](../guides/ci.md#安装迁移和运行目录)分别验证安装包和父工程。下表按消费者内部
CTest 数量记录。三组外层打包测试均通过，含错误后端、禁用后端和版本拒绝检查。

| 配置 | 安装消费 | 父工程 | 独立运行目录 |
|---|---|---|---|
| Windows Clang Release 共享 | 8/8 | 9/9 | 两个探针程序、生命周期程序、插件、Granit 与 Caors DLL |
| Windows Clang Debug 静态 | 7/7 | 8/8 | 消费探针和生命周期程序，无 Granit 或 Caors DLL |
| Emscripten Release 静态 | 3/3 | 4/4 | 三个 Web 文件。Chrome WebGPU 输出 `image-regression-ok` 和 `gpu-live-ok` |

Windows 共享的导入表中宿主、插件和 Granit 引用同名 Caors DLL，两个消费者的
`gpu.shared_runtime` 均通过。静态父工程双窗口用例在并行构建时超时一次，原 45 秒限制下
串行复跑完整打包测试通过，双窗口耗时 2.66 秒。未确定第一次超时的根因。

另用 Windows 共享 Release 离线构建独立副本，移动联合前缀后移走原生产目录
（含源码、构建树和缓存）。复制出的消费者仅指定新前缀，禁用包注册表，编译与安装成功。
移走新前缀和消费者源码、构建树后，运行目录仅保留六个文件，PATH 仅含系统目录，
消费探针、宿主插件和离屏生命周期通过。独立反例确认检查会拒绝空许可文件和原前缀引用。

本轮未测 Linux，Web 与静态 Windows 未额外移走整个生产目录。SDK 许可检查只覆盖
[列明文件](../guides/third-party-dependencies.md#sdk-许可文件)，尚未完成 216 的逐制品复核。
211 的 202 前置仍有缺口。本次不涉及真实 Gneiss 接入。

### 213 Web 布局包查找

2026-12-23，在 `2c7ee241` 上应用本轮包配置和测试修改，使用 Emscripten 5.0.6、
Caors 0.20.1 和 Ninja。复现[原始失败](v0.85-audit.md#211213-隔离消费)时，
只提供已迁移的 Granit 和 Caors 包目录，使用工具链原有的包搜索规则。

| 消费输入 | 配置结果 |
|---|---|
| v0.85.0 Web 候选包 | 找不到 `GranitMaterialLayoutConfig.cmake` |
| 新安装树迁移至新目录，复用原 Web Caors | 只指定两个包目录即可导入 rendering 和 standard |
| 同一安装树，显式指定相邻布局包 | 导入成功 |
| 同一安装树，显式指定 v0.85.0 Windows MSVC 静态布局包 | 布局签名不匹配，拒绝导入 |
| 新安装树副本省略布局包 | 查找失败，未回退到其他安装 |

[安装测试](../../tests/packaging/check_gpu_core.cmake)清除复用构建目录中缓存的布局包路径，
[消费者](../../tests/packaging/gpu/CMakeLists.txt)检查实际解析位置。
[显式导入测试](../../tests/packaging/layout/CMakeLists.txt)模拟已导入目标签名冲突，
确认拒绝后恢复签名可以重试。Windows 共享 Release 的显式导入另行配置和构建。

Windows Clang 23.1.7 共享 Release 27/27、静态 Debug 28/28。Emscripten Release
24/24，其中安装消费者 3/3、父工程 4/4。Chrome 158.0.8127.108 从部署目录的 HTML、
JS 和 Wasm 运行正常、双画布、两种丢失通知顺序、启动期关闭、缓冲错误和压力场景，
七项通过。压力场景提交 2,304 次，关闭时 8 次在途，最终排空。

本轮使用本地安装树，未重跑 Linux 或生成同提交的七份候选归档。
[216 交接](../plans/implementation.md#gneiss-交付缺口核对)仍需对新候选执行归档隔离复核。

### 213 Shader 重构后的本地复验

2026-12-23，运行库基线 `86a7d7b6`，宿主命令写入保护及回归测试见 `d896f07f`。
后者未修改运行库。Windows Clang 共享 Release 27/27、静态 Debug 28/28，
Emscripten Release 24/24。宿主工具共享和静态 Caors 配置各 4/4，
两份双目标归档与仓库基准逐字节一致。精简源码包离线构建编译器后可读取标准归档。

Web 另用原始 Emscripten 工具链离线构建本地试包，归档 SHA256 为
`aa6fe10ec5e89a85d4b0caaa6b416f1010ddd553f9e39ea0501cbbd530055a81`。
包内文件清单和组件检查通过，安装消费 3/3，父工程 4/4。另按隔离消费步骤迁移归档，
仅指定 Granit 和 Caors 包目录。移走解包目录、消费源码与构建树后，用 Chrome 加载部署目录。

- 默认归档与另加测试头的消费程序各通过七个场景，覆盖正常渲染、双画布、两种丢失通知顺序、
  启动期关闭、缓冲错误及压力排空。两者均提交 2,304 次，关闭时 8 次在途。
- 首次将重载标记用于默认部署导致断言失败。核对条件编译后，使用
  [测试头](../guides/build.md#双目标回归制品)另验 Shader 更新、材质重绑和设备重建，均通过。
- 带测试头的 Vulkan 共享消费 8/8。静态 Debug 与浏览器并行时双窗口用例在材质阶段
  达到 35 秒期限。停止浏览器后同一程序连续三次通过（1.11–1.34 秒），整套复测 7/7。
  未放宽期限，并行超时根因未确认。

试包使用本地身份，未核验正式运行清单，未覆盖 Linux 和 MSVC。
[216 交接](../plans/implementation.md#gneiss-交付缺口核对)仍需同一固定提交的正式候选证据。

### 213 候选 SDK 逐文件复核

以 `3a998660` 加本轮打包修改，Caors 0.17.0、CaorsBuild 0.1.0、Release，
本地生成三个试包。归档前与解包后核对两个前缀，再用
[发布脚本](../../scripts/release_assets.py)只读遍历，以下数量不含 `sdk.json`。

| 试包 | 文件 | 验证范围 |
|---|---:|---|
| Windows MSVC 共享 | 842 | CTest 10/10，含安装迁移、独立消费和父工程 |
| Windows MSVC 静态 | 840 | CTest 10/10，含安装迁移、独立消费和父工程 |
| Emscripten 5.0.6 静态 | 833 | 打包专项，含独立消费和父工程，核对 Port 声明 |

[发布流程测试](../../tests/ci/test_delivery.py)用七种配置的模拟包验证汇总和
[单包离线命令](../guides/release.md#单个-sdk-离线复核)，覆盖文件篡改、多余文件、
缺失库及许可证、链接断开、尝试混用、配置错误和跨平台依赖不一致。
另按[留存摘要](v0.76-audit.md)复核 v0.76.0 公开下载副本的九个附件，旧包仅验证原有字段。

本轮未生成 Linux 四包，未执行同轮七包实物汇总、草稿或公开下载，未重新做浏览器渲染验收。
试包不代表发布候选，仍需在固定提交上核对分发范围和许可义务。

### 213 源码包父工程试验

按[源码优先消费试验](../plans/archive/v0.77.0.md#源码优先消费试验)从 `e1579066` 生成精简归档。
Windows x64 Clang 23.1.7、Ninja、Release 共享配置，父工程使用 CaorsBuild 0.1.0 和
预热缓存，`HOST_CACHE` 模式离线引入 Caors 0.17.0，`GPU_SOURCE` 指向解包目录。
消费者、框架、生命周期及宿主插件共享运行库共 4/4 通过。压缩包解压后的 tar 字节
与构建输入一致。未运行真实 GPU，未改动 Gneiss 或正式发布附件。

### 213 源码发布流程本地复验

从 `42667ba7` 通过候选工作流的归档命令生成 163 个文件的试包，
SHA-256 为 `cf100589a2ee5593e3fcc6b34fd2fadf9373d23b202710fb6dbe99bda267a8ec`。
应用本轮验收脚本，Windows Clang 共享和 Emscripten 静态 Release 打包测试均通过。
父工程使用各自解压出的源码，两个内部 SDK 的 `source_sha256` 均与试包一致。
另从该包关闭测试，利用预置缓存完成 Windows Clang 静态独立构建和安装。

发布脚本使用模拟七组输入核对三附件、源码替换、错误提交和混合尝试等情形。
v0.76.0 历史公开下载副本通过原摘要复核。未运行新流程的远端七组候选、
草稿或公开下载。此处 Windows Clang 不替代正式 MSVC 矩阵。

### 214 旧版隔离核对

`c704f34a` 的 `legacy/` 有 1571 个受控文件。发布标签 `v0.74.1` 保留原始目录结构，
其公共头与该快照一致，但构建路径和归档文档有差异。需要复核隔离后的旧版时，
可用 `git worktree add --detach ../granit-legacy c704f34a`。工作树仅供查阅，
若历史将被压缩合并，退役前应保留可持久访问的归档引用。

查看器改用自身的模型副本后，根 CMake 入口、当前公共头、实现、示例与安装消费者
均未检出 `legacy/` 路径。Quick Check、Linux、Windows、Emscripten、发行和着色器工具链
打包工作流仍引用旧版。退役前需分别安排旧版检查与发行维护，处理资源获取脚本、
发行脚本和历史文档链接，并完成 174 与退役授权核对。本轮保留旧版原件。

#### 独立构建与归档快照

本地 `archive/legacy` 固定到 `5416b6d2`。其旧版目录与 `c704f34a` 的 Git 树对象
均为 `064a43cad13b97bb776876c9060fc3769614b3fa`，含 1571 个受控文件。可用
`git worktree add --detach ../granit-legacy 5416b6d2` 查阅。已核对远端 `archive/legacy` 指向该提交。

按[独立检查](../guides/ci.md)的检出规则在仓库内新建副本，排除整个旧版目录。
以 `5416b6d2` 源码、离线缓存和 Windows Clang 共享 Release 构建，10 项测试通过，
包括安装和父工程消费。仅保留 System32 搜索路径，部署目录的宿主插件检查通过，
`lifecycle --live` 返回 `image-regression-ok`、`forward-pixels-ok` 和 `gpu-live-ok`。
在完整工作树启用隔离检查会在配置前被拒绝。

新版由独立作业检出和验证。旧版仍使用完整工作树，安装、诊断、浏览器产物和发行打包
按旧预设定位到 `build/legacy/<preset>/`。改动涉及的六个工作流通过 actionlint，
未运行远端作业或发行打包。063 与 174 尚未完整验收，旧版维护入口和文档仍保留。

本地另以 `git bundle create build/legacy-5416b6d2.bundle archive/legacy` 导出完整历史。
`git bundle verify` 通过。从该文件克隆空白裸仓库后，`git fsck --full` 通过，
旧版树对象与当前工作分支一致。本地构建目录清理后仍可从远端归档分支恢复。
旧线仍负责原有发行脚本、兼容性检查、着色器工具链打包与版本文档。
退役时需同时迁移这些入口，并复核旧版资产下载脚本和历史链接。

#### 退役结果

174 和 185 完成后，按[归档策略](../design/reconstruction.md)停止旧 SDK 常规发布。
移除前核对远端归档为 `5416b6d2`，与 `e2952056` 的旧目录树和第三方副本一致。
旧版源码、专用依赖、构建脚本和发行工作流随归档保留。30 个历史链接已核对归档文件。
当前工程保留版本文档门禁，新发行自动化待交付前验收。

Windows Clang 共享 Release 在移除后通过 10 项测试，含安装与父工程消费。
Shader Tools 以 Caors 0.16.0 和锁定工具链独立离线重建，宿主与双目标测试均通过。
六个修改后的工作流通过 actionlint。未远端执行新工作流或生成发行制品。

### 215 独立示例

[公共入口清单](../reference/modules.md)已核对四个运行时目标、宿主着色器工具和
由宿主绑定的 ImGui 适配器。[正式桌面示例](../reference/modules.md#正式桌面示例)
使用安装包或源码目标。测试消费者单独列出。

Windows Clang Debug 根工程的模型、相机测试通过。另按[查看器指南](../../examples/model_viewer/README.md)
仅复制示例、公共示例代码和三个依赖模块，使用 211–213 的共享 Release 安装前缀，
指定离线缓存，用 Ninja 构建。通过 `find_package` 取得 standard 组件，
[查看器](../../examples/model_viewer/main.cpp)经公共接口请求设备、准备材质与场景、
提交帧并排空。模型、相机、离屏像素、取消和双窗呈现测试全部通过。

另将 EXE、Caors、Granit GPU 和 SDL3 三个 DLL 复制到新目录，从仓库根目录启动，
PATH 仅含 System32。缺少资产时 `--check` 返回 1，补入 `assets/` 后返回 0，
`--smoke` 输出 `viewer-pixels-ok`。本轮未验证其他桌面平台或真实 Gneiss 进程。
只读核对时，Gneiss 与 Granit 的 Caors 锁定版本均为 0.16.0，源码摘要一致。

使用 `ad6c4a35` 的 Windows Clang Release 产物复验[桌面安装消费者](../guides/ci.md#桌面安装消费者)。
两个消费者都从同一个迁移前缀解析 GranitGPU、caors 和 CaorsBuild。离线构建后查看器
5 项、ImGui 3 项通过。Linux 结果单列如下。

### Linux 桌面复验

[Linux Desktop](https://github.com/synchronized/granit/actions/runs/49838215704) 验证
`c2050c537c94aee776cdb1c4e31893881e601936`。排除旧目录后，Linux Clang 共享 Release
通过核心测试 10 项（含安装与父工程消费）、独立查看器 5 项和 ImGui 消费者 2 项。
Weston 无头桌面使用 Mesa Lavapipe，设备报告 llvmpipe（LLVM 20.1.2）。

- `viewer-dual-present-ok` 覆盖 SDL3 Wayland 双窗直接呈现、暂停、重配和左窗关闭后
  右窗继续呈现。`viewer-pixels-ok` 来自单独的离屏检查。
- `imgui-pixels-ok`、`image-regression-ok`、`forward-pixels-ok` 和 `gpu-live-ok`
  均出现。此前联网配置将离线开关传空，已改为默认 OFF。随后第 26 轮混合在 (7,6)
  读到 Alpha 192，按[量化规则](../guides/ci.md#整幅图像回归)补充逐源量化基准。
  单元测试拒绝同一轮廓内混用 191 与 192，Windows 另复验 ImGui 消费者 3 项。
- 本轮未验证 Linux 静态链接、XCB、硬件呈现 Fence 或真实设备丢失。

[XCB 双窗口复验](https://github.com/synchronized/granit/actions/runs/49841627669) 使用
`0502ac45`，Linux Clang 共享 Release 的核心 10 项、查看器 5 项、ImGui 消费者 3 项通过。
Xvfb 中由原生宿主创建和销毁窗口，验证零窗口编号及空连接拒绝、取消、连续呈现、
左窗排空后销毁、右窗暂停期间调整到 120×90 后重建及末帧关闭。
日志包含 `multi-window-ok`、`swapchain-ok`、`window-draw-ok`、`xcb-borrow-ok`
与 `surface-pair-ok`。Wayland 查看器另有 `viewer-dual-present-ok`。

#### 旧版退役后的完整原生矩阵

[Linux Native](https://github.com/synchronized/granit/actions/runs/49941775904) 验证
`19e1b44dcf3ec5f11cd147c1e640c5161a190a15`。Clang 与 GCC 的共享和静态 Release
各通过 10 项，含安装与父工程消费。GCC 严格构建保留警告即错误。共享配置验证了
两个安装前缀下的 Caors 查找，以及清除 `LD_LIBRARY_PATH` 后同目录部署的程序、宿主与插件。

Clang 共享版另通过查看器 5 项和 ImGui 3 项。Lavapipe 下得到
`viewer-dual-present-ok`、`surface-pair-ok`、`image-regression-ok` 和
`forward-pixels-ok`。其余三个配置只跑核心矩阵。同提交 Windows Clang 共享 Release
通过 10 项，静态 Debug 通过 11 项。未复验浏览器或独立硬件驱动。

### 216 交接预审

#### Caors 0.17.0 与可选 CPU 分析

核对[发布归档](https://github.com/synchronized/caors-core/releases/tag/v0.17.0)
与 `SHA256SUMS`、[锁文件](../../cmake/dependencies/caors_pin.cmake)一致后离线构建。
默认 Windows Clang 共享 Release 10 项、静态 Debug 11 项通过。静态父工程双窗用例
首次超过 45 秒，保留原限时单独复验通过，随后完整复跑通过。独立共享安装包查看器
5 项通过，运行目录无需 Tracy。Emscripten Release 9 项和 Chrome 双 Canvas 通过。

Windows Clang 共享 Release 开启 TRACY、DETAILED 和动态 Client 后通过 15 项，
含安装、插件运行库、查看器离屏像素和双窗。使用 Tracy 0.15.0 本机采集
`granit_model_viewer --smoke`，CSV 导出含 6 个 `viewer.render` 区间。
该结果验证 CPU 区间可见性，不代表性能基准或 GPU 时间戳。

#### 候选流程本地演练

使用[候选打包入口](../../tests/packaging/check_gpu_core.cmake)先打包再解包，
Windows Clang 共享 Release、静态 Debug 的安装及父工程消费通过。增加归档摘要后，
共享 Release 复验通过。Windows 快速过滤选中 8 项单元测试，全部通过。
修复旧版退役后 WebGPU 的 Port 配置引用，Emscripten Release 9 项通过。
Chrome 从解包安装树的独立消费者运行双 Canvas，得到 `surface-pair-ok`、
`forward-pixels-ok`、`image-regression-ok` 和 `gpu-live-ok`。

[交付脚本测试](../../tests/ci/test_delivery.py)使用隔离 Git 仓库和模拟制品，
验证提交变化、混合改动、失败汇总、版本门禁和文件篡改。三个相关工作流通过 actionlint。
未执行远端候选矩阵、真实主线更新、打标、草稿或公开下载。以上演练不作为正式版本验收。

#### Windows 联合 SDK

本轮只审核 `ad6c4a35` 的 Windows x64 Vulkan 共享开发包样本。Clang 23.1.7
使用 MSVC 19.41 ABI，CMake 4.5.1 与 Ninja 构建 Release。联合安装包含
GranitGPU、Caors 和 CaorsBuild，运行目录有两个 DLL，链接目录含导入库和各层静态库。

- 校验锁定源码归档的 SHA256。Caors、CaorsBuild、GLM、Vulkan-Headers、Volk、
  SPIRV-Headers、SPIRV-Reflect 和测试或示例使用的 Catch2、SDL3、ImGui、cgltf 共 11 项匹配。
- 安装目录 9 份许可文件的字节与项目或对应源码归档匹配。CaorsBuild 与 Caors 的
  LICENSE 相同。检查上述归档中的 NOTICE 文件名未发现独立条目。此项不涵盖其他目标
  或单独分发示例时的再分发审查。
- 本地生成外部清单，对 837 个安装文件逐一计算 SHA256，重新打开 ZIP 后逐项比对通过。
  该次本地 ZIP 的 SHA256 为
  `8cae302b2043aebb0362d03791730ad09f13cf671857d10436e1bc493335449b`。
  未验证重复构建的字节一致性。

未签发交接。仍需补齐 202、211–213 的前置证据，固定正式版本和候选提交，
按实际分发范围对静态、共享、Web 和宿主工具分别复核依赖、许可、运行闭包和归档。
未修改 Gneiss，真实宿主集成由消费方验证。
