<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Granit contributors -->

# 构建、平台与验收约定

[目标设计](README.md) · F01、F02。以下约束用于重建任务。当前可执行的配置与命令见
[构建指南](../guides/build.md)。跨项目条款只用于检查 Granit 直接消费或交付的边界，
不把宿主的依赖、平台和 CI 矩阵引入 GPU Core。CaorsBuild 的示例签名须在选定版本核实。

## 消费方平台条件

沿用原 CPB 编号。下列条款用于检查宿主组合、平台差异和分发行为。

| 条款 | 消费要求 |
|---|---|
| CPB34 | 版本或配置不兼容明确失败，不静默创建第二份冲突依赖。不新增跨项目万能 Dependency Manager。 |
| CPB35 | Package Version 不等于 ABI 保证。区分 Source/Binary/Runtime Identity/Protocol Compatibility。同版本同工具链受控 C++ ABI，影响共享布局、调用、内联及运行时行为的配置兼容。允许轻量 ABI/Build Info 检查，在普通 C++ 调用及注册前拒绝不兼容模块，不建立通用 ABI Reflection Framework。 |
| CPB36 | 统一 GLM 与 ABI 配置 |
| CPB37 | 优先审计 Build Info |
| CPB38 | 遵守 CCE 代码寿命 |
| CPB39 | Web 单线程首版基线。Async 保留真实异步完成，Coroutine/Jobs 不等于后台线程。CPU 工作须考虑宿主执行预算。实际可分片任务协作让出宿主，不假定立即 Ready 的 await 会 Yield。不可分割调用须测量，不新增全局 Frame Budget Scheduler |
| CPB40 | Web Threads 可选 |
| CPB41 | Web SIMD 可选。架构、工具链、构建启用与运行时支持分离，不预建通用 SIMD Dispatch Framework |
| CPB42 | Native/Web 生命周期统一 |
| CPB43 | 无异常正常失败与取消观察。真实可执行错误路径。不全局强制下游异常、RTTI、SIMD 配置，按公共 ABI 与 Usage Requirements 传播 |
| CPB44 | Web 不强制动态插件 |
| CPB45 | Static/Shared 分别验收 |
| CPB46 | Install Consumer Test。保留现有 Include 路径及增量策略，公共头独立编译。必要 Installed Detail 与纯私有头分离。按需聚合头及模板组织，不机械改名。生成头默认位于 Binary Directory。公共接口所需生成头按相同逻辑路径安装，私有 Backend 配置不公开。Build Configuration 与 Runtime Capability 分离。各物理库管理 Export Macro，粒度与名称留 C03/N9，导出不等于 ABI 稳定。Build/Install Tree 公共 Include 与消费者接口一致，不导出源码根或私有路径，正确声明传递编译及链接依赖。独立安装消费者验证可重定位、必要生成头、依赖、已承诺 Static/Shared 和 Headless 边界，不新增复杂 Packaging Framework。 |
| CPB47 | 跨项目依赖复用验收。检查直接及传递 Target 依赖、公共类型语义及内部逻辑分层，最小消费者编译链接及适用运行测试。Static/Shared/Auto 不变，Export Macro 按物理库确定。不为隐藏依赖强制 PImpl。 |
| CPB48 | 未执行测试不标记通过。验证独立构建、共享依赖解析及不兼容拒绝。Native Gameplay 验证跨 DLL 类型身份、Capability、指定 Registry 注册、分配释放、日志、执行设施、ABI 拒绝及关闭代码寿命。按平台记录实际证据。 |

CPB49：CMake 与 C++ 探测独立并验证一致性。各 Target 自行选择源文件、依赖及编译链接选项。不建立万能构建框架。探测模块应支持源码与安装消费者，避免目录变量作用域及全局副作用。通用 Detection 与项目 Build Validation 逻辑分离，增量扩展现有模块，不机械改名或将 Caors 自身限制施加给仅查询平台的消费者。

