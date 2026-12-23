<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Granit contributors -->

# 运行桌面模型查看器

## 从根工程运行

在仓库根目录使用 Windows Clang Debug preset 时，首次配置显式打开示例。
[查看器](main.cpp)通过 `granit::imgui` 使用当前构建的 `granit::standard`，
无需安装 SDK。首次配置可能下载 SDL3、ImGui、cgltf、stb 和宿主 Slang SDK。
请确保 PATH 或 Vulkan SDK 的 Bin 目录中有 `spirv-val`。
默认由[宿主工具](../../docs/guides/build.md#宿主着色器工具)生成 Vulkan 标准库，查看器无需 Tint。

```powershell
cmake --preset windows-clang-debug -DGRANIT_BUILD_EXAMPLES=ON
cmake --build --preset windows-clang-debug
.\build\windows-clang-debug\bin\granit_model_viewer.exe
```

同一构建目录会保留开关。只编译查看器及其依赖时使用
`cmake --build --preset windows-clang-debug --target granit_model_viewer`。
关闭时重新配置并传入 `-DGRANIT_BUILD_EXAMPLES=OFF`。

## 从安装包构建

也可独立配置示例，使用已安装的 Granit standard 组件与
匹配的 Caors SDK。依赖和离线策略见[第三方依赖](../../docs/guides/third-party-dependencies.md#依赖来源)。
在仓库根目录执行，以下为 Ninja 单配置示例。

```sh
cmake -S . -B build/host -G Ninja -DCMAKE_BUILD_TYPE=Release \
  -DGRANIT_BUILD_RUNTIME=OFF -DGRANIT_BUILD_SHADER_TOOLS=ON -DBUILD_TESTING=OFF
cmake --build build/host --target granit_shader_compiler
build/host/bin/granit_shader_compiler standard --target vulkan /path/to/granit/include \
  build/generated/standard.grshlib "$(command -v spirv-val)"
build/host/bin/granit_shader_compiler embed build/generated/standard.grshlib build/generated/standard.h
cmake -S examples/model_viewer -B build/viewer -G Ninja -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_PREFIX_PATH="/path/to/granit;/path/to/caors" \
  "-DGRANIT_STANDARD_SHADER_HEADER=$PWD/build/generated/standard.h"
cmake --build build/viewer
./build/viewer/granit_model_viewer
```

单独取出示例源码时，保留 `examples/model_viewer`、`examples/common` 以及
`cmake/dependencies/` 下的 `caors_build.cmake`、`caors_pin.cmake`、`catalog.cmake` 和
`integrations.cmake` 的相对位置。渲染库由安装包提供。
传入预生成头后无需携带宿主工具、测试源码或回归基准。升级 SDK 后需重新生成。

## 加载模型和控制相机

构建时将 [Suzanne](assets/Suzanne/README.md) 复制到
可执行文件旁的 `assets/Suzanne/`。移动程序时连同运行库和该目录一起复制。
默认模型从可执行文件所在目录加载，启动时的工作目录可以不同。
也可以把可信本地 glTF 或 GLB 路径作为唯一参数。使用活动场景的静态不透明三角网格，
需要位置和法线。读取节点世界变换、基色、金属度和粗糙度因子，并统一取景。
贴图使用 UV0，法线贴图还需切线。支持外部 PNG/JPEG 和 GLB 内嵌图像。
基色和自发光按 sRGB 采样，金属度、粗糙度、遮蔽与法线按线性数据采样。
示例统一使用线性过滤、重复寻址和单级纹理。暂不支持 data URI 图像、纹理变换、
动画、蒙皮和变形。

配置时添加 `-DGRANIT_VIEWER_HELMET=ON` 选择 FlightHelmet。首次配置按
[资产清单](assets/FlightHelmet.manifest.json)下载 Khronos 的 CC0 样例到依赖缓存，
校验每个文件后连同许可证部署。可用 `-DGRANIT_VIEWER_HELMET_DIR=/path/to/FlightHelmet`
指定含 `LICENSE.md` 与 `glTF/` 的本地目录。离线配置不会补下载。
加载器、示例模型和调试面板不进入 SDK。

在面板外按住左键或右键拖动，相机围绕目标水平旋转和俯仰。中键拖动平移目标，
滚轮改变相机距离。按 F 保留当前朝向重新取景，并将该视角保存为 Home 复位点。
面板可调整方向光照度、曝光补偿、水平角、俯仰角和距离。
按 Esc 或关闭窗口退出。宿主在等待设备时继续处理事件，退出时放弃待处理帧并排空设备。

[宿主推进器](application.h)私有使用 `caors::async`。一次 `tick()` 调用一次
`instance.poll()`，再从执行器取至多一项工作。设备、交换链、几何上传和回读等待完成通知，
材质、Forward 和图执行等分步操作在后续轮次重试。单次恢复的 CPU 工作量仍由调用方控制，
模型解析和环境烘焙仍同步执行。退出时先取消任务并持续推进，任务排空后请求关闭实例，
待实例排空再关闭执行器并向宿主报告结果。桌面窗口和 ImGui 上下文在此期间保持有效。

示例使用 Forward PBR、方向光阴影、合成环境光与天空，在显示编码前合成 ImGui。
在 SDL3 的 Windows 和 Wayland 驱动上，交互模式通过交换链直接呈现。
图完成异步准备后才取得本帧图像，最后一个通道按窗口格式执行 sRGB 编码。
其他未适配的桌面驱动沿用 SDL3 回读显示。

## 查看器回归

根工程同时启用 `BUILD_TESTING` 和 `GRANIT_BUILD_EXAMPLES` 时构建
[granit_viewer_tests](tests/main.cpp)。下列选项只适用于测试程序。
交互示例只接受可选的模型路径。

`--progress` 用真实设备检查跨轮次恢复，并注入异常验证宿主在实例排空后才收到错误。
`--cancel` 在设备请求发起后注入关闭事件，验证主动退出路径。

`--present-smoke` 打开 768×512 和 512×384 两个窗口，使用同一设备与场景快照、
不同相机和独立阴影缓存。左窗暂停时右窗呈现，恢复左窗并再呈现一次，排空左侧
Surface 并销毁左窗后再向右窗呈现。错误尺寸、已取消图像和重复提交由[图库测试](../../tests/unit/gpu/mock/graph.inc)独立验证。
Windows 打开 `GRANIT_GPU_TEST_LIVE` 后可用 `ctest --preset windows-clang-debug -R viewer`
运行。Linux 在可用的 Wayland 桌面下同时配置 `-DGRANIT_GPU_TEST_LIVE=ON` 和
`-DGRANIT_VIEWER_TEST_WAYLAND=ON`，再运行
`ctest --preset linux-clang-debug -R '^viewer[.]present$' --no-tests=error -V`。
该用例强制 SDL3 选择 Wayland，需要真正取得并呈现两张窗口表面的图像。
[无桌面的复验方式](../../docs/guides/ci.md#桌面安装消费者)使用 Weston。该测试不捕获桌面像素。

`--check` 检查默认资产。`--smoke` 保留隐藏窗口的离屏回读路径，
在内存中比较各帧，依次验证俯仰、水平旋转、平移、
缩放和复位后的模型区域像素。启用头盔后，`--helmet` 另验六个部件、共享纹理与颜色。
有 Python 3 时，`viewer.embedded` 从 Suzanne 构造 GLB 并验证损坏图像和缺少 UV 的输入。

## CPU 分析

默认 `CAORS_PROFILING_BACKEND=NONE`，无需 Tracy。使用独立原生构建目录启用采集。
以下示例从源码构建 Caors。若已指定安装包，则要使用本身启用了 Tracy 的 Caors SDK。

```powershell
cmake --preset windows-clang-release -B build/profile -DGRANIT_BUILD_EXAMPLES=ON `
  -DCAORS_PROFILING_BACKEND=TRACY -DCAORS_PROFILING_LEVEL=DETAILED -DTRACY_STATIC=OFF
cmake --build build/profile --target granit_model_viewer
.\build\profile\bin\granit_model_viewer.exe
```

用匹配版本的 Tracy 连接本机。查看器私有链接 `caors::profiling`，用 `viewer.render`
记录 CPU 渲染区间，呈现或窗口像素更新成功后标记帧边界。区间包含协程挂起和宿主推进时间，
不能据此推断 GPU 执行时间。普通 GPU 消费者不继承分析宏。
宿主、DLL 和插件须共用一个 Tracy Client，发布调试包时一并部署对应的动态库。
Web 只支持 NONE。切换后端或升级 Caors 后重新构建宿主和插件。
