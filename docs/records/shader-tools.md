<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Granit contributors -->

# 着色器工具与制品交接

[阶段索引](acceptance.md) · 以下为各次验证当时的环境和结果。当前操作见[验证指南](../guides/ci.md)。

## v0.85.0 材质布局、增量构建与效果复用

2026-12-22，开发分支本地集成。GPU 状态与采样基础见[设备验收](device.md)。

- `18bb0b3c` 将无设备材质布局作为独立安装目标。GRSH v5 保留字段类型，
  对照离线和运行时的 GUID 映射、矩阵与数组写入及资源绑定。旧制品可读取，
  缺少必要字段类型时拒绝布局解析。
- `b3d467b0` 覆盖源码依赖命中、缺失路径变化、过期计划拒绝、变体筛选、去重、
  取消与部分失败。批量生成单目标和双目标测试制品，检查 SPIR-V 和 WGSL。
- `2f8972b5` 在自定义 Slang 中调用标准光照与颜色转换函数，读回 Alpha 与
  CPU 参考值相差不超过一个 RGBA8 量化单位。自定义 Pass 验证阴影版本读取声明、
  视图和投影参数，阴影像素由标准接收端回归覆盖。该声明本身不证明独立绘制执行。

累计验证使用 Windows Clang，共享 Release 非压力测试 26/26，静态 Debug 27/27。
宿主工具源码和安装消费各 4/4，交付脚本测试 27/27。父工程仅工具和工具与运行库
组合构建通过。安装后独立导入布局、运行库优先和工具优先三种消费者均构建并运行，
人为改变布局签名后配置按预期拒绝不兼容的运行库。

Emscripten 单元测试 21/21，另行运行的安装消费测试通过。
Windows Vulkan 开启验证层，Chrome 无头模式使用
WebGPU，均取得 `array-cube-depth-ok`、`image-regression-ok`、`forward-pixels-ok`、
`shader-update-ok`、`material-rebind-ok`、`device-rebuild-ok` 和 `gpu-live-ok`。
本轮未运行压力测试、Linux 及远端发布矩阵。可选离线工具的评估结论见
[版本计划](../plans/reusable-rendering.md)。

## 程序快照与材质消费

