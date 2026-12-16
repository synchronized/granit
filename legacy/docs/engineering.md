<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Granit contributors -->

# 发行线工程约束

仅用于维护 `legacy/` 中的 SDK。目录描述以仓库根为基准。

## 现行核心架构约束

### 公共接口分层

- `.h` 文件提供 C API 和动态库 ABI，必须能由 C11 编译器独立包含。
- `.hpp` 文件提供 C++20 包装，内部调用 C API，面向普通 C++ 用户提供强类型、移动语义和 RAII。
- `legacy/include/granit/core` 保存基础句柄、结果码和版本；`legacy/include/granit/math` 保存跨 ABI 数学值类型；
  `legacy/include/granit/renderer` 保存 GPU 与渲染接口。
- `legacy/include/granit/granit.h` 和 `granit.hpp` 只作为聚合入口，不继续堆放功能头文件。
- C++ 包装层保持轻量，不建立与 C API 平行的第二套运行时状态。
- C API 使用 `granit_` 前缀，宏使用 `GRANIT_` 前缀；C++ API 位于 `granit` 命名空间。
- 普通用户入口不得要求包含或直接调用 Vulkan API。

### Vulkan 封装边界

- `include/` 中不得包含 Vulkan SDK 头文件。
- 公共 API 不得声明、接收或返回 `Vk*` 类型及 Vulkan 枚举、标志或句柄。
- Vulkan 相关声明和实现只能位于各自的 `src/` 内部目录。
- 公共目标不得将 Vulkan include 目录、编译定义或链接依赖传播给使用者。
- 如需原生 Vulkan 互操作，必须作为独立且明确标记的不稳定高级接口设计，不能污染基础 API。

### ABI 与所有权

- C ABI 只使用定宽整数、显式布局的 C 结构体、函数指针和整数句柄。
- ABI 中不得出现 STL 类型、C++ 对象、模板、异常、虚函数或平台宽度不固定的裸 `long`。
- 不跨动态库边界由一侧分配、另一侧直接释放内存；需要跨边界时提供成对函数或显式分配器接口。
- 错误通过结果码返回，不允许异常穿过 C ABI。
- 字符串和数组使用“指针 + 长度”，并在文档中明确所有权和有效期。
- 可扩展描述结构应包含 `struct_size`。当前 0.x 快速开发期只维护最新版 API，可以直接调整结构
  布局并同步初始化宏、包装、测试和文档；不要为尚未稳定的旧布局保留兼容分支。
- 回调必须说明调用线程、可重入性、用户数据所有权和有效期。

### 资源句柄

- renderer、buffer、texture、shader、pipeline、swapchain 和 fence 等资源使用 64 位整数句柄。
- 零值统一表示无效句柄；句柄值不得直接暴露指针、Vulkan 句柄或可持久化身份。
- 句柄表至少校验槽位 generation、资源类型和所属 renderer/device。
- 销毁资源后必须使旧句柄失效，防止槽位复用导致悬空句柄访问新资源。
- 颜色、范围、尺寸、viewport 和创建描述等值数据使用普通结构体，不应无条件转换成句柄。
- 新增资源 API 时必须明确创建、销毁、所有权、线程安全和父资源失效行为。
