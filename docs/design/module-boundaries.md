<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Granit contributors -->

# 模块边界与着色器制品

**v0.81.0 设计方向已确认。** GPU 拥有公共着色器契约，Shader Tools
可直接依赖 GPU。先共享可独立包含的 GPU 公共头，按实际符号使用决定链接关系。
保留宿主工具独立构建，不增加顶级模块。目标格式解释收敛到工具和对应后端。
本页只涉及 Granit。当前发布接口仍见[着色器契约](rendering/shader.md)。

整库交付另见[归档设计](rendering/shader-library.md)，实施顺序见[版本页](../versions/v0.81.0.md)。

## 调查基线

按 v0.80.0 提交 `0a6b52111bf7f2e3f0845081650f81afd069032e` 核对。
对照 v0.269 和 v0.280 的 GSH02、GSH03 及 033–038 最小依赖要求，见
[着色器契约](rendering/shader.md)和[架构分层](architecture.md)。
以下依据是源码、目标声明和 CI 选择函数，未在本轮重新执行设备测试。

### 五个模块的实际依赖

箭头指向被依赖方。表中只列五个目标之间的直接链接和跨目录源码依赖。
统计范围为各模块公共头和实现中的直接包含，不含测试、生成文件和传递包含。

| 模块 | 直接链接的 Granit 目标 | 额外读取的私有文件 |
|---|---|---|
| GPU | 无 | 资源形状、阶段协议、Vulkan 的 SPIR-V 步长辅助 |
| Render Graph | GPU | 与 GPU 共用资源形状检查 |
| Rendering | Render Graph、GPU | GPU 的 `sample_access.h` |
| Standard | Rendering | Rendering 的 `draw_access.h` 和 `vector_checks.h` |
| Shader Tools | 无 | 与 GPU 共用阶段协议、与 Vulkan 共用 SPIR-V 步长辅助 |

[构建入口](../../src/CMakeLists.txt)分别选择宿主工具和运行库。Standard 还有实现文件直接
包含图公共头。目标的传递可见性不能说明私有访问已隔离。五个模块的公共头中未发现
GPU 反向包含工具或渲染层，也未发现工具包含设备头。

### 从源码到 GPU 模块

1. 宿主用 Slang 编译。工具的 `portable_interface` 自持有字符串和字段数组。
   [编码器](../../src/shader_tools/encode.cpp)选用适用的配对布局或物理布局，
   将阶段、目标、反射及代码写入 [GRSH 阶段制品](../../src/formats/shader/codec.h)。
   文件编号独立于 C++ 枚举。基线版的工具阶段按顺序编号，GPU 阶段还用作可见性位掩码。
2. [解码器](../../src/gpu/shader/decode.cpp)读取阶段文件。
   [制品库](../../src/gpu/shader/library.cpp)复制名称和代码，保留不可变反射快照。
   同名不同格式可共存，重复名称与格式组合整批拒绝。此时无需设备，允许检查另一目标。
3. [设备请求](../../src/gpu/core/device.cpp)先比较后端目标，再检查代码结构。
   格式不匹配为 `wrong_shader_target`，结构非法为 `invalid_shader`。
   结构检查无法替代宿主完整验证。当时 Vulkan 和 WebGPU 各自实现 `shader_target()`。
4. Rendering 和 Standard 的 8 个实现文件共有 13 处 `gpu::target_shader_format()`。
   它们传递当前目标，没有自行判断平台。[阴影缓存](../../src/standard/shadow/shadow_cache.cpp)
   还要比较两个库中制品的指针身份，查找时不能临时复制制品。

WGSL 和 SPIR-V 是制品格式。通用 CPU 库需要同时识别两者。原生模块创建、驱动回调和
设备限制适配仍归后端。公开的 `compiled_backend()` 仅描述构建选择，不能代替能力查询。
目前没有足够依据把格式出现次数当作后端泄漏次数。

## 依赖方向与构建

