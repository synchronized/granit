<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Granit contributors -->

# 材质迁移与 Slang 早期实验

[阶段索引](acceptance.md) · 以下为各次验证当时的环境和结果。当前操作见[验证指南](../guides/ci.md)。

## HLSL 增量编译和材质管线复用

[调用契约](../design/rendering/shader.md#宿主增量编译) · [宿主测试](../../tests/shader_tools/host.cpp)
· [管线测试](../../tests/unit/gpu/mock/lifecycle_test.cpp)

- 叶片 12 次请求首次编译 8 份。重排宏后重建 0 份，修改裁剪 include 重建 4 份，
  修改主文件重建 8 份。覆盖嵌套文件变化、依赖删除、解析器异常、恢复旧内容、
  容量淘汰、零容量和外部快照寿命。相同输入跨缓存摘要相同，更换工具链摘要或依赖后不同。
- 模拟设备保留颜色、深度、阴影三条管线。分别修改颜色、阈值和纹理后新增 0 条。
  替换主入口代码新增 1 条，复用相同代码和深度状态新增 0 条，再修改深度状态、
  颜色格式各新增 1 条。旧快照仍可复用原管线。
- Windows Clang Release 宿主工具在共享和静态 Caors 0.18.0 下各通过 2/2，
  两个独立安装消费者均通过。Windows 共享 Release、静态 Debug 和 Emscripten Release
  的生命周期测试通过。未运行 Linux，未测真实驱动创建次数、Gneiss 持久化或 Slang 缓存。

## Program 离线 Feature 投影

[使用契约](../design/rendering/shader.md#按-program-投影离线-feature) · [样例](../../tests/shader_tools/leaf.slang)

- 叶片的 AlphaTest、Detail 各取两个值，三个程序共请求 12 次。测试调用方按逻辑键去重，
  实际编译颜色 4 个、深度 2 个、阴影 2 个。8 份 SPIR-V 均由 Tint 翻译为 WGSL，
  原始和回译 SPIR-V 均经校验。只在 AlphaTest 开启时读取裁剪依赖。
- 供值和声明重排不改变逻辑键，修改宏编码只改变编译输入。覆盖未确认消费、缺少必填值、
  非法来源、越界、重复值、宏冲突及程序引用诊断。
- Windows Clang Release 下，宿主工具分别链接动态和静态 Caors，两个配置各通过 2/2，
  独立安装消费者均完成编译和运行。根工程复用已安装的动态 Caors，着色器测试 2/2。
  未运行 Linux。本项不测设备管线重建次数或 Slang 特化。

## Alpha Mask 颜色、深度与阴影覆盖

[材质管线](../design/rendering/material.md#alpha-mask-与纯深度绘制) · [安装消费者](../../tests/regression/rendering/mask_case.h)

- 全屏三角形覆盖 4×4 像素，四列纹理 Alpha 字节分别为 0、64、128、255。
  同一材质依次发布阈值 0.5、1、0，复用管线。三条路径各保留 8、4、16 个像素。
  每次逐像素对照 CPU 预期并核对四个通道，包括阈值相等时保留。
- 纯深度入口没有颜色输出。下一遍加载深度，使用无裁剪的相等测试显示已写入区域。
  阴影入口共用标准 `cast.hlsl` 的编码函数，用 Alpha 区分零深度与透明清除值。
- Windows Clang Release 共享库 10/10、Clang Debug 静态库 11/11、Emscripten Release 9/9，
  宿主着色器工具 2/2。Vulkan 和 Chrome WebGPU 均输出 `material-mask-ok` 和 `gpu-live-ok`。
  未运行 Linux。
- 此项覆盖 HLSL 测试材质和真实附件，未覆盖标准场景自动选择投影物、级联和接收端过滤。

## 多个片元入口共用材质参数

[调用契约](../design/rendering/material.md#多个-program-共用一份材质参数)

- CPU 测试用模拟反射将主模板的裁剪阈值映射到深度与阴影布局的不同位置，
  检查默认值、覆盖和清除，拒绝未知 ID、类型冲突、重复用途、嵌套及跨族组合。
- 模拟设备在主入口完成、附加入口仍上传时拒绝部分发布。重新编辑使整批候选过期，
  两个旧绑定都保持可用。静态 Debug 增补测试曾发生一次崩溃，修正测试对模拟命令
  的重复访问后，原随机种子 104609759 通过，Windows 两个配置各连续通过 20 次生命周期测试。
- Windows Vulkan 和 Chrome WebGPU 安装消费者均输出 `material-programs-ok`。
  旧命令回读红色，新主入口和附加入口分别用双槽和单槽采样，均回读
  `(0, 128, 127, 255)`。此项验证共享数据的两份颜色输出，未验证真实深度和阴影裁剪。
- Windows Clang Release 共享库 10/10、Clang Debug 静态库 11/11、Emscripten Release 9/9。
  增补模拟设备用例后单独复测三项配置的生命周期测试。未运行 Linux。

## 同族材质资源迁移

[调用契约](../design/rendering/material.md#持续资源选择) · [Slang 专题](../plans/implementation.md#slang-专题-v059)

- 模板测试覆盖 ID 和名称冲突、漏绑、重复映射与槽位类型错误。设备测试检查拒绝迁移后
  旧候选仍可用，成功迁移撤销旧候选，显式丢弃不兼容选择后旧快照仍可用。
- 安装消费者先录制旧命令，再释放原视图和采样器的所有者。纹理参数 101 从槽 1
  展开到槽 3 和 4，采样器参数 202 从槽 2 移到槽 5。新模板重新准备、发布并解析管线。
  Windows Vulkan 和 Chrome WebGPU 回读的 RGBA 分别为 `(255, 0, 0, 255)` 和 `(0, 128, 127, 255)`。
- Windows Clang Release 共享库 10/10、Clang Debug 静态库 11/11、Emscripten Release 9/9，
  宿主着色器工具 2/2。两端均输出 `material-publication-ok` 和 `gpu-live-ok`。未运行 Linux。
- 使用 HLSL 样例验证第零组片元资源，未覆盖多 Program 投影或 Gneiss 资产重载。

## 材质持续资源选择

[调用契约](../design/rendering/material.md#持续资源选择) · [资源保活](../design/gpu/resource-ownership.md#采样资源持有)

- 设备生命周期测试验证同一 View 和 Sampler 的独立捕获、公开 Ref 失效、
  资源权限与类型、参数和绑定重复、跨设备整批拒绝及失败后旧候选仍可轮询。
  部分清除保持设备关联，清空后可改用另一设备。持有选择不阻止设备关闭。
- 安装消费者先录制旧绑定，再由两个材质捕获同一组资源。释放原 Owner 后放弃准备，
  只改数值再准备并发布。清除选择、释放材质后才提交两份命令，分别检查旧、新像素。
- Windows Clang Release 共享库 10/10、Clang Debug 静态库 11/11、Emscripten Release 9/9，
  包括安装与父工程集成。Chrome 运行安装版 WebGPU 消费者得到
  `material-publication-ok` 和 `gpu-live-ok`。未运行 Linux。
- `2f92482b` 阶段仅按物理绑定号选择资源，跨模板迁移见上节。

## Slang 专题 v0.59

Windows，安装版 Granit GPU，Clang Release 共享库及 Emscripten Release 静态库。
外部输入为 `gneiss-granit-slang-codex-v0.59/validation`，未随仓库分发。
交接包的 33 个 Python 模型和 12 个 C++20 探针通过。以下为独立实验，未接入默认构建。

### 首轮对照（36912658）

使用 Vulkan SDK 的 `slangc 2025.11-12-gc5295eae2`。默认生成的 SPIR-V 1.5
及入口 main 与本次消费条件不符，显式指定 `-profile spirv_1_3 -fvk-use-entrypoint-name`。
原样组和对照组各有 23 对阶段产物，均通过 Vulkan 1.1 spirv-val、入口、Mesh 绑定和
字段偏移、依赖及缺失 Program 诊断检查。叶片按颜色、深度、阴影分别生成 4、2、2 组。

| 输入 | Windows Vulkan | Chrome WebGPU |
|---|---|---|
| 原样 Mesh | 23 个模块及四组读回通过 | 第三个模块 meshVS 失败，单独调用 getCompilationInfo 确认同一结构重复声明 location 0 |
| 对照 Mesh | 23 个模块及四组读回通过 | 23 个模块及四组读回通过 |

对照组只改构建目录中的输入副本。去掉 legacy.hlsli 的 POSITION 语义消除重复位置，
并用 SV_VulkanInstanceID 使 SPIR-V 直接使用 InstanceIndex，原样组额外使用 BaseInstance
和 DrawParameters。两种索引在非零首实例时需另测。这些改动仅用于定位差异。

四组检查分别为绿色三角形、固定参数丢弃、固定参数细节颜色和开启 Detail 的颜色入口。
后三组使用自制顶点入口传入 0.25。尚未绘制 Mesh、完整叶片深度和阴影，
也未验证真实泛型特化、Linux 或生产编译器集成。

### 固定版本复验（a109b20a）

使用 [Slang v2026.24.1](https://github.com/shader-slang/slang/releases/tag/v2026.24.1)
的 `slang-2026.24.1-windows-x86_64.zip`，下载后校验 SHA-256
`ce59e80bc83f2d7356e77ee5bb91ba28fa22efed293c1215e1cf3ed99c2a4cd2`。
探针默认检查工具版本，未将编译器加入 Granit 安装依赖。

- 原样 Mesh 无需修改。Windows Vulkan 与 Chrome WebGPU 均加载 25 个模块，
  各通过 10 组像素读回并正常排空。包含首轮四组以及颜色、深度、阴影各两组。
- 输入透明度 0.25，绑定阈值 0.25 时保留，0.5 时丢弃。直接创建无颜色输出的
  depthFS 管线时两端均失败。新增两个片段包装入口调用原深度或阴影函数并补颜色输出，
  随后清除颜色、加载深度、等深重绘，验证实际深度写入。未验证纯深度管线。
- 独立 WebGPU 页面使用原样 Mesh、64 字节视图和步长 80 的两条对象记录。
  首实例为零时，绘制一个实例得到透明黑，两个实例得到红色。
  对照绘制从实例一开始也得到红色。该页面直接使用浏览器设备，未通过 Granit 绘制 Mesh。
- 原样 SPIR-V 反汇编仍含 InstanceIndex 减 BaseInstance，WGSL 直接使用 instance_index。
  v0.59 规定首实例为零，两个后端均固定传零。非零值只用于观察差异，
  未在 Vulkan 实测。尚需验证 Granit 多组绑定绘制、泛型特化和其他宿主平台。

### 纯深度与 Mesh 消费者复验

固定使用上述 2026.24.1 工具，移除两个颜色包装入口，新增一个单组 Mesh 顶点入口，
合计 24 对阶段产物。Windows Vulkan 和 Chrome WebGPU 的安装版 Granit 消费者均通过以下检查。

- 直接用原始 depthFS、shadowFS 创建无颜色附件管线。片元输入为 0.25，
  阈值 0.25 保留、0.5 丢弃。下一次绘制加载深度并等深测试，连同颜色用例共 10 组读回。
- 保留原始两组 Mesh 编译及加载。实际 Granit 绘制使用构建目录中的单组副本，
  将对象表从组 3 绑定 0 改到组 0 绑定 1，采用 SV_VulkanInstanceID，首实例始终为零。
  视图大小 64 字节，对象步长 80 字节。声明最小范围仅 64 字节时管线请求失败。
  按两条记录绑定 160 字节，同一顶点流绘制一个实例得到全透明，两个实例得到全红，
  验证完整 8 × 8 目标。原始多组布局尚未通过 Granit 绘制。
- 所有读回完成后排空设备。标准阴影图仍将深度编码到颜色纹理，未切换到深度采样。

Windows Clang Release 共享库 10/10、Clang Debug 静态库 11/11、
Emscripten Release 9/9，含安装消费。覆盖纯深度加载前置、跨设备拒绝、
管线缓存隔离、数值等值覆盖迁移、清除后候选过期与已发布快照保留。
浏览器绘制由独立探针执行。未覆盖 Linux。

### 原始 Mesh 多组绘制

使用 Slang 2026.24.1 对 v0.59 的 validation/slang 再生成 24 对阶段产物。
[安装消费者](../../tests/shader_tools/slang/draw.cpp) 在 Windows Vulkan 和 Chrome WebGPU
保留单组对照，另以原始 meshVS、meshFS 绘制。视图为组 0 的 64 字节 Uniform，
对象表为组 3 的 160 字节只读 Storage，组 1、2 复用空组。首实例为零。

- 逐字节检查 8 × 8 目标。一个实例全透明，两个实例全红。仅平移相机后全透明，
  仅反向平移第二条对象记录后恢复全红。最后一轮在开始通道后释放输入组和缓冲区所有者。
- 无效组在通道开始时被拒绝。缺组、组序错误在绘制时被拒绝，之后仍可正常录制。
- Vulkan 对声明 DrawParameters 的模块要求设备支持 shaderDrawParameters。
  本次设备支持该能力，未在缺少该能力的硬件上复验。
- 安装包生命周期场景还覆盖两组复用同一采样视图、第二组与附件冲突、动态偏移越界和重试。
  Vulkan 校验层曾发现采样布局转换漏掉部分 mip，修正去重条件后，两个消费者均无校验错误。
  Chrome WebGPU 同样通过生命周期和图像读回。
- 原始 Mesh 仅有两个有效输入组，未验证四组均有业务数据、材质多组反射或容量分批。

### 四组材质与实例分批

在原始 meshVS 上增加[片元探针](../../tests/shader_tools/slang/material.slang)，
固定版 Slang 共生成 25 对阶段产物。安装消费者手工声明测试接口，生成脚本核对两个
目标的反射。视图和对象表仍在组 0、3。组 1 的光照与组 2 的材质均使用绑定 0、
名为 color 的 16 字节向量。只将组 2 交给材质实例准备和发布。

Windows Vulkan 和 Chrome WebGPU 均通过场景快照、视图、绘制列表和材质管线完成读回。
三个对象使用同一几何和材质。每条记录 80 字节，矩阵按行写入，单批预算 160 字节。

| 起始包 | 实例数 | 绑定范围 | 8 × 8 实测 |
|---|---|---|---|
| 0 | 2 | 起点零，160 字节 | 两个对象均移出视野，全部透明黑 |
| 2 | 1 | 对齐后的非零起点，80 字节 | 原点对象可见，青色光照乘黄色材质，全部不透明绿 |

首视图两批分别清除和读回，首实例均为零。第二视图使用同一场景快照，只保留首视图
索引 1 的对象。核对带代次身份后，将该对象重新打包为批内索引 0，复用尾批范围，
更新相机矩阵后全部为不透明绿。Windows Vulkan 已开启校验层，未报告校验错误。

Windows Clang 共享 Release 10/10、静态 Debug 11/11、Emscripten Release 9/9，
含安装消费。浏览器另运行生命周期消费者并读回图像。未覆盖自动生成材质映射或
生产 Slang 工具链。

### 复现

按[宿主工具指南](../guides/build.md#宿主着色器工具)构建 `host_contract`，用
`host` 指向它的可执行文件。将 slangc、spirv-val、spirv-dis、tint 加入 PATH。
在仓库根目录执行以下命令。
固定版本直接使用原样输入。旧工具对照可显式传 `--version 2025.11-12-gc5295eae2`，
输入改写另加 `--adapt-mesh`。不同实验使用不同目录，生成后重新构建对应消费者。

```sh
python -B tests/shader_tools/slang/probe.py ../gneiss-granit-slang-codex-v0.59/validation/slang build/sl059/original --host "$host"
cmake -S tests/shader_tools/slang -B build/sl059/native -G Ninja -DPROBE_DIR="$PWD/build/sl059/original" -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_COMPILER=clang++
cmake --build build/sl059/native
```

配置前将 Granit 和 Caors 安装前缀加入 CMAKE_PREFIX_PATH 环境变量。
运行 slang_draw。Windows 上另设 `VK_INSTANCE_LAYERS=VK_LAYER_KHRONOS_validation`
和 `VK_LOADER_DEBUG=layer`，对 slang_draw 和安装消费者的 `lifecycle --live` 核对校验层
加载日志，并检查有无 Validation Error 和 VUID。仅核对读回颜色无法排除布局错误。

Web 使用独立目录、Emscripten 工具链和对应 Web 安装包，
省略原生编译器选项。通过本地 HTTP 服务打开 lifecycle.html，成功时显示
`slang-draw-ok`。另从生成目录提供 HTTP 服务，打开 mesh.html 检查 `mesh-ok`。
