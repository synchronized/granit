<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Granit contributors -->

# 上传一个整数并读回

完成[设备启动](device.md)后，打开 [gpu_minimal.cpp](../../examples/headless/gpu_minimal.cpp)。
按[无窗口示例说明](../../examples/headless/README.md)构建并运行 `granit_gpu_minimal`。
接下来只改这个程序，目标是让 GPU 返回你写入的值。

## 1. 确定要传输的字节

找到 `number`。它是一个值为 42 的 `std::uint32_t`，占 4 字节。
`d.request_buffer` 的第一个参数中用 `sizeof(number)` 指定容量，另有两种用途。

- 上传时缓冲区接收字节，需要 `copy_dst`。
- 下载时同一个缓冲区提供字节，需要 `copy_src`。

`co_await std::move(request)` 移交请求。等待期间由[宿主推进器](../../examples/common/application.h)
推进实例和执行器，恢复后用 `completed` 检查结果并取出缓冲区。
局部变量 `buffer` 持有资源，录制时用 `buffer.ref()` 借出身份。

## 2. 沿同一个编码器跟踪数据

找到 `upload_buffer` 和 `read_buffer`。前者用 `std::as_bytes` 取得整数的字节表示，
从偏移 0 写入。后者从同一偏移读回相同长度。两条命令按顺序录制，只需一次提交。

跟进 [host.h](../../examples/headless/host.h) 的 `print_readback`。先检查队列接纳并等待提交完成，
再单独取回 `download`。提交成功仍可能遇到回读失败。
若程序报告提交失败，先按[提交回执](../reference/gpu.md#提交回执)检查拒绝原因。

## 3. 改变结果

在小端桌面环境，原程序应打印 `read 4 bytes, first byte 42`。
把 `number = 42` 改为 `number = 7`，重新构建并运行同一目标。首字节应变为 7，
长度仍为 4。程序只打印首字节，所以要用小于 256 的值做这次练习。

还原练习改动。下一步用[渲染图](render-graph.md)声明写入和回读之间的依赖。