箭头指向被依赖方。下图的 GPU 公共头属于 GPU 本身。

```text
standard → rendering → render_graph → gpu
                └───────────────────→ gpu
                                       ↓
shader_tools ──────────────────────→ gpu/shader/*.h
```

- GSH02 要求编译器独立于设备。共享头不包含设备、导出宏生成头、后端 SDK 或 Slang。
  GPU 不反向依赖编译器，满足 GSH03。宿主仍能在本机一次生成两端制品。
- 编译器只用值和视图时，不引入 GPU 链接项。将来若调用非内联 GPU 函数，按符号依赖
  链接宿主平台的 GPU。优先将这类调用放在同时使用两个库的消费方，避免宿主编译器
  依赖目标平台二进制或加载设备。任何强制运行库依赖都需重新核对独立构建。
- 两个目标引用同一份共享头清单，随各自安装包按相同路径安装。仅安装工具时不查找
  Granit 包。联合安装只写一份共享头。独立前缀混用要核对契约版本，防止包含顺序
  静默选择不兼容定义。无需新增 `granit::shader` 目标。
- 私有 [GRSH 协议](rendering/shader-library.md)继续服务缓存、跨进程与跨平台交付。它与 C++ 内存布局分别演进。
  宿主和设备同进程时可通过公开视图传递已验证载荷，避免为转换类型而序列化。

### 新增目标时的职责分工

- 宿主的[目标表](../../src/shader_tools/targets/target.h)决定 Slang 槽位、输出提取、
  目标验证与载荷编码。编译计划拒绝未知或重复目标。配对检查按格式寻找同源 SPIR-V，
  仅为验证生成的制品不参与交付。CLI 单独维护用户可见的名称、扩展名和工具要求。
- [二进制读写](../../src/formats/shader/binary.h)统一小端字段、长度前缀和摘要校验。
  独立 GRSH 由加载入口验证内部摘要。GRSL 解析器验证目录、分块及其内部 GRSH 摘要，
  随后只将正文交给阶段解码器。归档别名可空，阶段入口名必填。
- GPU 格式实现只依赖 CPU。新设备若复用已有制品格式，可直接复用对应的载荷解码器。
  [绑定分类](../../src/gpu/shader/interface.h)按资源用途映射预算索引，拒绝未知枚举值。

## 公共类型与存储

| GPU 公共契约 | 工具如何使用 | 必须保留的语义 |
|---|---|---|
| 单阶段与绑定可见性 | 共享单阶段类型，单独编码指纹 | 单入口拒绝组合掩码，绑定允许组合 |
| 绑定与成员布局 | 从工具物理布局生成 GPU 描述 | 保留组号、最小范围、步长及配对布局 |
| 反射视图 | 工具持有名称和数组，导出只读视图 | 禁止从临时对象借用，库加载后自持有 |
| 目标载荷 | 产出带目标标识的借用视图 | 保留原生元素计数，后端负责字节换算 |

宿主的 `target_profile::format` 和设备的 `shader_code::format()` 共用 `gpu::shader_format`。
公开格式名称不引入原生 SDK。工具和运行库共用 `gpu::binding_kind`，分别持有物理字段和借用描述。
格式的缓存值为 0、1，GRSH v2 编号为 1、2。Slang 目标槽位只在编译器实现内使用。

工具复用 `gpu::shader_stage`，组合结果为 `gpu::shader_stage_flags`。
[缓存摘要](../../src/shader_tools/input_hash.h)按顶点、片元、计算分别写入 0、1、2，
GRSH v2 编号为 1、2、3，GPU 可见性位为 1、2、4。
Program、Compiler 与 Artifact 的指纹共用缓存编码。
[测试生成器](../../tests/shader_tools/emit.h)按阶段取名，禁止直接将枚举底层值用作数组下标。

### 隔离验证的边界