2026-12-21，开发提交 `3660d5cc`，Windows Clang 与 Emscripten 分阶段本地验证。
使用[安装消费者](../guides/build.md#宿主着色器工具)和[热更新用例](../../tests/backends/common/reload.inc)
覆盖无阶段别名的泛型程序、原库释放、材质迁移、旧绘制保活和设备重建。

- Windows Release 共享 25/25、Debug 静态 26/26、Emscripten Release 23/23。
  宿主工具 4/4、静态宿主示例 1/1、查看器 5/5、无窗口示例 3/3。
  本地安装探针对两种格式分别比对文件和分块加载的 5 个程序，20 次查询均匹配。
- 双目标嵌入库通过 Chrome WebGPU 7 个生命周期场景。随后给热更新用例补充空程序、
  异端程序和混合输入拒绝断言。最终 Windows Vulkan 安装消费者 8/8，
  Chrome WebGPU 使用仅含 WGSL 的标准库另跑普通和多窗口场景，均通过。
  后两项使用 `embed` 嵌入标准库，并单独附带双目标热更新测试程序。
- 未测试浏览器网络获取外部归档、Linux 或远端 CI。该记录不作为候选版本签发结果。

## GRSL v1 单目标交付

2026-12-21，Windows Clang，开发提交 `e1dbf6aa`。以下为分阶段本地证据，
运行库矩阵在最后的 CLI 输出拆分、查看器副产物声明和宿主测试补充前执行，
这些变更未改变运行库。最终工具与查看器分别复验。未执行 Linux、远端 CI 或发布验收。

- 关闭运行库独立安装工具，宿主消费者 4/4，静态 Caors 下独立 Shader Program 示例 1/1。
  [宿主契约](../../tests/shader_tools/archive_inputs.inc)覆盖共享阶段、变体实参、跨 Shader
  同名程序、顺序无关、别名冲突与裁剪。[命令行检查](../../tests/shader_tools/portable.py)
  比较嵌入头与重新嵌入的文件，核对两端程序集合。
- [显式构建](../guides/build.md#宿主着色器工具)的标准库实测如下。字节数取决于工具链和源码。
  Vulkan 为 18 条记录、22 份载荷、171396 字节，WebGPU 为 18 条、22 份、103648 字节，
  双目标为 36 条、44 份、274964 字节。
- 独立安装探针使用 4 个 surface 变体和一个 pick 程序，对两个单目标库分别走单文件和分块
  加载，释放输入后 20 次查询均匹配原片元代码，缺失目标未回退。探针为本地实验。
  [固定样本](../../tests/unit/gpu/core/shader_codec_test.cpp)另测重新封装摘要后的错误引用。
- Windows Release 共享 25/25、Debug 静态 26/26、Emscripten Release 23/23，
  Chrome 常规回归 10/10。另用同一份双目标嵌入头构建安装消费者，Windows Vulkan 8/8，
  Chrome WebGPU 生命周期 7/7，覆盖像素、热更新和设备重建。Web 独立消费时将
  `CMAKE_FIND_ROOT_PATH_MODE_PACKAGE` 设为 `BOTH` 以定位本地安装的目标 SDK。
- Vulkan 单目标嵌入头通过查看器 5/5、无窗口示例 3/3。未独立在浏览器加载单目标文件。
  `inspect` 校验目录、引用与摘要，完整反射由运行库解码。旧版归档须重新构建。

## 归档输入与分块原型

2026-12-21，Windows Clang，基于 `4dcccb61`，宿主改动见 `0edc613b`。
关闭运行库独立构建并安装工具，Release 共享 Caors 下的宿主消费者四项通过；
Debug 静态 Caors 下的独立 Shader Program 示例通过。运行库沿用 `a3a59233` 对应的
Windows Release SDK，未变更 GPU ABI。使用新入口布局的宿主程序须重新编译。

### 可重复的契约检查

执行[宿主消费者](../../tests/shader_tools/CMakeLists.txt)的 `granit.shader.program`。
[输入用例](../../tests/shader_tools/archive_inputs.inc)用同一顶点分别连接 surface 和 pick。
surface 有两个 Feature 取值和两个片元泛型取值，pick 不消费这两项。对每个格式检查
顶点 GRSH 字节相同、四份 surface 片元可区分，以及单目标编译只返回请求格式。
[缓存用例](../../tests/shader_tools/artifacts.inc)核对实参类型、次序、入口归属及副本寿命。

### 隔离实验

用上述组合的等价 Slang 样本，通过安装包编译两个目标。以一个固定 Shader、portable
配置和一个已知 Feature 为限。若省略片元泛型实参，十条记录只能区分六个键。
加入实参后每个目标可精确查到五条记录。对完整 GRSH 字节去重，反向输入得到相同文件。

| 目标 | 阶段引用 | 唯一制品 | 原始字节 | 去重后字节 | 原型文件字节 |
|---|---:|---:|---:|---:|---:|
| 双目标 | 20 | 12 | 10114 | 5434 | 6322 |
| SPIR-V | 10 | 6 | 6390 | 3262 | 3742 |
| WGSL | 10 | 6 | 3724 | 2172 | 2652 |

单文件和分块输入得到相同键与阶段字节。WGSL 样本逐位置截断和逐字节翻转最低位，
另测重算目录摘要后的越界引用、阶段对调、乱序载荷未重映射、少块和重复键，
共拒绝 5309 个错误输入。将双目标文件还原的各阶段交给现有 `load_encoded`，
释放输入后核对两端反射，Vulkan 成功创建十个模块。

实验使用独立脚本和简化数字键，没有实现通用字符串目录、任意实参编码、别名或正式
C++ 整库加载器。测量值只代表该样本。未通过新归档验证浏览器、真实绘制或热更新。
归档脚本和临时文件未纳入 SDK，后续须以正式协议和固定反例重验。

## 跨 Program 材质映射与管线复用

[材质绘制契约](../design/rendering/material.md#alpha-mask-与纯深度绘制) ·
[独立安装消费者](../../tests/regression/rendering/mask_case.h) · [测试着色器](../../tests/shader_tools/mask.slangh)

- Windows Vulkan 共享 Release、静态 Debug 和 Chrome WebGPU 静态 Release 均通过
  `material-mask-ok`、`material-pipeline-reuse-ok` 及 `gpu-live-ok`。
- 深度入口交换透明度与阈值的偏移，更改字段名和默认值，将 Uniform 和纹理从槽
  0、1 移至 2、3。主模板按 ID 提供数值和纹理。阈值依次为 0.5、1、0，
  每轮核对颜色、纯深度相等探测和阴影各 16 个像素的全部通道。
- 每轮重新解析四条绘制管线，保留上一轮所有者。后两轮逐项核对新旧公开身份不同、
  底层记录 ID 相同且至少有两个公开身份。四个用途的记录彼此不同。
  这里验证设备内仍存活的管线复用，不涉及驱动缓存持久化。

## 绘制预检与模块隔离

[绘制管线](../design/rendering/material.md#130-绘制管线解析) ·
[模块测试](../../tests/unit/gpu/mock/lifecycle_test.cpp) · [安装消费者](../../tests/backends/common/lifecycle.cpp)

- Windows Clang Debug 12 项通过，查看器像素和双窗口呈现通过。模拟设备确认槽位冲突、
  Uniform 范围超限或布局缺槽时，绘制请求直接失败，后端模块创建次数不变。
- Windows 动态和静态 Shader Tools 缓存测试确认更改导入文件后，SPIR-V 和 WGSL
  的片元代码均改变。模拟设备用同名库快照注入候选模块失败，两个设备仍命中旧模块，
  随后分别创建新模块。旧版本由调用方保留。
- Windows Vulkan 共享 Release、静态 Debug 和 Chrome WebGPU 静态 Release 中，
  两台逻辑设备从同一库请求相同计算代码，库释放后分别取得模块。互查身份被拒绝，
  释放第二台设备的模块后第一台仍通过计算和图像回读。真实设备未注入后端更新故障。

## Shader 资源预算

[Portable 资源预算](../design/rendering/shader.md#portable-资源预算) ·
[设备绑定预检](../design/gpu/binding-pipeline.md#设备绑定预检)

- Windows 共享和静态 Shader Tools 的源码及安装消费者各通过 4 项测试。实际编译覆盖
  跨组 12 与 13 个 uniform、顶点位置 16、256 次工作组调用和共享存储边界。
  SPIR-V 和 WGSL 均接受 4096 个 `uint` 的共享数组，拒绝 4097 个。
- Windows Clang Debug 根工程 12 项测试通过，模拟设备覆盖跨阶段绑定合并、冲突、
  设备限额及关闭后调用。查看器通过隐藏窗口和双窗口呈现检查。
- Windows Vulkan 共享 Release、静态 Debug 和 Chrome WebGPU 静态 Release 安装消费者
  在创建模块前预检计算入口绑定，均通过图像、Forward、材质遮罩回读及 `gpu-live-ok`。

## 阶段制品交接

[公共接口](../design/rendering/shader.md#从-program-到运行库) ·
[生成与复验](../guides/build.md#宿主着色器工具) ·
[解码测试](../../tests/unit/gpu/core/shader_codec_test.cpp)

- Windows Clang Debug 根工程 12 项测试通过。检查截断、摘要损坏、版本及长度错误、
  尾随数据、同格式重名、整批失败和输入释放后的读取。查看器通过隐藏窗口像素和双窗口呈现。
- 用同一份双端编码表和回归基准构建 Windows 共享 Release、静态 Debug 和 Web 静态
  Release 的独立安装消费者。22 个标准入口各有两种目标格式。按目标比对代码后，
  Vulkan 与 Chrome WebGPU 均通过图像、Forward、材质遮罩回读及 `gpu-live-ok`。
  Chrome 的 `broken` 诊断来自故意提交的无效 WGSL。
- 验收覆盖 Granit 代码与反射的交接。未运行 Linux 或 Gneiss 的资产导入、打包和发布。

## Program 编译缓存

[公共调用](../design/rendering/shader.md#program-增量编译) ·
[宿主契约测试](../../tests/shader_tools/host.cpp)

- Windows Clang Release 在共享和静态 Caors 下分别构建 Shader Tools 与安装包独立消费者。
  四种配置各通过 host、program、cache 和 portable 检查。新增导入路径用例单独复验 cache。
- 验证双目标顺序归一、单目标隔离、会话移动、工作会话重建计划、工具链摘要变更、
  跨线程及回调重入拒绝、零容量、最近使用顺序与淘汰后只读制品寿命。
- 导入 `palette_color` 时先仅提供 `palette-color.slang`。新增优先路径
  `palette_color.slang` 后，即使正文相同，复核旧计划仍报读取错误。
  新会话重新分析后选择优先路径。另覆盖依赖删除、正文变化、读取异常与验证器缺失。
- 使用宿主契约测试模拟 Cooker 的工作会话，未接入真实 Gneiss 资产队列、磁盘缓存或设备预算。
  本轮未在 Linux 上运行验证器。

## 查看器和回归测试分离

- Windows Clang Debug 根工程 12 项测试通过。分别运行查看器测试程序的隐藏窗口回读、
  设备初始化取消和双窗口呈现，确认相机输入、像素变化和交换链生命周期。
- Windows Release 离线执行 [桌面安装验证](../../scripts/check_desktop.cmake)，
  查看器 5 项、ImGui 3 项通过。使用本轮安装目录的标准源码重新生成 Vulkan 头，
  关闭测试入口重建示例，确认 Ninja 构建图未引用测试目标或回归目录。
  恢复测试入口后查看器 5 项复验通过。
- [标准编译工具](../../tools/shader_compiler/main.cpp)在共享和静态 Caors 下分别从源码、
  已安装的 Shader Tools 构建，各通过 3 项检查。生成的双端头与迁移后的基准逐字节一致。
  Vulkan 和 Chrome WebGPU 消费者均通过图像、Forward 和材质遮罩回读。
- 未在本机执行 Linux Wayland 验证。查看器使用 Vulkan 制品，浏览器覆盖来自独立消费者。

## 标准 Program 双端像素验收

[生成与安装步骤](../guides/build.md#宿主着色器工具) ·
[组合清单](../../tools/shader_compiler/main.cpp) ·
[设备消费者](../../tests/backends/common/lifecycle.cpp)

- Windows Clang Release 复用[源码分析](#shader-tools-源码分析)的工具配置。
  共享和静态 Caors 的源码构建、安装后独立消费均通过三项 Shader Tools 测试。
  18 个绘制组合覆盖标准库全部 22 个入口。共享阶段在不同组合中的目标代码与反射一致。
  生成头与仓库基准逐字节相同，SHA-256 为
  `353557b69e266fa20d7de28b6b3f3baa6c4ca431dafd6688506793fdfd59335b`。
- 将同一个生成头通过 `GRANIT_TEST_PORTABLE_HEADER` 传给已有 Windows 共享及 Web
  静态 GPU SDK 的全新消费者构建。Vulkan `lifecycle --live` 和 Chrome WebGPU
  `lifecycle.html` 都返回 `image-regression-ok`、`forward-pixels-ok`、
  `material-mask-ok` 与 `gpu-live-ok`。浏览器的 `broken` 语法诊断来自故意提交的无效模块。
- 本轮验证标准代码生成和现有设备回读场景。未逐组合建立独立像素基准，
  未覆盖 Linux 或真实 Gneiss Cooker。

## Shader Tools 联合编译

[公共契约](../design/rendering/shader.md#program-联合编译) ·
[宿主消费](../../tests/shader_tools/host.cpp) · [复验入口](../../tests/shader_tools/CMakeLists.txt)

使用[源码分析](#shader-tools-源码分析)的 Windows 环境，静态及共享 Caors 的源码构建、
安装后独立消费均通过 `granit.shader.host`、`granit.shader.program`、
`granit.shader.portable`。带空格的临时目录也通过安装消费者的 Program 用例。

- 同模块及跨模块图形组合均能输出两端代码。分别验证单目标图形、WGSL 计算、
  共享 Uniform、实际入口、依赖和目标摘要。跨会话计划、缺失验证器及第二目标失败
  不交付部分结果。
- 拒绝 location、分量数、插值、资源类型与字段类型冲突，并拒绝组号 4。
  单独请求 WGSL 时，回译曾漏检等长的 `float4` 与 `uint4` 冲突。
  加入同源 SPIR-V 复核后原用例失败如预期，合法请求仍只返回 WGSL。
- 本轮未验证 Linux、真实 Gneiss Cooker、完整设备预算或新制品的双端像素结果。

## Shader Tools 构建计划

[计划接口](../design/rendering/shader.md#构建计划) · [宿主消费](../../tests/shader_tools/host.cpp)

使用[源码分析](#shader-tools-源码分析)的 Windows 配置。共享和静态 Caors 的源码构建、
安装后独立消费均通过 `granit.shader.host` 与 `granit.shader.portable`。

- 交换目标顺序、用显式零代替默认零、提供合法但未消费的维度均保持原指纹。
  目标集合变化只影响指纹，快照变更后旧定义被拒绝，重建定义产生新指纹。
- 拒绝空目标、重复目标、未知配置、非法供值及条件宏冲突。真实 Slang 片元入口
  被投影宏移除时，计划失败。
- 同输入在独立工作线程重建后指纹一致。跨线程使用原会话、跨会话认领计划均被拒绝。
  移动构造和赋值转移身份，原会话被覆盖后仍可读取旧计划。

未覆盖 Linux、真实 Cooker 队列、联合链接或计划到双目标制品的端到端交付。

## Shader Tools Program 配对

沿用[源码分析](#shader-tools-源码分析)的 Windows 宿主环境，静态和共享 Caors 的
源码构建及安装消费者均通过 `granit.shader.host` 和 `granit.shader.portable`。
[消费用例](../../tests/shader_tools/host.cpp)使用 Slang 目录验证自动图形与计算组合、
显式共享顶点与纯深度、函数体更新、新增入口不抢占、规则摘要和会话结束后的变体投影。

缺失历史、切换来源、签名变化、快照不符、跨条件组合、孤立片元、重复键、
同键换绑和孤立规则均拒绝。未覆盖源码内组合声明、联合链接或真实 Gneiss 持久化。

## Shader Tools 源码分析

[源码接口](../../include/granit/shader_tools/source.h) ·
[独立消费者](../../tests/shader_tools/host.cpp) ·
[构建方法](../guides/build.md#宿主着色器工具)

Windows Clang 23.1.7 Release、Slang 2026.24.1。宿主工具为静态库，分别搭配
Caors 0.18.0 共享库与静态库。源码构建与安装后的独立消费均通过
`granit.shader.host` 和 `granit.shader.portable`。安装消费时使用同一前缀下对应的
Caors SDK 和 CaorsBuild 配置。

覆盖普通函数库、显式片元入口、顶点与片元互斥条件、计算入口、重复分析修订、
读取错误、失败后恢复、重入、移动、跨线程拒绝和会话销毁后的目录读取。
本轮未验 Linux、完整 Program 解析或真实 Gneiss 导入流程。

## Shader Tools 会话原型

[候选契约](../design/rendering/shader-tools-api.md) ·
[独立实验](../../tests/shader_tools/session_probe/probe.cpp)

Windows Clang 23.1.7 Release、Caors 0.18.0、Slang 2026.24.1。使用已安装的宿主 SDK，
在仓库根目录执行以下命令，两个变量分别指向宿主安装前缀和 Slang SDK 根目录。

```powershell
cmake -S tests/shader_tools/session_probe -B build/session-probe -G Ninja `
  -DCMAKE_CXX_COMPILER=clang++ -DCMAKE_BUILD_TYPE=Release `
  "-DCMAKE_PREFIX_PATH=$hostSdk" "-DGRANIT_SLANG_ROOT=$slangSdk"
cmake --build build/session-probe
ctest --test-dir build/session-probe --output-on-failure --repeat until-fail:5
```

- Slang 在三个宏配置中分别枚举顶点、片元及两者，能显式检查未标注片元函数。
  原型逐条件检查入口名，拒绝跨条件拼接。同一条件新增片元后原配对仍有效，
  新配对可独立建立，沿用旧键和旧证据换绑则失败。
- 会话移动后原计划随身份转移。被覆盖、已销毁、其他线程或其他会话的身份均未通过。
  两个异步任务在收集会话销毁后独立重建，源码或宏变化未通过编译前检查。
  同输入经现有 `compile_slang` 生成的 SPIR-V 和 WGSL 各自逐字节一致。
- 连续五次通过。实验固定单模块、无重载签名和工具链，按值核对源码、入口与宏。
  配对和会话是实验内模型，未接入真实 Sidecar、正式计划摘要或 Gneiss 调度器。
  未测吞吐量及跨平台一致性。

## Slang 双目标反射与制品打包

[使用契约](../design/rendering/shader.md#语言与编译) ·
[混合字段](../../tests/shader_tools/mixed.slang) · [宿主消费](../../tests/shader_tools/host.cpp)

- 37 组输入中，34 组将入口、绑定、成员及目标代码一起生成至示例头。另三组分别核对
  混合字段、计算步长和不受支持的结构体。8 个叶片变体单独验证。
  混合用例的最后一个标量结束于第 68 字节，最小绑定覆盖尾部填充后为 80 字节。
  异阶段、绑定数量不符、同槽异长和非浮点顶点对象表均被拒绝。
- 标准示例、材质换槽、遮罩和计算消费者使用生成的接口。四组探针经相同宿主入口核对
  Mesh 和材质，组 3 的只读对象表步长为 80 字节。Vulkan 与 Chrome WebGPU 均通过
  双视图分批、覆盖和像素回读。Model Viewer 通过模型、相机与像素检查。
- Windows 共享及静态 Caors 独立安装消费者各通过 2/2。Windows Clang Release 共享
  10/10、Debug 静态 11/11、Emscripten Release 9/9。首次并行复验中共享库压力测试在
  关闭阶段超过 30 秒。保留原限制，单项连续两次及整套重跑通过，超时原因未确认。
  未验 Linux、远端 CI 及 Gneiss 资产导入。

## Slang 双目标迁移

[宿主契约](../design/rendering/shader.md#语言与编译) · [复验步骤](../guides/build.md#宿主着色器工具)

- Windows x64 使用 Slang 2026.24.1。联网冷配置下载并校验 SDK，离线配置复用缓存。
  共享与静态 Caors 下宿主及其独立安装消费者各通过 2/2，Tint 单工具包通过清单校验。
  [宿主测试](../../tests/shader_tools/host.cpp)覆盖受控 import、依赖失效、阶段冲突及跨组绑定。
  [制品检查](../../tests/shader_tools/portable.py)对 36 组制品和 8 个叶片变体执行独立验证。
- 实测同时指定位置和旧语义会使 WebGPU Mesh 顶点槽位偏移。改为只指定位置后，
  对比原生与 WGSL 回译制品的输入输出槽位。Chrome WebGPU 通过图像回归、前向光照和
  材质遮罩回读。Vulkan 验证层下完成真实设备生命周期，未报告验证错误。
  Windows Clang Debug 的 model_viewer 通过模型、相机和像素测试。
- Windows Clang Release 共享 10/10、Debug 静态 11/11、Emscripten Release 9/9。
  [专项探针](../../tests/shader_tools/slang/probe.py)另用 slangc 检查 25 组双目标入口，
  对 Mesh 与材质从两端反射生成一致的绑定表。Vulkan、Chrome 均通过双视图分批绘制。
  专项生成器只覆盖连续 float4 记录。未验 Linux 和远端工作流。
