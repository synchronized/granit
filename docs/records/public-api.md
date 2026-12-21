<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Granit contributors -->

# 公共 API 与异步等待

[阶段索引](acceptance.md) · 以下为各次验证当时的环境和结果。当前操作见[验证指南](../guides/ci.md)。

## 公共 API 版本内验证

[开发顺序](../plans/archive/public_api_implementation.md#单版本开发顺序) ·
[使用示例](../../examples/headless/README.md) · [接口](../reference/modules.md#材质与前向渲染)

- 01、04、05a 保留现有上传、几何、场景和图入口。独立桌面示例使用单次上传回读、
  两个自定义通道及无外部模型的标准三角形。Windows Clang 共享 Release 和静态
  Debug 安装包各自编译运行三个程序，分别读回 4、4 和 65536 字节。
- 02 对比默认 Program 与完整路径的编码结果、空目标和失败阶段。03a 已迁移
  模板创建调用，覆盖数值与资源按名查询、大小写不同及缺失名称。
- 06a、06b 共用一个配置启动两个状态，拒绝重复开始，丢弃其一，移动另一个，
  销毁原协调器和输入后仍可取出一次 recipe。追加回读通道，在同一后端逐字节比较
  32×16 场景与手工组合的全部像素。Windows Vulkan 共享 Release、静态 Debug 和
  Chrome WebGPU 均观察到 `forward-view-state-ok` 和 `gpu-live-ok`。
- 原查看器逐帧收集绘制列表、准备阴影、天空和场景再组合，现改为 begin 和
  try_take。保留图提交、ImGui 与窗口控制。Windows Clang Debug 两项查看器测试、
  隐藏窗口回读、取消和双窗口呈现通过。未据此推断性能收益。

本地构建使用本分支源码，覆盖 `01226ec6`、`f703d6f6` 和 `917016bd` 的实现。
静态和共享按对应的 Caors 链接模式验证宿主工具，宿主工具本身是静态库。

| 复验配置 | 结果 |
|---|---|
| Windows Clang 共享 Release、静态 Debug | 完整 CTest 分别 10/10、11/11 |
| Windows MSVC Release | 完整 CTest 10/10，未开启实机测试 |
| Emscripten Release | 完整 CTest 9/9，浏览器另验 |
| Windows Clang 宿主工具及安装消费 | 两种配置的四组测试各 4/4，独立示例各输出两个目标、四份阶段制品 |
| 交付脚本 | 10/10，CI 范围策略检查通过 |

Web 消费者首次在 Standard 链接完成前安装，混用旧静态库导致未定义符号。
完整构建后重新安装并链接，Chrome 通过整图对照。
本轮未执行 Linux、七组候选 SDK、发布下载复核或真实 Gneiss 接入。
03b、05b 和异步适配仍按需求评估。发布验收以[固定候选](../guides/release.md)为准。

### 通用视图迁移复验

在 `ce7a795c` 之后的本地实现上，Windows Clang 共享 Debug 的 CTest 通过 12/12。
覆盖同一快照的独立剔除和 LOD、正交与透视移轴、非法更新保留旧结果、移动及尺寸不匹配。
另运行前向示例、查看器像素回读、取消和双窗口呈现。共享 Release 安装包通过 Slang
绘制消费者和场景基准的运行检查，未据此比较性能。

Windows Vulkan 共享 Release、静态 Debug 和 Chrome WebGPU 分别通过
[安装消费者](../../tests/regression/rendering/unlit_case.h)的原有固定图像基线与新增的
32×16 移轴正交对照。主视锥排除遮挡物，阴影仍使用完整快照。启动后更新输入视图，
取回结果与同后端独立构造非对称投影的手工路径逐字节相同。此次未复验 Linux、MSVC
或任意子矩形视口。

### 材质发布与异步推进复验

在 `fbfde68d` 之后的本地实现上，[无窗口前向示例](../../examples/headless/forward_rendering.cpp)
与查看器采用 `prepare` 和 `try_publish`。Windows Clang 共享 Debug 的 CTest 通过 12/12，
前向回读 65536 字节，查看器离屏、双窗口和取消检查通过。补充附加 Program 在途和过期
断言后单独复跑生命周期测试，90 个用例通过。覆盖等待、错实例、错设备、移动、候选过期、
准备失败保留旧快照及重复发布。

Windows Clang 共享 Release、静态 Debug 的 Vulkan 安装消费者及 Chrome WebGPU
使用[自定义材质](../../tests/regression/rendering/material_case.h)验证发布结果与当前快照的绑定一致，
均通过 `material-publication-ok`、`forward-view-state-ok` 和 `gpu-live-ok`。
此次未复验 Linux、MSVC 或完整发布矩阵，未引入协程适配器。

### 公共 API 一致性复验

2026-12-20，基于 `5de3eb1d` 的本地修复。逐项核对默认 Program 编译、材质候选、
视图与前向状态、图执行及安装消费。对照 v0.76.0 标签整理[迁移步骤](../guides/build.md#从-v0760-迁移到当前开发版)。

- 复现重复选择原纹理、采样器和数值时修订从 2 变为 3，导致旧候选过期。
  修复后重复整批或仅重传采样器均保持修订和候选。原所有者释放后仍拒绝失效引用。
- MSVC 19.41 严格检查拒绝用整数初始化正交高度的可选浮点值。测试改用浮点字面量。
  旧构建目录的阴影缓存对象记录了零个头文件依赖，仍引用旧的绘制列表签名。
  新目录记录了 337 个依赖。共享、静态 Release 分别通过 10/10，包括安装与父工程消费，
  均未开启实机测试。
- Windows Clang Debug 除打包外通过 11/11，生命周期 90 例，前向回读、查看器离屏和
  双窗口通过。Emscripten Release 修复前通过 9/9，修复后复跑单元 7/7。
  Windows Clang 共享 Release Vulkan 和 Chrome WebGPU 重新安装、编译并运行消费者，
  均输出 `material-publication-ok`、`forward-view-state-ok` 和 `gpu-live-ok`。
- 交付脚本 10/10，规范锁文件及文档检查通过。本机未启用 WSL。本轮不覆盖 Linux、
  同一冻结提交的七组 SDK 验收或发布下载复核。

## API-07 协程观察

07c 的隔离实验见提交 `256af457`，07d 的独立适配器见 `7b45ffae`。
07e 使用 Caors 0.19.0 和[直接等待接口](../design/public-api.md#api-07-可选协程适配)。
本地发布归档通过 SHA256 校验，各配置分别安装 Caors 与 Granit 再构建
[独立消费者](../../tests/backends/common/async.cpp)。

- Windows Clang 共享 Release 和静态 Debug 的 Vulkan 消费者通过 CTest，
  Emscripten Release 在 Chrome 无头 WebGPU 下输出 `async-gpu-ok`。直接等待设备和
  缓冲区，上传 42，取消一份提交观察，验证另一份观察成功且回读字节与 42 一致。
  宿主只推进实例和渲染执行器。
- 上述三种配置分别通过七组 GPU 与渲染图契约测试。Windows 两种配置还独立构建并运行
  非协程的 `gpu_minimal` 与 `graph_minimal`，各回读四字节。
- 模拟后端覆盖立即失败、初始化途中关闭、作用域拒绝登记、无续体许可和取消观察。
  比较回读等待与直接查询在前序提交失败、数据缺失、映射期间设备丢失时的错误。
- 复验时以 `tests/packaging/caors_async` 为独立 CMake 源目录，
  `CMAKE_PREFIX_PATH` 指向对应安装前缀。桌面构建后运行 CTest。Web 还需指定
  Emscripten 工具链并将前缀加入 `CMAKE_FIND_ROOT_PATH`，通过本地 HTTP 打开
  构建目录中的 `lifecycle.html`，检查上述输出。

本轮未验证 Linux、跨线程恢复、真实设备丢失或 Gneiss 宿主集成。
未运行发布矩阵或联网冷构建。

## API-00 使用侧基线

[目标程序与候选签名](../design/public-api.md#api-00-使用侧评审稿)。
审计起点为文档分支 `a8847506`，相对 `main@7d6d3046` 仅修改文档，工作区干净。
以下在 Windows 使用已有构建目录和安装包复跑，未做干净构建，未验证候选接口。

| 检查 | 本轮结果 |
|---|---|
| Windows Clang 共享 Release、静态 Debug，Emscripten Release 的 CTest unit 标签 | 分别 8/8、8/8、7/7 |
| Windows Clang Release 宿主工具和安装消费，Caors 共享、静态 | 四组各 4/4 |
| Windows Clang Debug 查看器 | viewer 模型和相机 2/2，隐藏窗口回读 viewer-pixels-ok |
| 安装消费者 lifecycle | Windows Vulkan 共享、静态及 Chrome WebGPU 均观察到 graph-execution-ok、material-publication-ok、forward-pixels-ok 和 gpu-live-ok |

另用两个临时 CMake 消费者从安装包查找 GranitGPU，Windows Clang 共享 Release 与静态
Debug 分别编译运行。只链接 gpu 的程序将整数 12345 的四字节表示上传并在同一编码器
读回，一次提交后逐字节一致。只链接 render_graph 的程序清零四字节临时资源并用
副作用 Pass 读回，全零。两者均在宿主推进下排空。第三个程序以现有
[查看器](../../examples/model_viewer/viewer.h)的手工装配为基线。

复验时对上述运行库目录执行 `ctest --test-dir <目录> -L unit --no-tests=error`，
宿主和安装消费者去掉标签条件，查看器使用 `-R viewer` 及测试程序的
`--smoke`。设备和浏览器步骤见[实机指南](../guides/build.md#验证无窗口设备)。
临时程序只验证 API 组合可行性，下一阶段再纳入独立示例和回归。未复跑 Linux、
MSVC、完整打包及发布矩阵。阶段结果不替代固定提交的候选验收。
