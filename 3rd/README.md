<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Granit contributors -->

# 第三方依赖

本目录保存 `legacy/` 工程使用的第三方源码。新工程使用
[CaorsBuild 源码缓存](../docs/guides/third-party-dependencies.md#依赖来源)。
除 Granit 自己的 CMake 包装外，不直接修改上游源码。

| 依赖 | 版本 | 来源 | 许可证 | 用途 |
| --- | --- | --- | --- | --- |
| Vulkan-Headers | 1.4.350 | <https://github.com/KhronosGroup/Vulkan-Headers/tree/v1.4.350> | Apache-2.0 | 内部 Vulkan 声明 |
| Volk | 1.4.350 | <https://github.com/zeux/volk/releases/tag/1.4.350> | MIT | Vulkan 函数加载 |
| Vulkan Memory Allocator | 3.3.0 | <https://github.com/GPUOpen-LibrariesAndSDKs/VulkanMemoryAllocator/releases/tag/v3.3.0> | MIT | 内部 GPU 内存分配 |
| SPIRV-Reflect | Vulkan SDK 1.4.350.0 | <https://github.com/KhronosGroup/SPIRV-Reflect/tree/vulkan-sdk-1.4.350.0> | Apache-2.0 | 离线 Shader 反射工具 |
| SPIRV-Headers | Vulkan SDK 1.4.350.0 | <https://github.com/KhronosGroup/SPIRV-Headers/tree/vulkan-sdk-1.4.350.0> | MIT | SPIRV-Reflect 所需语法声明 |

Vulkan-Headers 和 Volk 必须使用匹配的 Vulkan registry 版本成对升级。Granit 当前编译使用
1.4.350 头文件，但运行时最低目标仍为 Vulkan 1.3。

Catch2 和 Unity 的锁定源码不再提交到 `3rd/`，由 `vendor/cache` 统一下载、校验和缓存；
两者仅在启用测试时构建，不会成为 Granit 库或安装包的依赖。

Vulkan Memory Allocator 仅编译进 Granit 内部，由 Volk 提供函数指针，不进入公共头文件或安装
导出。

SPIRV-Reflect 和 SPIRV-Headers 只在启用 `GRANIT_BUILD_TOOLS` 时构建，不链接进核心 Granit 库。
两者与 Vulkan-Headers 使用同一 1.4.350 registry 系列。