CPB50：AUTO 优先遵守宿主明确配置（包括 BUILD_SHARED_LIBS），无宿主选择时目标默认 Native Desktop/Android Shared、Web Static。iOS 按部署核验，未知平台要求明确配置。合法显式 Static/Shared 保留，不支持的组合明确失败。Native Gameplay 共享必要 Runtime，不冻结共享库数量。 粗粒度 Shared Runtime 优先作为部署候选，保持独立消费者边界。

## F01.1 第三方归属（DEP01–12）

| ID | 契约 |
|---|---|
| DEP01 | 依赖由实际使用模块负责。 |
| DEP02 | 最终组合工程协调共同依赖版本。 |
| DEP03 | Caors 不引入游戏或图形领域依赖。 |
| DEP04 | GLM 统一版本及 ABI 配置。 |
| DEP05 | Gneiss Platform 拥有 SDL3 Window。 |
| DEP06 | Granit SDL3 Surface Integration 可选，借用窗口。 |
| DEP07 | ImGui GPU Adapter 与应用 Context、输入及生命周期分离。 |
| DEP08 | Importer/Cooker 依赖不默认进入 Runtime。 |
| DEP09 | GPU Backend 不传播至 Headless。 |
| DEP10 | Tests、Benchmarks、Host Tools 不成为 Runtime 必需依赖。 |
| DEP11 | 复用前核验版本、配置及许可证。 |
| DEP12 | 选型、Target 可见性、物理链接分别决定。 |

归属：Caors Math/GLM、开发期 Catch2/ctrack。Granit GPU Backend、Shader Tools、可选 SDL3/ImGui Adapter。Gneiss World/EnTT、Platform/SDL3、Physics/Jolt、Editor/ImGui、Asset Importer/Cooker。具体 GPU backend、VMA、音频、Profiler、压缩及解析器选型与版本仍为候选。运行时只保留实际所需格式能力。Caors 当前 catalog 声明 GLM 1.0.3、Catch2 3.15.0、ctrack 1.1.0（固定审计 SHA 99db6521cfff3004f43a301811e7e816f4dafc9e），不等于新版本冻结或许可证原件验收。

## F01.7 CMake 基础设施（CMB01–18）

| ID | 契约 |
|---|---|
| CMB01 | Caors 提供公共 CMake 基础设施。 |
| CMB02 | 构建模块独立于 C++ Runtime 消费。 |
| CMB03 | 公共机制与项目策略分离。 |
| CMB04 | 统一 Warning、Werror 实现。 |
| CMB05 | 编译选项优先 Target 级。 |
| CMB06 | 不向第三方及消费者传播私有 Warning。 |
| CMB07 | 统一 Platform / Compiler / ABI 探测。 |
| CMB08 | Host 与 Target 探测分离。 |
| CMB09 | 统一 Sanitizer 配置机制。 |
| CMB10 | 统一 Static / Shared 解析机制，遵守 CPB27/50。 |
| CMB11 | 统一依赖解析及缓存机制。 |
| CMB12 | 各项目独立维护依赖 Catalog。 |
| CMB13 | 支持 Source Tree 与 Install Tree 消费。 |
| CMB14 | 根 CMakeLists 负责整体编排。 |
| CMB15 | 保留原生 CMake Target API。 |
| CMB16 | 不建立大型自动化构建框架。 |
| CMB17 | 公共构建模块具有独立版本兼容及测试契约。 |
| CMB18 | Caors 增量重构，Granit/Gneiss 重建采用。 |

### 详细设计（具体签名待核验）

L0 CMake/Toolchain。L1 Caors Build Modules。L2 Project Policy。L3 Project Composition。L1 不隐式读取各项目策略变量。modules/ 为公共机制，project/ 为私有策略，templates/ 为生成模板，toolchains/ 可选。vendor/ 与 3rd/ 命名不强制迁移。现有模块增量迁移，避免平行实现。

