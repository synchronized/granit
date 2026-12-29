<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Granit contributors -->

# 从设备请求到安全退出

本教程用无窗口设备走通异步启动和关闭。按[构建指南](../guides/build.md)准备 SDK，
给应用链接 `granit::gpu`。先运行[无窗口示例](../../examples/headless/README.md)的 `granit_gpu_minimal`，
确认能读回 4 字节。[命令行宿主](../../examples/headless/host.h)通过协程等待设备。
下面直接使用 GPU 接口，将等待过程拆成事件循环步骤。

## 1. 在宿主保存实例和请求

头文件和命名空间别名放在文件开头。其余片段放入同一个返回 `int` 的入口函数。先取得实例，再发起请求。设备在结果交付后才可使用。

```cpp
#include <granit/gpu/device.h>
#include <optional>
#include <utility>

namespace gpu = granit::gpu;
```

```cpp
auto created = gpu::create_instance();
if (created.failed())
  return 1;
auto root = std::move(created).value();
auto pending = root.request_device();
std::optional<gpu::device> device;
bool stopping = false;
```

## 2. 每轮事件推进一次

在同一宿主线程调用下面的函数。等待期间继续处理窗口事件。返回 `true` 表示可以结束循环。
浏览器应从后续事件或动画帧调用它，不能在一次回调中循环等待。

```cpp
auto tick = [&](bool quit) {
  if (quit && !stopping) {
    stopping = true;
    root.request_close();
  }
  root.poll();
  if (!stopping && !device) {
    if (auto ready = pending.try_take()) {
      if (ready->ok()) {
        device.emplace(std::move(*ready).value());
      } else {
        // 应用可在此记录 ready->error()。
        stopping = true;
        root.request_close();
      }
    }
  }
  return stopping && root.close_status().drained();
};
```

## 3. 验证两条退出路径

- 正常启动时先传 `false`，等 `device` 有值后读取 `device->memory_usage()`，
  下一轮传 `true`。记录最终 `root.close_status().error()`。
- 提前退出时第一次调用就传 `true`。即使没有取得设备，也要继续推进到排空。
  退出后才能释放宿主事件源。

下一步[上传一个整数并读回](buffer.md)。接入实际事件循环时，按[异步推进指南](../guides/async.md)
处理在途工作和失败结果。另见[设备接口](../../include/granit/gpu/device.h)与[架构和寿命](../concepts/architecture.md)。