在 v0.80.0 源码副本中将 `gpu::reflected_constant` 提取到独立反射头。
工具的 `specialization_constant` 保留字符串，左值的 `view() const &` 返回 GPU 描述，
删除 `view() const &&`。Windows Clang 23 Release、离线缓存、关闭运行库、开启工具，
构建并安装成功。独立消费者只查找 GranitShaderTools，确认没有 `granit::gpu` 目标，
执行程序验证名称地址、编号和默认值，编译期拒绝临时对象借用。链接行没有 GPU 库。
此实验仅证明一个共享类型可独立交付。联合安装、完整制品、两端设备尚未由此实验验证。

## 调用侧契约

按使用场景分开两个入口，以下为伪代码。

```cpp
auto code = entry.code_view();                // 编译结果拥有载荷
auto request = device.request_shader_module(code);
auto* shader = library.find(name);            // 当前目标
if (shader) {
  auto pending = device.request_shader_module(shader->code);
}
```

- `shader_code` 是只读目标代码视图，不携带设备身份。标准工作流使用 Slang 编译结果或
  可信的离线程序库。外部工具可通过[原生目标代码入口](../reference/gpu.md#接入原生目标代码)
  提供已验证的目标代码。
- 模块不选择入口或阶段。请求返回前复制或保活代码，之后可释放源对象。
- 库以名称和目标标识去重。仅有异端数据时加载失败。空库、缺名或显式指定异端时
  返回空指针。两种查询命中同一条目时返回同一地址，
  借用至最后一份库快照释放。迁移取成员函数地址的消费者时显式选择重载。
- 工具侧完整验证。GPU 通用层检查封装、长度、摘要、布局和制品格式是否匹配。
  [格式操作表](../../src/gpu/shader/backend.h)由 `shader_format_model<Format>` 特化生成。
  Vulkan 与 WebGPU 各自通过 `target_shader_ops()` 返回固定表，目标格式查询和设备请求
  复用同一份定义。CPU 库按[归档格式](../../src/gpu/shader/backend.cpp)查找同一组操作表。
- 原生视图先验证再复制。归档解码直接写入 [module_source](../../src/gpu/shader/module_source.h)
  持有的 Caors 内存块。SPIR-V 按小端读入对齐的字数组，WGSL 按字节读取并拒绝内嵌空字符。
  移动只转交内存块，已交付视图的地址保持稳定。缓存命中还须比较格式和完整内容。
  设备后端只创建当前目标的原生模块并处理驱动诊断。
  目标不匹配优先返回 `wrong_shader_target`，当前目标结构错误返回 `invalid_shader`。
- [宿主读取器](../reference/shader-tools.md#离线读取阶段)可查询所有目标。运行库只保留当前
  目标的代码和反射。异端阶段检查借用的载荷和临时反射，不构造模块。
  两种纯 CPU 结构检查器可随库编译，不引入另一端原生 SDK。不得等到首次绘制才拒绝
  损坏的异端条目。未知目标、重复项和非法结构继续整批失败。

## 目标文件布局

```text
include/granit/gpu/
  format.h            顶点、索引与纹理格式属性
  shader/
    stage.h           单阶段与可见性
    binding.h         绑定和特化值
    reflection.h      借用的反射描述
    format.h          编译制品格式
    artifact.h        代码借用视图
  shader_library.h    自持有快照、库加载与查询
  device.h            设备和请求入口
include/granit/shader_tools/
  target.h            编译目标配置
  variant.h           变体选择和构建计划
src/
  formats/shader/
    binary.h          小端读写和摘要校验
    codec.h           GRSH 文件协议与稳定编号
    archive.h         GRSL 目录与分块协议
    spirv_storage.h   仅 Vulkan 和宿主反射实现使用
    standard_program.h  标准程序命名规则
  shared/
    resource_shape.h  GPU 与图共用的描述约束
    vector_checks.h   Rendering 与 Standard 的分量检查
  gpu/shader/
    decode.cpp        GRSH 封装与反射解码
    library.cpp       制品库加载与查询
    interface.h       阶段集合与绑定分类
    module_source.cpp 模块快照与缓存比较
    backend.h         格式模型与静态操作表
    backend.cpp       CPU 制品库按格式查表
    formats/
      spirv.h/.cpp    SPIR-V 载荷、结构检查与存储
      wgsl.h/.cpp     WGSL 载荷、结构检查与存储
  gpu/backends/
    vulkan/shader.cpp Vulkan 模块与反射
    webgpu/shader.cpp WebGPU 模块与异步诊断
  shader_tools/
    compiler.cpp       Slang 会话和编译流程
    artifact.cpp       反射、跨目标校验与制品摘要
    encode.cpp         GRSH 通用字段编码
    library.cpp        GRSL 打包与检查
    targets/
      target.h         目标描述和槽位表
      target.cpp       目标查询、验证进程与文件写入
      spirv.cpp        SPIR-V 提取、验证与编码
      wgsl.cpp         WGSL 提取、Tint 回译验证与编码
```

[shader_library.h](../../include/granit/gpu/shader_library.h) 只依赖制品、反射及基础类型。
设备身份和请求模板留在 [device.h](../../include/granit/gpu/device.h)。
改变 DLL 传参布局前另行评审。

### 私有访问的处理

- `shader_code::from_native` 按目标格式约束输入类型，内部统一初始化格式、地址和元素数。
  GPU、宿主工具和测试共用此公共模板，无需友元或后端头。
  [故障测试](../../tests/backends/internal/shader_fault.cpp)保留在仓库内部。
  [外部 slangc 探针](../../tests/shader_tools/slang/inputs.cpp)用原始编译结果组装程序库，
  绘制端从库中查询代码与反射。
- [采样保活](../../src/gpu/sample_access.h)通过友元为纹理视图与采样器保留独立身份。
  取消它可能使已绑定的材质提前失效。限定给 Rendering，验证原所有者释放和设备关闭。
- [绘制访问](../../src/rendering/draw_access.h)负责材质绑定、反射和异步管线准备。
  [列表访问](../../src/rendering/draw_list_access.h)只供前向排序和阴影裁剪操作自有副本。
- [资源约束](../../src/shared/resource_shape.h)和[向量检查](../../src/shared/vector_checks.h)
  只依赖公共类型，不持有设备或场景状态。模块间无需为这两项检查包含对方的实现头。
- [标准程序命名](../../src/formats/shader/standard_program.h)由宿主 CLI 和 Standard 共用，
  只定义标准效果的查询约定，不限制其他程序库的命名。

## 建议实施顺序与验收

1. 先补选择与失败测试。在 [CI 分类器](../../scripts/ci_scope.py) 单独传入路径时，
   `src/spirv_storage.h` 和 `src/resource_shape.h` 在基线提交中都只选到 `unit`。
   前者应覆盖宿主反射及原生 Vulkan，后者覆盖图与两端 GPU。
   保留 `src/shader_codec.h` 的完整矩阵和桌面检查，补单文件与混合差异用例。
2. 扩展[制品库测试](../../tests/unit/gpu/core/shader_codec_test.cpp)，覆盖同名双格式、
   逆序、缺当前目标、重复项、损坏摘要、库副本和指针一致性。迁移 13 处查询，
   回归材质创建、阴影缓存复用与换库失效。保留显式格式的对照测试。
3. 拆公共头、迁移载荷及后端检查，核对安装消费者。独立编译每个头，验证共享和静态运行库重定位、
   父工程、只构建宿主工具、只构建运行库及两者同时启用。用旧 v2 样本读入，
   用宿主新编码分别在 Vulkan 和浏览器 WebGPU 上验证绘制与计算。
4. 复核私有访问及失败路径。把源码检查与真实设备结果分列。涉及改变身份、
   DLL 边界或模块依赖方向的方案另行评审。交付签发仍按[实施计划](../plans/implementation.md)执行。