源码入口 `include("${CAORS_SOURCE_DIR}/cmake/CaorsBuild.cmake")`。安装入口 `find_package(CaorsBuild CONFIG REQUIRED)`（已确认入口名称）。加载只定义函数，不调用 project/enable_language、不创建 Runtime target、不下载、不修改全局 flags 或父 CACHE。编译探测在语言启用后执行。工具链由调用者在 project 前选定。公共入口须检查已加载版本/来源兼容，不能用 include_guard 静默掩盖冲突。Build package 与 Runtime package 可独立发现，版本随同一发布维护，不要求另建仓库或独立发版。

实施 API 规格（签名可经验证局部调整）：
```cmake
caors_detect_platform(PREFIX MY_TARGET)
caors_detect_compiler(PREFIX MY_COMPILER LANGUAGE CXX)
caors_target_warnings(my_target LEVEL STRICT WARNINGS_AS_ERRORS ON)
caors_target_sanitizers(my_target SANITIZERS address undefined)
caors_resolve_linkage(OUT_VAR my_linkage REQUEST AUTO)
```
Platform identity、capability、实际配置及 runtime 分离。多架构不伪造单一架构。编译器 frontend 与 compiler ID 分离（clang-cl）。探测结果用显式输出，不强制全局缓存。编译探针不得假定可运行目标程序。Warning 私有且按语言/编译器选择。不修改第三方 target。ABI 所需宏另走 usage requirements。Sanitizer 须验证工具链组合、编译和最终链接闭包，静态库 PRIVATE link options 不足以保证最终链接。不支持明确报错，不静默忽略。依赖机制按 DEP/CPB，catalog 归项目，Host tools 与 target libraries 分离。缓存仅复用已校验源码，不共享构建目录。Package 辅助不隐藏实际 export/link 关系。

验收要求：纯 CMake 加载无 Runtime、无联网。源码/安装重定位。重复加载与冲突版本。父工程变量不污染。C/CXX 与 clang-cl warning 参数。第三方及安装消费者不继承 Werror。sanitizer 最终链接。交叉编译不执行 target。AUTO 明确 OFF 与未定义区别。离线依赖及版本冲突拒绝。未执行测试。

## F01.2 依赖解析（DPM01–12）

| ID | 契约 |
|---|---|
| DPM01 | 各项目 catalog 声明 name/version/commit/url/sha256/marker/license。角色、来源策略及 ABI 约束由消费方声明。 |
| DPM02 | Parent Target 优先核验。不存在时按显式 PACKAGE 或 SOURCE 模式解析，不静默切换。 |
| DPM03 | 版本相同不等于配置兼容。未知 provenance 或 ABI 配置不能自动视为兼容。 |
| DPM04 | 共享源码缓存按 name+归档 SHA256，构建目录按项目/工具链/配置隔离。 |
| DPM05 | 复用现有锁、staging、校验、rename 发布。完成凭证不是源码树完整性证明，缓存只读约定，严格验收可重新解包。 |
| DPM06 | 缓存根、offline、timeout 显式输入。公共入口无项目根变量或 CACHE 副作用。 |
| DPM07 | 离线缺失或冲突明确失败。不自动删除用户缓存。 |
| DPM08 | 第三方配置由项目 adapter 负责。不全局 FORCE 父工程选项。 |
| DPM09 | Host Tool 与 Target Library 分开解析，交叉编译不得执行目标二进制。 |
| DPM10 | 固定归档优先。submodule/FetchContent 可按显式来源使用，不跟随浮动分支。 |
| DPM11 | Caors bootstrap 由宿主显式源码路径或已安装 Build package 提供。不依赖尚未加载的 resolver。 |
| DPM12 | 升级独立审查版本、摘要、许可证、ABI、平台和消费者。记录实际解析来源。 |

## F01.3 Target 与传递依赖

