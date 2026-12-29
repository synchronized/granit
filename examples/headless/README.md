<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Granit contributors -->

# 从无窗口上传到标准前向渲染

三个桌面运行库示例均无需窗口、SDL3、ImGui 或外部模型。选择最接近目标的程序开始。
[命令行宿主](host.h)与查看器共用[协程推进器](../common/application.h)和
[错误检查](../common/check.h)。三个程序都私有链接 `caors::async`。独立复制时保留相邻的
`common` 目录。

每轮 `tick()` 推进实例，再从手动执行器取至多一项工作。任务结束后，宿主继续推进至实例
排空，再报告结果。命令行程序在两轮之间让出线程，浏览器须将控制权交还事件循环。

| 示例及链接目标 | 运行结果 | 重点 |
|---|---|---|
| [gpu_minimal](gpu_minimal.cpp) · `granit::gpu` | 读回 4 字节，小端设备首字节 42 | 同一编码器中先上传后回读 |
| [graph_minimal](graph_minimal.cpp) · `granit::render_graph` | 读回 4 字节零值 | 清零产生新版本，回读自动保留副作用 |
| [forward_rendering](forward_rendering.cpp) · `granit::standard` | 读回 128×128 RGBA8，共 65536 字节 | 创建三角形、批量编辑材质、发布场景并追加回读 Pass |

## 从根工程运行

按[桌面构建条件](../model_viewer/README.md#从根工程运行)准备着色器工具。Windows 示例命令如下。

```powershell
cmake --preset windows-clang-debug -DGRANIT_BUILD_EXAMPLES=ON
cmake --build --preset windows-clang-debug --target granit_gpu_minimal granit_graph_minimal granit_forward_rendering
./build/windows-clang-debug/bin/granit_gpu_minimal.exe
./build/windows-clang-debug/bin/granit_graph_minimal.exe
./build/windows-clang-debug/bin/granit_forward_rendering.exe
```

## 从安装包构建

仅需前两个程序时省略 `GRANIT_STANDARD_SHADER_HEADER`。前向程序需要 standard 组件和
[配套宿主工具生成的标准头](../../docs/guides/build.md#宿主着色器工具)，运行时无需加载编译器。
将路径替换为本机 SDK 前缀及生成文件路径，Windows 共享构建运行前将安装包 bin
目录加入当前进程的 PATH，保持 Caors 与 Granit 版本、配置和链接类型匹配。

```sh
cmake -S examples/headless -B build/headless -G Ninja -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_PREFIX_PATH=/path/to/sdk -DGRANIT_STANDARD_SHADER_HEADER=/path/to/standard.h \
  -DBUILD_TESTING=ON -DGRANIT_GPU_TEST_LIVE=ON
cmake --build build/headless
ctest --test-dir build/headless --no-tests=error --output-on-failure
```

需要支持 Vulkan 的设备。未提供标准头时应通过两个测试，提供后应通过三个。
测试核对进程退出状态和表中的回读长度，两个缓冲区示例还核对首字节。
若没有注册测试，检查以上两个开关并重新配置。接入自己的事件循环时参考
[异步推进与关闭](../../docs/guides/async.md)。
