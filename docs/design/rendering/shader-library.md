<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Granit contributors -->

# Shader Library 归档与交付

**v0.81.0 开发分支。** 新版 `.grshlib` 使用 GRSL v1，可容纳 GRSH v2 和 v3 阶段制品。
使用入口见[宿主制品交接](../../reference/shader-tools.md)。

依据为[着色器契约](shader.md) GSH19–31、38–40，联合设计 v0.280 的 LAF02–06、
LAF10–19、APC31、IBC41，以及 Gneiss 的 Shader 与材质设计第 5 节。旧版依据为
`archive/legacy` 的 ADR-006 和 `legacy/src/asset_formats/shader/shader_library.cpp`。
旧库采用 `GRNSHLB` 加终止字节、schema 2。新版使用独立标识，拒绝旧库，升级时需重新构建。

## 从调用方看交付边界

[standard 命令](../../guides/build.md#着色器编译命令)按[程序清单](../../../src/standard/shader_programs.h)
将 18 组标准程序写入指定的 `.grshlib` 文件。
`mesh` 同时供 `forward` 和 `unlit` 使用。共享阶段只存一份，目录保留程序配对关系。
同一入口在不同变体下可以对应不同的代码或反射。

| 使用方 | 输入与产出 |
|---|---|
| 独立应用 | 工具输出一个 `standard.grshlib`。应用读取字节，加载 CPU 快照，按名称查标准阶段 |
| 内置资源 | `embed` 将同一文件逐字节嵌入，调用同一加载入口。无需再次编译 Slang |
| 外部 Cooker | 按已冻结的需求提交已编译 Program，取得目录和去重载荷，可分别放入外部容器 |
| 设备 | 只接收所选代码和实际入口，模块缓存随设备管理。创建库、检查与查询不需要设备 |

Granit 不读取资产路径、不分配资产 GUID、不扫描场景、不维护 CAS、包依赖或发布事务。
标准程序表属于标准效果的构建输入。通用归档器不认识 `mesh`、材质用途或渲染技术。

## 逻辑目录

1. 每条记录由库内 Shader 键、Program 键、规范变体、编译期入口实参、目标配置共同定位。
   Shader 键由调用方提供，不以源码路径或设备句柄代替。Program 只在所属 Shader 内有意义。
   变体使用[已有投影](../../../include/granit/shader_tools/variant.h)，按 Feature GUID 排序。
   入口泛型实参按阶段和形参顺序记录类型与值，防止相同变体下不同编译结果互相覆盖。
   管线创建时才提供的特化值、固定状态与设备代不进入此键。
2. 每条记录只保存已联合验证的阶段组合和每阶段的载荷引用。允许计算、顶点加片元、
   已确认的纯顶点路径。以实际输出入口名核对 GRSH。不能把两个有效的孤立阶段任意拼接。
   目标裁剪按完整记录进行。未请求的验证辅助目标不随包交付。
3. 保留可选的阶段别名表供现有 `find(name)` 使用。别名与格式必须唯一指向同一份完整
   阶段制品。多个 Program 可引用同一制品。冲突报错，不能以输入顺序覆盖或自动选首项。
   业务变体走精确查询，查询缺失时返回空程序，不回退到其他变体或格式。
4. 载荷复用 [encode_stage](../../../include/granit/shader_tools/artifact.h) 的完整 GRSH 阶段。
   无矩阵时仍写 v2。含矩阵时写 v3，每个字段的 count 后追加三个小端 u32，
   分别表示维度、主向量字节步长、主序（0 无、1 行、2 列）。非矩阵字段三项全零。
   v2 读取器会拒绝 v3，交付矩阵前须升级运行库。
   先按摘要分组，再比较字节。代码相同但布局、特化声明或反射不同的制品分别保留。
   不将编译器输出中的配对布局替换为另一端的物理反射。

库内 Shader 键由宿主在归档时指定。编译器将已验证计划中的实参复制到对应目标与入口，
归档器按阶段读取 [entry_artifact::arguments()](../../../include/granit/shader_tools/artifact.h)。
不能从摘要推断实参，也不能让调用方用另一份任意请求重新标注编译结果。
完整阶段制品的摘要相同只允许共享存储，仍须保留每个逻辑键的独立记录。

## 一个目录，两种存储

文件使用小端整数，不写入 C++ 对象布局。详见[共享解析器](../../../src/formats/shader/archive.h)
和[独立样本](../../../tests/unit/gpu/core/shader_codec_test.cpp)。

1. 32 字节头为 `GRSL`、版本 1（u32）、文件总长、目录起点 32 和目录长度（均为 u64）。
2. 目录为 `GRSD`、版本 1、程序记录数、载荷数（均为 u32），随后为每份 GRSH 的长度（u64）
   和完整字节的 SHA-256、程序记录表、目录自身 SHA-256（不含自身末尾的 32 字节）。
3. 程序记录依次写 Shader 名、Program 名、格式、选择字节、阶段数及各阶段引用。
   每项引用依次写阶段、载荷序号、别名和实际入口。格式、阶段、序号、计数及字节串前缀均用 u32。
   文本为 UTF-8，拒绝内嵌 NUL，每项最多 4096 字节。目录最多 64 MiB、65536 条记录。
4. 选择字节最多 65536 字节。无 Feature 和泛型实参时为空，否则先写 Feature 数和
   各 GUID 的 16 字节及 u32 值，再按阶段写阶段号、参数个数和有序的类型标签及值。
   标签 1 至 4 分别为类型、i32、u32、布尔，每项标签和值各占 4 字节。
5. 目录后按序写每份载荷的绝对偏移（u64），随后紧密排列 GRSH，禁止重叠、间隙和尾随数据。

- 逻辑目录只引用库内载荷序号。按规范键、阶段和载荷摘要稳定排序，摘要冲突再比较字节。
  相同输入乱序构建必须得到相同文件。重复键冲突、空库和悬空引用均拒绝。
- 分块输入按同一序号提供解压后的字节视图。外层自行映射 chunk 和范围。
  不要求每阶段一个 chunk，也不要求重建连续文件。首版只接收完整候选，不提供流式缺页回调。
- 构建指纹用于缓存。逻辑内容摘要覆盖规范目录及载荷摘要，不含偏移、填充和外层压缩。
  物理文件摘要另算。反射兼容性逐项检查，不能从代码摘要或整库摘要推断。
  外层 Artifact 的逻辑身份和物理摘要由宿主管理。
- 先校验版本、总长、表计数和范围，再分配。拒绝溢出、越界、重叠、未知标志、非法排序、
  重复冲突、尾随数据和摘要不符。校验全部载荷，包括非当前目标。目录键和 GRSH 中的
  格式、阶段、实际入口必须一致。摘要只检测损坏，输入仍须来自可信编译链。

## 公共调用

下列调用展示责任和借用期。工具与 GPU 共享无设备依赖的目录值类型。
工具独立构建仍不链接 GPU 运行库。

```cpp
// 宿主。records 引用编译成功的结果及其逻辑关联。
auto archive = shader_tools::build_library(records, targets);
if (archive.failed()) return report(archive.error());
auto file = shader_tools::encode_library(archive.value());
if (file.failed()) return report(file.error());

// 运行时。独立文件和分块输入二选一。
auto library = gpu::shader_library::load_archive(file.value());
std::vector<std::span<const std::byte>> views;
auto split = gpu::shader_library::load_parts(archive.value().view(views));
if (library.failed()) return report(library.error());
if (split.failed()) return report(split.error());
auto* standard = library.value().find("mesh");
auto selected = library.value().find_program(exact_key);
```

- 工具返回自持有目录与载荷。调用方提供视图数组，数组与归档须保持有效至加载返回。`inspect` 使用相同协议校验器，
  输出程序键、阶段、入口、别名和载荷摘要。跨目标反射用
  [宿主读取器](../../reference/shader-tools.md#离线读取阶段)查询。GPU 加载时要求存在当前目标，
  校验整库后只发布当前目标的程序、别名、代码与反射。
- GPU 的借用输入仅需活到加载返回。默认快照独立持有不可变数据，可在内部复用
  `caors::shared_byte_buffer`。首版不承诺零拷贝。`find_program` 通过共享控制块保留库快照。
  程序副本共享同一条目录记录，避免库反向持有自身。阶段指针仍借用至最后一份快照释放。
  不强制把整个归档保活到模块退休。保留[现有单阶段加载](../../../include/granit/gpu/shader_library.h)。
- 首次发布和热更新均先构建完整候选。宿主用实际交付目录核对冻结需求，
  再检查依赖、输入修订和发布资格。构建时缺失目标由工具诊断，查询失败由调用方结合请求键报告。
  任一必要条目损坏或缺失，旧快照仍可用。已录制命令按既有设备保活规则完成。
  详见[批次与发布边界](shader-tools-api.md)。

## 验收反例

| 输入 | 必须观察到的结果 |
|---|---|
| 同一顶点配两个片元，反转构建顺序 | 两条配对、三份唯一阶段载荷，单文件字节一致 |
| 同名程序属于不同 Shader，或入口实参不同 | 可精确区分，歧义别名拒绝 |
| 仅打包 WGSL，开发缓存另有 SPIR-V | WGSL 可用，SPIR-V 请求明确缺失 |
| 分块重新排列后正确映射，或错误替换一块 | 前者逻辑摘要与查询一致，后者整批失败 |
| 重新计算外层摘要后篡改内部引用、阶段或范围 | 结构检查拒绝，不能仅靠外层摘要通过 |
| 释放输入、复制库、热更新候选失败 | 原快照与在途使用保持有效，释放后无悬空借用 |
| 文件和嵌入分别用于 Vulkan 与浏览器 WebGPU | 同一目标取得相同反射并验证真实绘制或计算读回 |