| ID | 契约候选 |
|---|---|
| TGT01 | Logical Module、CMake Target、Physical Library、Runtime Instance 分离。不按组件机械拆 DLL。 |
| TGT02 | PUBLIC/PRIVATE/INTERFACE 按实际编译及链接使用要求选择。公开头所需依赖必须传播。 |
| TGT03 | STATIC 的 PRIVATE 链接依赖可能进入最终链接闭包。安装包必须解析所需 Target。 |
| TGT04 | INTERFACE 表达使用要求及逻辑组件，不承诺物理隔离。聚合 Runtime 不证明最小二进制。 |
| TGT05 | OBJECT 仅用于内部编译组织。对象只进入一个预期物理所有者，显式验证 usage requirements、PIC 与符号。 |
| TGT06 | Native Host/Gameplay 共享必要 Caors/Gneiss Runtime。禁止静态副本冒充同一身份域。Web 静态组合。 |
| TGT07 | 直接使用的依赖直接声明。不得依赖偶然传递 include/link。公共头独立编译。 |
| TGT08 | Build/Install Tree 使用一致的 namespaced 消费入口。真实 Target 通过 ALIAS/EXPORT_NAME 映射，不重复构建。 |
| TGT09 | 组件 Package 只解析请求组件的必要闭包。不因聚合入口强制 GLM/GPU/SDL/Editor 进入无关消费者。 |
| TGT10 | Werror 等私有策略不传播。ABI 必需宏与特性通过 usage requirements。Sanitizer 最终链接另验。 |
| TGT11 | 真实依赖 DAG 不允许领域循环。共享物理库不能掩盖逻辑层违规。 |
| TGT12 | 验收独立/组合/安装消费者、静态最终链接、共享导出、跨 DLL 状态、Headless 与可选组件关闭。 |

候选实施方式：Caors 保留现有聚合物理 Runtime 与组件 Target，按消费者证据局部调整。Granit GPU Core 与 Backend/Integration 分层。Gneiss World/Physics/Rendering/Editor 按实际依赖切分，Headless 不链接 Granit。物理库数量与实际导出名留 N9。不新增万能 Target 创建函数。按下游现有任务验收，不新增编号。未执行 CMake。

## F01.4 第三方类型与公共 API

| ID | 契约 |
|---|---|
| API01 | 按语义、寿命、ABI 与平台边界选择 native alias / domain abstraction / explicit native interop / private implementation，不机械包装。 |
| API02 | GLM 保留原生别名及统一配置。公共基础数学类型按 CNP15 位于 caors 根 namespace，算法可按 CNP16 分组。逻辑序列化与 GPU packing 独立，遵守 CMA01–48。 |
| API03 | EnTT native entity 私有。公开 entity_id 遵守 GWE/EA，不另建平行实体分配器。 |
| API04 | 复用 EnTT view/group 的合法同步查询能力。不得公开无约束 registry，显式 unsafe 授权仍遵守结构安全点。 |
| API05 | Jolt BodyID、BodyInterface、Shape 等默认内部。领域身份及显式数学转换遵守 Physics/CMA。 |
| API06 | SDL_Window* 可在可选 Surface Integration 边界借用，宿主拥有窗口。不恢复 Granit Window。 |
| API07 | VkImage/WGPUTexture 等仅在可选 backend-specific interop 暴露。核心 API 不依赖后端头。 |
| API08 | Native interop 首版优先受控借用。导入/导出所有权、同步、状态、设备代次及释放另行设计，不默认允许。 |
| API09 | ImGuiContext* 可在可选 UI integration 借用。宿主负责 context/input/lifecycle，Granit 负责渲染适配。 |
| API10 | Parser/Importer/Allocator 实现类型默认私有。公共结果使用领域值，错误及借用寿命明确。 |
| API11 | 公开第三方类型即公开编译依赖。验证版本、宏、布局、CRT/STL、模块寿命及安装闭包。不把 native handle 持久化。 |
| API12 | 验收公共头独立编译、无关组件关闭、跨 DLL、失效借用及 native interop 同步。具体 API 签名不冻结。 |

以上已确认，不覆盖已确认 GWE/EA、GRO、GWP、CMA 契约。原任务编号不变。

