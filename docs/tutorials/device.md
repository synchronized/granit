<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Granit contributors -->

# 从设备请求到安全退出

本教程用无窗口设备走通异步启动和关闭。按[构建指南](../guides/build.md)准备 SDK，
给应用链接 `granit::gpu`。完整的宿主循环见[独立消费者](../../tests/backends/common/lifecycle.cpp)。

## 1. 在宿主保存实例和请求

以下片段放在同一作用域。先取得实例，再发起请求。设备在结果交付后才可使用。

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

接入资源和提交时还需处理命令归还、在途工作和失败结果。见[设备接口](../design/gpu/device-api.md)
与[架构和寿命](../concepts/architecture.md)。
