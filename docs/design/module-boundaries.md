<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Granit contributors -->

# 模块边界与着色器制品

**v0.81.0 候选方案，待评审。** 建议由 GPU 提供按当前目标查找制品的入口。
宿主工具与运行库共享阶段文件协议，各自持有自己的内存对象。保留低层显式格式入口。
本页限定 Granit，未调整公开包、运行库依赖或制品版本。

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
   将阶段、目标、反射及代码写入 [GRSH v2](../../src/shader_codec.h)。
   文件编号独立于两端枚举。例如工具阶段按顺序编号，GPU 阶段还用作可见性位掩码。
2. [解码器](../../src/gpu/pipeline/decode.cpp)读取阶段文件。
   [制品库](../../src/gpu/pipeline/shader_library.cpp)复制名称和代码，保留不可变反射快照。
   同名不同格式可共存，重复名称与格式组合整批拒绝。此时无需设备，允许检查另一目标。
3. [设备请求](../../src/gpu/core/device.cpp)先比较后端目标，再检查代码结构。
   格式不匹配为 `wrong_shader_target`，结构非法为 `invalid_shader`。
   结构检查无法替代宿主完整验证。Vulkan 和 WebGPU 各自实现 `shader_target()`。
4. Rendering 和 Standard 的 8 个实现文件共有 13 处 `gpu::target_shader_format()`。
   它们传递当前目标，没有自行判断平台。[阴影缓存](../../src/standard/shadow/shadow_cache.cpp)
   还要比较两个库中制品的指针身份，查找时不能临时复制制品。

WGSL 和 SPIR-V 是制品格式。通用 CPU 库需要同时识别两者。原生模块创建、驱动回调和
设备限制适配仍归后端。公开的 `compiled_backend()` 仅描述构建选择，不能代替能力查询。
目前没有足够依据把格式出现次数当作后端泄漏次数。

## 推荐的依赖方向

```text
standard → rendering → render_graph → gpu
                └───────────────────→ gpu

shader_tools → GRSH v2 私有协议 ← gpu/pipeline
shader_tools → SPIR-V 反射辅助 ← gpu/backends/vulkan
```

下两行表示编译期共用私有头。运行时只传递制品数据。宿主可以在未构建目标运行库时生成
两种制品。GPU 可以在没有 Slang 和工具包时直接创建模块。保持两个安装包独立。

| 方案 | 收益 | 代价与判断 |
|---|---|---|
| 工具链接完整 GPU | 直接使用库对象 | 宿主仅构建工具也要生成运行库，排除 |
| 另设公共契约目标 | 可直接共享纯值类型 | 需处理双包安装、版本与导出，仍需转换持有与借用对象 |
| 共享私有协议，GPU 提供运行时视图 | 兼容独立安装和跨平台产物 | 需要双向对照测试，当前推荐 |

如果出现直接在同一进程传递、无需编码的真实调用方，再评估公共契约目标。届时先明确
数据寿命、错误归属和安装方式。仅合并名字相似的类型会丢失工具侧字段信息或引入悬空借用。

## 调用侧草案

在 `gpu::shader_library` 增加以下重载。原有双参数查询用于检查指定格式或诊断缺包。

```cpp
[[nodiscard]] const shader_artifact* find(std::string_view name) const noexcept;
```

建议在头内委托给 `find(name, target_shader_format())`，沿用当前构建单后端约束。
不增加导出符号，不缓存设备或修改库。在独立消费者中检查取成员函数地址的用法，
原先直接写 `&shader_library::find` 的代码需要显式选择重载。

- 普通调用使用 `auto* item = library.find(name);`。空库、缺名或只有另一目标均返回空指针。
  不回退到首个同名条目，不改变上层错误映射。
- 两种查询命中同一条目时返回同一地址。结果借用至最后一份库快照释放。并发只读保持有效。
- 保留 `shader_code::validated_spirv`、`shader_code::wgsl` 和 `request_shader_module`。
  直接传入代码仍只借用至请求返回。不要把低层管线入口改成必须先加载库。
- 不以空 WGSL 表达所有请求的默认状态。先核对 `resource_params` 布局和
  `module_source::view()` 的有效输入，再决定是否单独调整占位表示。禁止借整理改变 ABI。

## 目标文件布局

仅列本轮涉及的职责。保持 `granit::gpu` 目标和现有公共入口。

```text
include/granit/gpu/
  shader_code.h       shader_format、shader_code，独立于设备和后端头
  shader_interface.h  shader_stage、binding_kind、shader_binding、pipeline_constant
  shader_library.h    反射快照、制品、加载与查询
  device.h            设备和请求入口，继续包含前两个叶子头
src/
  shader_codec.h      两端共用的私有文件协议
  spirv_storage.h     仅 Vulkan 和宿主反射实现使用
  resource_shape.h    GPU 与图共用的描述约束
  gpu/pipeline/       制品解码、结构校验、代码持有、库查询
  gpu/backends/       当前目标选择和原生模块操作
  shader_tools/       源码、编译、物理反射、配对校验和编码
```

当前 [device.h](../../include/granit/gpu/device.h) 有 1719 行。
[shader_library.h](../../include/granit/gpu/shader_library.h) 直接包含它。
优先拆出可独立编译的值类型和相关运算符，显式包含导出宏、Caors 及标准库所需头。
先查依赖传递包含的消费者。设备身份、请求模板和资源寿命保留原位。新头加入安装
`FILE_SET`，不公开私有协议、Slang 或 SPIRV-Reflect。

### 私有访问的处理

- [采样保活](../../src/gpu/sample_access.h)通过友元为纹理视图与采样器保留独立身份。
  取消它可能使已绑定的材质提前失效。限定给 Rendering，验证原所有者释放和设备关闭。
- [绘制访问](../../src/rendering/draw_access.h)被 Standard 的 7 个实现文件包含，
  可重排列表副本和准备管线。限制可变访问到副本，不将友元扩成公共 API。
  `vector_checks.h` 被 6 个 Standard 文件包含，属于纯检查，单独登记允许的使用方。
- 共享头保留唯一实现。按实际包含关系检查新增跨目录访问，禁止上层引入原生后端私有头。
  只改相对路径或建立宽泛的公共包含目录无法解决访问权限问题。

## 建议实施顺序与验收

1. 先补选择与失败测试。在 [CI 分类器](../../scripts/ci_scope.py) 单独传入路径时，
   `src/spirv_storage.h` 和 `src/resource_shape.h` 目前都只选到 `unit`。
   前者应覆盖宿主反射及原生 Vulkan，后者覆盖图与两端 GPU。
   保留 `src/shader_codec.h` 的完整矩阵和桌面检查，补单文件与混合差异用例。
2. 扩展[制品库测试](../../tests/unit/gpu/core/shader_codec_test.cpp)，覆盖同名双格式、
   逆序、缺当前目标、重复项、损坏摘要、库副本和指针一致性。迁移 13 处查询，
   回归材质创建、阴影缓存复用与换库失效。保留显式格式的对照测试。
3. 拆公共头并核对安装消费者。独立编译每个头，验证共享和静态运行库重定位、
   父工程、只构建宿主工具、只构建运行库及两者同时启用。用旧 v2 样本读入，
   用宿主新编码分别在 Vulkan 和浏览器 WebGPU 上验证绘制与计算。
4. 复核私有访问及失败路径。把源码检查与真实设备结果分列。涉及改变身份、
   DLL 边界或模块依赖方向的方案另行评审。交付签发仍按[实施计划](../plans/implementation.md)执行。