## F01.5 Native / Web 平台差异

| ID | 已确认契约 |
|---|---|
| PLT01 | 核心领域语义一致，平台实现和能力可不同。不以功能完全相同为目标。 |
| PLT02 | 平台身份、工具链能力、构建启用、运行时能力分别表达。未知不视为支持。 |
| PLT03 | GLM/EnTT/Jolt 优先同一源码 pin。平台配置显式，Jolt Web 单线程实际可用性待验收。 |
| PLT04 | Web 单线程为 P0。不阻塞等待、忙循环或假定 co_await 自动让出。宿主主动推进。 |
| PLT05 | Jolt 保持自身 Jobs 接口。Web 采用经验证的单线程执行路径，不强制接入 Caors Jobs。不可分割 step 测量。 |
| PLT06 | SDL3 仅平台适配。浏览器事件循环、权限、页面生命周期由宿主处理。不恢复 Granit Window。 |
| PLT07 | 启用真实渲染时，Native 仅 Vulkan，Emscripten 浏览器仅 WebGPU。按目标构建选择单一后端，运行时查询实际设备能力，不跨 API 回退。 |
| PLT08 | 必需能力缺失明确拒绝。可选能力仅按明确产品策略降级，不静默更换语义或 backend。 |
| PLT09 | Native Gameplay DLL 与 Web 静态注册共享注册契约，不要求 Web 动态加载。保留模块代码寿命规则。 |
| PLT10 | Host shader/cooker 工具与 target runtime 独立构建。产物 profile 明确目标格式、能力和版本。 |
| PLT11 | Web threads/SIMD 为独立增强配置。线程部署条件与 SIMD 支持实际验收，不影响单线程基线。 |
| PLT12 | 按平台记录 configure/compile/link/run/functional。浏览器真实运行与 Node 测试分别记录，禁用能力及 Headless 边界验收。 |

### PLT07 构建与分发边界

按目标平台解析 GPU 后端。交叉编译时不能用构建机的平台决定目标 API。以下是消费和验收范围，具体 CMake 选项名待仓库核验。

| 构建目标 | 生产后端与输入 | 依赖边界 |
|---|---|---|
| Native 渲染程序及原生编辑器 | Vulkan，SPIR-V | 不探测、链接或分发 Native WebGPU Runtime，不要求 Dawn 或 wgpu-native 作为运行依赖。 |
| Emscripten 浏览器渲染程序 | 浏览器 WebGPU，WGSL | 通过选定的 Web 桥接层接入浏览器，不链接 Vulkan 后端。 |
| Native Host Tools | 可面向上述两种目标生成、检查或打包着色器 | 工具私有依赖不传播给 GPU Core。生成 WGSL 不要求创建 WebGPU Device。 |
| Gneiss Headless、纯 CPU 工具及 Mock 测试 | 无生产 GPU 后端要求 | 保持无渲染构建，Mock 只提供测试行为。 |
| Granit Offscreen / Headless Compute | 按实际目标使用对应生产后端 | 无窗口或 Canvas 仍可能需要真实 GPU 设备，和 Gneiss Headless 分别验收。 |

初始化只在已编译的 API 内选择适配器、队列与能力。若保留 AUTO 选项，仅在配置时解析为当前目标允许的实现。禁止的显式组合在构建配置期诊断，设备不可用在运行期报告。不得静默回退至其他 API 或 Mock。不要求动态插件、多后端共存或运行时切换。新增平台仍须独立声明并验收，未在此承诺其他系统或 API。

见[Granit 后端边界](architecture.md)和[后端与着色器验收](diagnostics-testing.md)。本规则只限定图形后端，不改变窗口、IO、物理或构建工具的选择策略。

## F01.6 许可证及发布打包

| ID | 已确认契约 |
|---|---|
| PKG01 | Source、Build Infrastructure、Development、Runtime、Host Tools 为逻辑交付类别，按产品组合，不强制五个归档。 |
| PKG02 | CaorsBuild 与 Caors 同发布版本，纯 CMake 独立安装/消费，不启用 C/CXX、不下载 Runtime 依赖。可重定位。 |
| PKG03 | 各项目独立版本、Tag、源码 pin、发布责任。组合产品记录实际依赖闭包，不以文档归档版本代替软件版本。 |
| PKG04 | Catalog 许可证字段仅为声明。按实际固定源码核验许可证原文、版权、NOTICE、修改及再分发义务。未知阻塞相关发布。 |
| PKG05 | 按实际交付闭包生成第三方清单，区分源码、静态链接、动态库、工具及未分发开发依赖。静态链接不免除义务。 |
| PKG06 | Manifest 记录项目版本、commit、目标平台/架构、工具链、ABI、构建配置、组件、依赖 pin/摘要、文件清单及文件 SHA256（归档自身摘要置于外部清单，避免自引用）。不含秘密或机器私有路径。 |
| PKG07 | Source 可提供精简源码包及可选离线依赖包。离线验收明确依赖准备条件，不宣称精简包自包含。 |
| PKG08 | Development 包包含实际公共头、链接产物、导出 Target 和必要依赖。Runtime 仅交付运行闭包。Windows DLL/import lib 分离，调试符号可选独立。 |
| PKG09 | Host Tools 按宿主平台分发，Target Runtime 按目标平台分发。Web wasm/js/资源及部署要求作为完整产品验收。 |
| PKG10 | 固定输入与构建记录为基线。字节级可复现需独立重复构建比较，不以 SHA256 或 pin 代替证明。 |
| PKG11 | 安装前缀迁移、独立消费者、静态/共享最终链接、离线构建、许可证清单及归档摘要验收。失败不发布。 |
| PKG12 | 复用 Caors Package 辅助机制，不统一三个项目的发布策略。沿用下游发布任务，不新增编号。 |

实施候选：CaorsBuild 纯 CMake 安装入口。每个归档包含适用 LICENSE/NOTICE 与 manifest，归档自身摘要放外部清单避免自引用。许可证清单按实际分发内容核验，SPDX/SBOM 可选，不强制新工具。发布流程保留历史证据，未核验具体第三方许可证原件及实际构建，不声称已通过。

## F02.1 共享测试基础设施（TST01–12）

本节已确认，不证明实现。沿用各领域验收及 GDT43–52，不新增任务。

| ID | 契约 |
|---|---|
| TST01 | CaorsBuild 提供可选纯 CMake testing 模块。加载不启用测试、不下载依赖。 |
| TST02 | C++ Test Support 独立开发期组件，不进入 Runtime 安装闭包。只提取实际重复机制。 |
| TST03 | CTest 为执行入口，Catch2 为默认 C++ 测试工具。允许独立进程、脚本及浏览器 runner。 |
| TST04 | 项目自行注册领域测试，显式 target、标签、超时、工作目录。不全局修改 BUILD_TESTING。 |
| TST05 | Unit/Contract/Integration/Consumer/Fault/Stress/Regression/E2E 分类可重叠。Benchmark 独立测量。 |
| TST06 | 确定性故障注入、手动推进、可控时钟按实际需求复用。不以 sleep 证明并发顺序。 |
| TST07 | 记录 pass/fail/skip/not-run。必需能力 skip 不通过发布门禁。 |
| TST08 | Mock 不替代实际 GPU、浏览器、DLL 或安装消费者验收。 |
| TST09 | Sanitizer 与异常配置显式。不将无异常 fatal 路径误判为可恢复。 |
| TST10 | 记录 SHA、工具链、配置、命令、退出码、seed、环境与覆盖范围。失败保留可复现材料。 |
| TST11 | Benchmark 记录环境、样本、分位数及基线。无测量依据不冻结性能阈值。 |
| TST12 | 共享机制而非统一领域 fixture。复用已有测试，不新增通用测试框架。 |

候选模块 caors_testing.cmake。优先原生 add_test/CTest labels，辅助函数仅处理重复配置。Granit 保留 T0–T4 与 GDT43–52，Gneiss 自有 World/Asset/Scene/Physics/Editor fixtures。

## F02.2 平台与 CI 验收矩阵（CI01–12）

| ID | 已确认契约 |
|---|---|
| CI01 | Local、PR、Nightly、Release 为执行等级，不替代 P0/P1 支持等级。 |
| CI02 | 风险驱动代表性组合，不做全笛卡尔积。发布覆盖实际声明支持的配置。 |
| CI03 | Caors PR 候选：Windows MSVC Shared Debug、Static Release。Linux GCC Static Debug、Clang Shared Release。Web Emscripten Static Release。 |
| CI04 | 扩展矩阵覆盖 clang-cl、补充链接组合、无异常、ASan/UBSan、独立 TSan、压力及安装消费者。不支持组合显式记录。 |
| CI05 | Granit CPU/Mock 与实际 Backend 编译、执行、图像回归分离。软件 GPU 与物理 GPU 证据分离。 |
| CI06 | Gneiss Headless 独立门禁，不依赖 GPU SDK/SDL3/ImGui。按能力增加 Asset、Physics、Rendering、Editor。 |
| CI07 | Node 与真实浏览器分别验收。Web 宿主推进、静态注册及部署条件独立记录。 |
| CI08 | No Exceptions 区分编译、合法运行、可恢复错误与预期 fatal 独立进程测试。 |
| CI09 | PR 按实际影响闭包选择测试。公共 ABI、构建模块及依赖变更扩大消费者覆盖。不确定则保守扩大。 |
| CI10 | 必需测试 skip/not-run 不通过发布门禁。重试保留首次失败，不以重试掩盖不稳定。 |
| CI11 | 共享 CMake 测试机制。CI 工作流由项目维护，通用可复用 workflow 按实际重复提取，不绑定 Runtime。 |
| CI12 | 固定 SHA、依赖、工具链、runner、命令、配置及结果。发布测试实际归档消费者，历史证据不自动等于当前通过。 |

PR 基础矩阵为已确认设计而非已运行配置。Nightly 扩展工具链、Sanitizer、并发压力及真实 GPU/Browser，Release 固定 SHA 覆盖声明支持的全部适用门禁。Granit PR CPU/Mock 与启用 backend 编译必需。实际 GPU、图像回归按改动和 runner，发布必需 backend 不允许缺失实际验收。Gneiss Headless 优先，领域门禁独立。性能测量不使用普通共享 runner 的波动结果作为未经校准的硬阈值。沿用 GDT43–52 及各项目原验收任务，不新增编号。未执行构建或测试。

## F02.3 Benchmark 与性能回归（BM01–12）

| ID | 已确认契约 |
|---|---|
| BM01 | 复用现有 ctrack 与 Jobs 测量基础，公共采样、统计、结果导出按实际重复提取。不强制新框架，Benchmark 不进入 Runtime。 |
| BM02 | Wall/CPU/Queue/Execution/GPU/End-to-end 时间分别定义起止与单位。重叠区间不简单相加，GPU 时间不以 CPU submit 时间替代。 |
| BM03 | 明确 workload、规模、seed、冷/热、构建/复用、并发、完成条件。准备与测量分离，另测端到端。禁止通过省略实际工作优化结果。 |
| BM04 | 记录 warm-up、独立轮次、样本数、原始样本、分位算法及 P50/P95/P99（样本充分时）、吞吐。保留异常样本与排除理由。 |
| BM05 | 记录 allocation count、实际覆盖字节、峰值、预算及资源保留。CPU/GPU/UMA 不重复求和，未知明确标注。 |
| BM06 | 比较须匹配硬件、OS、工具链、依赖、配置、backend、驱动、负载、计时及观测模式。不兼容结果仅作背景。 |
| BM07 | 普通 PR runner 仅 smoke 与趋势。专用或经校准环境才启用统计性能门禁。噪声或样本不足标为 inconclusive。 |
| BM08 | 先建立重复测量噪声基线，再按场景批准绝对/相对阈值及复测规则。不统一固定百分比。正确性与资源硬契约独立阻塞。 |
| BM09 | 基线固定 SHA 与原始数据，变更须独立审查、说明原因及影响。不得因回归自动刷新基线或删除失败轮次。 |
| BM10 | Caors 测 storage/allocator、Jobs 驱动及粒度、Meta/Codec、Diagnostics、Math。Granit 测 GPU 资源/提交/退休/传输/graph/rendering。Gneiss 测 ECS、Scene、Asset、Physics、Frame 与 Editor，按领域定义工作量。 |
| BM11 | GPU timestamp 支持与精度显式，异步读取不强制每帧 wait。区分 CPU submit、GPU completion、presentation。观测开关及成本单独测量。 |
| BM12 | 复用 既有上游证据、GRANIT-207–210、GDT50–52 及 Gneiss 领域验收。不新增任务，不以历史数据充当当前通过。 |

已确认执行原则：Local/PR smoke 验证真实工作及结果。Nightly 专用环境采样，Release 按批准门禁复测。报告保存 workload 版本、baseline/candidate SHA、环境、命令、原始样本、统计、资源指标、正确性结果与限制。冷启动、稳态、重建/复用分别测量。性能比较状态为 improved/unchanged/regressed/inconclusive/not-run，不替代 TST07 功能验收状态。阈值、工具选型、具体 API 和专用 runner 尚未冻结。未执行测量。

## F02.4 验收证据与发布门禁

| ID | 已确认契约 |
|---|---|
| EVD01 | 沿用 DAP21/B06 五维状态。任务关闭和发布事实独立，不以设计确认或实现存在代替验收。 |
| EVD02 | 源码、测试定义、编译、运行、性能、安装及发布证据分别标注实际证明范围。 |
| EVD03 | 执行时核验实际源码、配置、命令及结果。长期记录优先引用 Git、CI 和已有产物，同批任务共享证据。 |
| EVD04 | 普通任务仅保存 ID、结果、验收范围及证据引用。执行时区分 required/optional/not-applicable，说明不适用理由，不以 skip/not-run 冒充通过。 |
| EVD05 | 任务关闭须满足原任务全部必需条件。部分通过保留待办及剩余范围，不强制 Verify 修改生产代码。 |
| EVD06 | 能力门禁按消费者所需契约、平台、配置及 ABI 判断。Hard/Conditional/Optional 不等于整个上游任务状态。 |
| EVD07 | 在当前项目实施阶段，未满足 Hard 门禁可开发独立模块或明确隔离的 mock，但不得宣称实际集成通过。Conditional 按启用配置生效。 |
| EVD08 | 历史证据保留，相关变更按影响闭包重新验收。未变更范围可在明确依据下复用证据，不自动认定当前 HEAD 通过。 |
| EVD09 | 未解决问题留在原计划。执行日志交给 CI/会话，不默认入 Git。不得掩盖失败或降低门禁。 |
| EVD10 | 发布固定 SHA、实际交付配置、安装消费者及必要平台测试。缺失必需证据阻止对应发布，不阻止无关开发。 |
| EVD11 | 已验收任务移出活动待办，集中保留原 ID、范围、证据及历史映射，允许批量归档。回归重新打开原任务或关联新缺陷。 |
| EVD12 | Design 定义契约，Plan 定义范围及验收，Status/Evidence 记录实际事实。复用 CAORS/JOB/GRANIT/Gneiss 原任务，不建平行测试计划、逐任务验收文档或通用状态数据库。 |

执行规格：L1 普通任务集中一行或同批摘要。L2 里程碑集中记录能力、平台及限制。L3 仅重要性能、ABI、研究及发布保留必要详细证据，优先更新现有文档。详细执行报告默认不入 Git。CI 日志可能过期，关键发布证据保留可长期追溯摘要。任务关闭仍须全部必需验收通过。
