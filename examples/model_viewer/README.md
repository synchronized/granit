<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Granit contributors -->

# 运行模型查看器

## 从根工程运行

在仓库根目录使用 Windows Clang Debug preset 时，首次配置显式打开示例。
[查看器](main.cpp)通过 `granit::imgui` 使用当前构建的 `granit::standard`，
无需安装 SDK。首次配置可能下载 SDL3、ImGui、cgltf、stb、宿主 Slang SDK 和 FlightHelmet。
请确保 PATH 或 Vulkan SDK 的 Bin 目录中有 `spirv-val`。
默认由[宿主工具](../../docs/guides/build.md#宿主着色器工具)生成 Vulkan 标准库，桌面查看器无需 Tint。

```powershell
cmake --preset windows-clang-debug -DGRANIT_BUILD_EXAMPLES=ON
cmake --build --preset windows-clang-debug
.\build\windows-clang-debug\bin\granit_model_viewer.exe
```

桌面和 Web 新构建默认展示 FlightHelmet。同一构建目录会保留旧开关。
若仍显示 Suzanne，重新配置时加 `-DGRANIT_VIEWER_HELMET=ON`，再构建查看器。
使用轻量样例可显式传入 `-DGRANIT_VIEWER_HELMET=OFF`，无需下载头盔。

只编译查看器及其依赖时使用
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
build/host/bin/granit_shader_compiler standard --features forward-renderer,base-color,pbr,post,canvas \
  --target vulkan /path/to/granit/include \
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
自动构建按上面的功能列表生成当前平台的单目标库。
传入预生成头时，可提供相同[功能组合](../../docs/guides/build.md#按功能裁剪标准着色器)或全量库。
传入预生成头后无需携带宿主工具、测试源码或回归基准。升级 SDK 后需重新生成。

## 浏览器 WebGPU

### 从根工程构建

先在当前终端加载 Emscripten SDK 环境，确认 `EMSDK` 指向 SDK 根目录。
例如在 PowerShell 中运行 `. <SDK目录>\emsdk_env.ps1`。准备好 Ninja、宿主 C/C++ 编译器和
`spirv-val` 后，在仓库根目录执行以下命令。

```sh
cmake --preset emscripten-debug -DGRANIT_BUILD_EXAMPLES=ON
cmake --build --preset emscripten-debug
python -m http.server 8080 --bind 127.0.0.1 --directory build/emscripten-debug/examples/model_viewer
```

构建系统在 `build/emscripten-debug/viewer-host/` 单独构建 Release 版宿主编译器，
使用宿主 Tint 生成 WebGPU 单目标库并嵌入示例。默认优先查找可用的 Tint，缺失时使用锁定缓存。
首次联网构建后可用 `-DCAORS_BUILD_OFFLINE=ON` 复用缓存。可用
`GRANIT_HOST_C_COMPILER` 和 `GRANIT_HOST_CXX_COMPILER` 指定宿主编译器，
用 `GRANIT_TINT_EXECUTABLE` 指定 Tint。已备好 WebGPU 头文件时，指定
`-DGRANIT_STANDARD_SHADER_HEADER=/path/to/standard.h` 可跳过宿主工具和着色器生成。

### 从安装包构建

使用 Emscripten 版 Granit 和 Caors 静态安装包。先在本机编译宿主工具，按[安装包示例](#从安装包构建)生成头，
把 `--target vulkan` 改为 `--target webgpu`，在 `spirv-val` 后追加 Tint 可执行文件路径。
已含两个目标的标准归档也可直接嵌入。使用已激活的 Emscripten 环境执行以下命令。

```sh
emcmake cmake -S examples/model_viewer -B build/web-viewer -G Ninja \
  -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH=/path/to/web-sdk \
  "-DGRANIT_STANDARD_SHADER_HEADER=$PWD/build/generated/standard.h" \
  -DGRANIT_VIEWER_HELMET=ON
cmake --build build/web-viewer --target granit_model_viewer
python -m http.server 8080 --bind 127.0.0.1 --directory build/web-viewer
```

### 运行与部署

在支持 WebGPU 的浏览器打开 `http://127.0.0.1:8080/`。部署时一起提供 `index.html`
和同目录的 `granit_model_viewer.js`、`.wasm` 以及宿主引用的
`viewer_decoder.<SHA256>.js`。保留同目录的 `assets/` 及其子目录，模型和贴图相对页面按需加载。
Caors 为解码模块生成带摘要的独立 Worker。部署时保留构建生成的完整文件名并与页面同步更新。
页面须允许从同源加载 Worker，无需共享内存。启动及单次计算超时分别为 30 秒。
浏览器启动 SDL 无需等待资源包。[平台适配](platform.h)负责启动参数、加载提示与回调节奏。
加载期间通过 SDL 请求 250 Hz 回调，
实际间隔由浏览器调度。首张完整画面呈现时直接切换到浏览器刷新节奏，
避免下一轮仍由加载定时器驱动。`requestAnimationFrame` 安排一次即时回调，
让同一轮刷新中的输入有机会在采集相机状态前送达。退出排空和在途帧恢复时直接推进。
首次就绪后尚无移动时，查看器在刷新回调后等待输入，设置 6 毫秒兜底定时器。
旋转时按最近两次 SDL 移动的间隔决定是否等待。只有一次移动或间隔不足 25 毫秒时，
距上次移动超过 8 毫秒且不足 25 毫秒才等待。间隔为 25–50 毫秒时，按该间隔估计
下次移动时间，仅在距上次移动至少 25 毫秒且预计未来 6 毫秒内有移动时等待。
间隔更长时直接推进。SDL 事件入队即可唤醒，
由主循环正常分发事件。实际恢复时间受浏览器调度影响。无法注册事件监听时照常推进。
同一帧内用 Emscripten 即时回调推进异步步骤，每次都返回浏览器处理事件。
有[设备唤醒提示](../../docs/guides/async.md#可选的宿主唤醒)待返回且连续八轮未收到提示时，
暂时让出主循环。首个提示恢复推进，另设 8 毫秒定时器兜底，实际延迟由浏览器调度。
连续推进达到 32 毫秒仍未呈现时，等待下次刷新再继续。关闭排空时不等待提示。
按 Esc 在页面存活期间执行有序退出，
直接关闭标签页无法保证后续回调。

## 加载模型和控制相机

构建时将默认启用的头盔和轻量样例 [Suzanne](assets/Suzanne/README.md) 部署到
可执行文件旁的 `assets/`。移动程序时连同运行库和该目录一起复制。

设备和呈现通道就绪后，先显示深色背景与 ImGui 面板，再显示天空。按整个模型取景后，
每帧加入一个部件，使用材质常量、白色贴图与平坦法线。自发光贴图就绪前暂时关闭该槽。
随后优先补齐各部件的基色，再加载金属粗糙度、法线、遮蔽和自发光。同一图像只解码一次，
按颜色、线性数据和法线分别上传。一张图影响的所有材质在同一场景快照里生效。
进度条按已完成部件与图像计数，
不估计剩余时间。没有贴图的模型在最后一个部件就绪时完成。

[解码任务](decode_job.h)每次只处理一张图。前一张仍在等待提交或解码时拒绝覆盖。
[后台服务](decode_backend.h)通过 [Caors 计算模块](viewer_decoder.h) 在桌面使用单线程池，
在浏览器使用独立 Worker。环境烘焙、模型依赖扫描、网格提取和贴图解码顺序复用同一服务。
HDR 解码、等距柱状图采样和默认天空生成均在后台完成，宿主校验并加载烘焙制品。
GPU 上传、材质发布与呈现留在设备线程。
[示例读取器](../common/io/reader.h)异步读取可选 HDR、模型、外部缓冲与贴图，每个文件最多 512 MiB。
等待读取时继续绘制已有画面。必要文件读取失败或外部缓冲短于声明长度时终止加载。
[模型加载器](loader.cpp)先让后台解析一次模型描述，取得依赖清单及结果容量上限。
读齐外部缓冲后，后台再次解析描述、校验访问器并生成几何与材质数据。
[任务传输](transfer.h)只适用于同次构建的宿主和计算模块，图像按局部编号共享。
依赖清单最多 1 MiB，模型与对齐后的缓冲合计最多 768 MiB，网格结果预算最多 512 MiB。
预算按节点实例、访问器和图像估算。实际可处理的模型大小还受可用内存限制。
各部件共享网格计算结果，宿主直接借用顶点、索引和 UV1 字节，最后一个部件完成上传和
发布后释放结果。输入拼接、Web 跨线程传输、内嵌图像还原和几何上传快照仍有复制开销，
宿主还需遍历顶点计算包围球，大模型可能造成帧间停顿。
桌面使用单独的 I/O 线程，退出时在分块读取之间检查取消。浏览器使用同源 Fetch，
单次读取超时 30 秒，退出时中止请求。内嵌图片直接使用模型中的字节。
贴图解码操作只接收字节与 mip 标记。Web 主线程按图片尺寸和所需 mip 链预留接收区。
解码每边最多 8192 像素，压缩输入最多 512 MiB。查看器借用解码结果，
由[新纹理上传请求](../../docs/reference/gpu.md#新纹理上传)分批提交整条 mip 链。
单级可超过 16 MiB，仍受设备尺寸、目标分配、宿主和浏览器内存限制。
单图读取或解码失败时，查看器保留上一帧的有效材质与缺省输入，
报告跳过的图像序号，在面板显示跳过数量，继续加载其余图像。进度包含已跳过的图像。
同一张图的所有用途及级别上传完成后才更新材质。设备故障、后台服务和协议错误仍会终止会话。
宿主持有读取器和后台服务。渲染任务退出后，宿主在每轮回调推进服务和设备，直到两者都排空才报告退出或异常。
桌面已投递的计算可能继续运行到完成，窗口仍能处理退出事件。Web 关闭服务时终止 Worker。
等待单张图片时会继续绘制已有内容，因此通过轮询领取结果。
加载期间可以操作相机，模型首次出现时会重新取景。

查看器通过 `SDL_GetBasePath()` 定位默认模型。桌面使用可执行文件所在目录，
浏览器将资源路径解析到页面所在目录。加载进度由宿主写到桌面窗口标题或浏览器页面。
有贴图时，浏览器在队列处理完毕后输出一次 `mip-us`，统计成功解码的 mip 生成耗时。
桌面保留 `granit_model_viewer [模型] [环境图]` 位置参数。使用可信本地 glTF 或 GLB，
环境图为 2:1 等距柱状 Radiance HDR。也可用命名选项单独替换环境图并沿用默认模型。

```sh
granit_model_viewer --help
granit_model_viewer --model scene.glb --environment studio.hdr --width 1280 --height 720 --exposure 0.45
```

窗口默认 768 × 512，宽高接受 1 到 16384 的整数，实际可用尺寸受设备与窗口系统限制。
曝光补偿默认为 0.45 EV，范围为 −3 到 3。帮助在创建窗口前退出并返回 0，错误返回 1。
分发桌面程序时请携带[解析器许可](../../docs/guides/third-party-dependencies.md)。
Web 构建用 `-DGRANIT_VIEWER_HDR=/path/to/sky.hdr` 将环境图复制为页面同目录的 `sky.hdr`，部署时一并提供。
缺省使用程序生成的天空。使用活动场景的静态三角网格，
需要位置和法线。读取节点世界变换、基色、金属度和粗糙度因子，并统一取景。
读取 `alphaMode`（OPAQUE、MASK、BLEND）、`doubleSided` 和遮罩的 `alphaCutoff`（0–1）。
从预览开始使用同一透明模式和面向。基色图就绪前使用白色，遮罩孔洞可能在贴图加载后才出现。
透明排序按绘制包中心进行，相交面和网格内部不逐三角形排序。

贴图网格需 UV0。各槽读取 `texCoord` 和 `KHR_texture_transform`，扩展中的坐标集优先。
只在实际选择 UV1 时上传第二条坐标流。法线贴图要求切线，仅支持 UV0 正缩放与平移。
缺少所需坐标、使用更高坐标集或法线变换不受支持时，查看器会报告错误。
仅含基色贴图时使用一对纹理与采样器，无需切线或额外缺省贴图。
其他贴图组合按是否有法线贴图选择 PBR 布局。支持外部 PNG/JPEG 和 GLB 内嵌图像。
基色和自发光按 sRGB 采样，金属度、粗糙度、遮蔽与法线按线性数据采样。
每个贴图槽独立读取 glTF 的缩小、放大过滤和 S、T 寻址方式。同图可共享视图并使用不同
采样器。未指定过滤时采用基础级线性缩放，缺省寻址为重复。仅采样基础级时使用
[最近级过滤与 LOD 上限 0.25](../../docs/reference/gpu.md#限制采样级别)。
指定 mip 过滤时，后台为对应用途生成到 1×1 的完整链。奇数尺寸按面积加权，
颜色转到线性空间求平均，透明度与数据通道直接平均，法线归一化后编码，相消时使用正 Z。
同用途的基础级采样器可复用完整视图。没有槽需要 mip 时只上传基础级。
暂不支持 data URI 图像、动画、蒙皮和变形。

启用 FlightHelmet 时，首次配置按
[资产清单](assets/FlightHelmet.manifest.json)下载 Khronos 的 CC0 样例到依赖缓存，
校验每个文件后连同许可证部署。可用 `-DGRANIT_VIEWER_HELMET_DIR=/path/to/FlightHelmet`
指定含 `LICENSE.md` 与 `glTF/` 的本地目录。离线配置不会补下载。
加载器、示例模型和调试面板不进入 SDK。

在面板外按住左键或右键拖动，相机围绕目标水平旋转和俯仰。中键拖动平移目标，
滚轮改变相机距离。按 F 保留当前朝向重新取景，并将该视角保存为 Home 复位点。
面板首行显示三角形数量和 FPS。首次采样显示 `-- FPS`，之后每隔至少半秒按成功输出的
帧数和实际经过时间更新一次，无需开启性能采样。异步轮询和呈现重试不计入帧数。
面板可调整方向光照度、曝光补偿、水平角、俯仰角和距离。
按 Esc 或关闭窗口退出。宿主在等待设备时继续处理事件，退出时放弃待处理帧并排空设备。

[交互入口](main.cpp)在桌面和浏览器共用 SDL3 回调。`SDL_AppInit` 创建会话并保存模型和
环境图路径，`SDL_AppEvent` 接收输入，`SDL_AppIterate` 每次推进一轮。退出事件只请求
取消，继续迭代到排空后才由 `SDL_AppQuit` 释放会话和 ImGui。桌面请求 1000 Hz 的推进上限，
一次推进可能只完成部分异步工作。原生测试宿主保留独立的事件泵以便注入输入。

[宿主推进器](../common/application.h)与无窗口示例共用，示例私有链接 `caors::async`。一次 `tick()` 调用一次
`instance.poll()`，再从执行器取至多一项工作。设备、交换链、几何上传和回读等待完成通知，
ImGui 图层和 Forward 场景可在同一轮分别推进，图层先就绪时转为等待场景通知。
完整加载后保留最近一帧的绘制定义，直到下一帧完成实例化。设备按已有规则复用匹配的
管线及着色器模块。上一帧的材质、几何、阴影和图层资源也会多保留这一段时间。
每个视图各持有一个图执行对象，按[计划切换规则](../../docs/design/rendering/render-graph.md)
复用退休的临时分配和全屏绑定，每帧重新获取交换链图像。退出时先取消任务并持续推进，任务排空后请求关闭实例，
待实例排空再关闭执行器并向宿主报告结果。桌面窗口和 ImGui 上下文在此期间保持有效。

示例使用 Forward PBR、方向光阴影、合成环境光与天空，在显示编码前合成 ImGui。
在 SDL3 的 Windows 和 Wayland 驱动上，交互模式通过交换链直接呈现。
图完成异步准备后才取得本帧图像，最后一个通道按窗口格式执行 sRGB 编码。
其他未适配的桌面驱动沿用 SDL3 回读显示。

## 查看器回归

桌面根工程同时启用 `BUILD_TESTING` 和 `GRANIT_BUILD_EXAMPLES` 时构建
[granit_viewer_tests](tests/main.cpp)。下列选项只适用于测试程序。
`--check-io` 检查读取上限、失败恢复、独占结果、重叠请求和关闭排空。
`--base-only` 单独验证仅基色贴图的绘制路径。
Web 根工程启用测试并自动构建宿主工具时，用
`ctest --preset emscripten-debug -R viewer.web_shaders --no-tests=error` 检查归档目标。
浏览器回归使用已构建的 FlightHelmet 页面，在仓库根目录执行
`node examples/model_viewer/tests/browser.mjs build/emscripten-debug/examples/model_viewer /path/to/chrome`。
从安装包构建时将页面目录换为 `build/web-viewer`。
脚本使用独立的 Chrome 临时目录和本机 HTTP 服务，验证首次迭代前、设备初始化、
HDR、模型、缓冲及贴图读取、后台计算和上传时取消。完整加载后分别延迟首次队列通知和
场景、天空和阴影实例流合并上传的通知，验证请求退出后仍会等通知交付再结束。
HDR 场景将烘焙、依赖扫描和网格任务分别推迟到下一次 GPU 提交，验证等待期间仍能绘制。
另验证第二张图缺失或损坏后其余图像仍完成加载，以及部分贴图就绪时的颜色、完整呈现后的滚轮缩放与退出排空。
默认场景在查看器的刷新回调之后、同一轮刷新结束前注入滚轮事件，
检查下一次画布提交时模型区域的像素已变化，并检查缩放时没有重新创建 Shader Module 或渲染管线。
这个检查不测量显示器实际出光时间。
材质场景只修改浏览器内存中的头盔，验证透明镜片、遮罩软管、UV1 及混合管线。
像素只在浏览器内存中比较。颜色阈值适用于默认光照和中性 HDR 测试环境。

Chrome 默认无头运行。加 `--windowed` 可在普通窗口运行，也可和一种采样模式组合。
请保持页面可见，交互采样期间切入后台会报错。比较性能时使用相同的窗口模式和 Release 构建。

加 `--input-profile` 可在完整加载后测量 24 次滚轮缩放。每次间隔五帧，在刷新回调中交替
注入放大和缩小事件，要求下一次画布提交的模型区域发生变化。输出 `samples`、`p50Ms` 和
`p95Ms`，单位为毫秒，从派发事件前计到提交返回。像素读回用于核对变化，会影响运行节奏。
该测量不含物理输入设备和显示器延迟，不与关闭读回的连续缩放直接比较。

连续旋转测试在面板外按住左键，每次移动 4 像素，每 30 步折返，共 120 步。
采样时请勿操作画布。以下模式任选一种加在浏览器回归命令末尾。

- `--drag-check` 在上一次提交通过像素检查后安排下一步，要求每一步都改变模型区域。
  和 `--input-profile` 一样，`phases` 包含事件派发、最后一次离屏提交相对输入的时间、
  同步读回耗时和输入间隔，缺失值为 `null`。
- `--drag-profile` 在就绪后的每次刷新回调派发移动，启用 CPU 采样，不读回像素。
  `--drag-late` 用 4 ms 定时器延后派发，检查错过当前帧相机采样的影响。
  `--drag-spaced` 同样延后 4 ms，每两次刷新派发一次，检查稀疏输入的等待。
  三者都从实际派发计时。`drag` 给出到画布提交的首次、最大、P50 和 P95 延迟（毫秒），
  `toCamera` 和 `toSubmit` 分别统计相机采纳前后的耗时。`merged` 记录同帧合并的额外移动数。
  `first` 和 `worst` 分别列出首次和最慢一次移动的编号、两段耗时及 `staleSubmits`，
  后者只计移动派发后、相应视角提交前仍使用旧视角的画布提交。
  每次移动按各自的派发时间计算，共用同一相机快照的移动也共用提交时间。
  `nextRefresh` 统计输入到对应提交后首次刷新回调的耗时，仅计有后续回调的样本。
  这项指标用于检查是否赶上下一次刷新，无法确定实际显示时间。
  统计假设每次合成移动对应一个 SDL 旋转事件，编号异常或末次移动未提交时测试失败。
  画布提交之后的 GPU 执行、合成和显示时间不计入延迟。

要定位启动延迟，在同一命令末尾加 `--timing`。该模式只加载一次，关闭像素读回，
在完整呈现后请求退出并等待排空。计时从页面引入查看器脚本前开始，单位为毫秒。

- `marks` 记录适配器和设备的请求及完成、首次队列提交、开始加载模型和贴图、完整画面就绪。
  `firstCanvasSubmit` 是首次取得画布纹理后的队列提交时间，不代表实际显示时间。
  `mipWorkMs` 是后台生成各图 mip 的累计毫秒数，含输出分配与基础级复制，不含解码和上传。
  异步请求可能与其他工作重叠。
- `gaps` 记录间隔超过 50 ms 的相邻浏览器动画回调，`tasks` 记录浏览器报告的主线程长任务。
  两者均为起点和持续时间的数对。动画回调有间隔时，还需结合长任务和阶段时间定位原因。

将 `--timing` 换成 `--interaction` 可在加载完成后连续滚轮缩放约 5 秒。
`marks.interactionMs` 为实际采样时长，`marks.canvasSubmits` 记录相对就绪时间的画布提交时刻，
用于比较出帧间隔。`marks.creations` 为采样期间 WebGPU 创建接口的调用次数，包含每帧
重新取得的画布视图。提交时间无法代表屏幕显示时间或输入延迟。
`marks.events` 的每项依次记录相对就绪时间（毫秒）、事件和可选的等待编号。
`refresh` 是缩放回调，`canvas` 和 `offscreen` 分别表示画布和非画布提交。
用编号配对 `wait` 和 `done` 或 `failed`，可观察已有队列通知的延迟。
该时间包含排队和浏览器调度，多个等待可以重叠，不能相加作为 GPU 执行耗时。

输出的 `interaction` 只统计相邻两次画布提交之间的完整区间。`frames` 为区间数，
`p50Ms` 和 `p95Ms` 为提交间隔的第 50 和第 95 百分位（毫秒）。
`offscreenCounts` 按每个区间内的非画布提交次数统计频数，例如 `{"3":20,"4":80}`
表示 20 个区间有 3 次非画布提交，80 个区间有 4 次。非画布提交也可能包含其他离屏工作。

在有缓冲创建和画布提交通知的完整区间中，`interaction.pipeline.samples` 是样本数，
`firstBufferP50Ms` 是从上次画布提交到本次首次创建缓冲的中位间隔。
`overlapping` 统计此时上一帧的画布通知尚未返回的样本数。`peakPending` 为整个采样期间
同时等待的队列通知峰值，包含上传。通知未返回不代表 GPU 仍在执行，首次创建缓冲也只代表
可观察的准备步骤，无法据此确定 CPU 开始工作或实际显示的时间。

要区分主线程工作和异步推进间隔，在浏览器回归命令末尾加 `--cpu-profile`。
该模式沿用五秒缩放，按完整加载后的相邻两次呈现统计。桌面查看器也接受该参数。
`cpu.total` 和 `cpu.phases` 分别给出整帧和各阶段的中位数及第 95 百分位（毫秒）。
`active` 是 SDL 迭代回调内经过的时间，`gap` 是离开回调到下一轮进入的间隔，
`elapsed` 为两者逐帧相加。它们是单调时钟测得的墙钟时间，包含调度影响。
回调外可能发生事件处理、浏览器刷新及 GPU 工作，不能将所有间隔归因于 GPU。
`cpu.ticksPerFrame` 为每帧平均迭代回调次数。`cpu.ticksP95` 和 `cpu.ticksMax`
分别记录每帧迭代次数的第 95 百分位和峰值。调整推进节奏时结合回调内耗时一起比较。
`cpu.idlePerFrame` 统计每帧未执行渲染任务且未进入退出流程的平均回调次数，
旧采样缺少该计数时返回 `null`。这些回调可能用于安排下一帧或推进设备，不能据此判断 GPU 是否空闲。
Web 的 `marks.wakeups` 记录从完整画面到退出的暂停次数 `waits` 和定时器恢复次数
`timeouts`，二者之差为由设备提示恢复的次数。

| 阶段 | 计时范围 |
|---|---|
| between | 上次呈现后到开始准备界面，含刷新等待和窗口状态检查 |
| ui | 界面、输入状态、相机和可见对象准备 |
| forward | Forward 与界面图层交错准备，含异步上传和设备推进 |
| graph | 发布图层、实例化管线、建图和编译 |
| resources | 切换执行计划、申请或复用资源并推进到可提交 |
| present | 获取图像、提交及呈现，回读路径包含下载 |

`marks.cpuFrames` 保存原始记录。每条与桌面输出的 `cpu-frame` 一致，首项为迭代次数，
随后按上表顺序逐对记录回调内外的纳秒数。短阶段可能低于时钟分辨率。
采样和输出有额外开销，用 `--interaction` 单独复核帧率。

要测量渲染通道，在浏览器回归命令末尾加 `--gpu-profile`。该模式使用同样的五秒缩放，
要求构建启用 `GRANIT_ENABLE_GPU_PROFILING` 且设备支持渲染时间戳。桌面查看器也可传入
`--gpu-profile`，逐行输出 `gpu-pass`、本次采集的提交序号、耗时纳秒和通道名。
不支持时查看器报告 `gpu-profile unavailable` 并继续运行，浏览器采集脚本会报错。

浏览器结果 `marks.passes` 保留原始样本。`gpu.passes` 按提交累加同名绘制，再统计出现次数、
中位数和第 95 百分位（毫秒）。`opaque` 包含天空和前向着色，`canvas.*` 包含界面。
`gpu.total` 汇总每次提交中测得的渲染通道，不含上传、排队、通道间空档和呈现。
零耗时有效，出现负值时剔除该次提交并计入 `gpu.invalid`。脚本只统计采样期间已返回的结果，
不会为最后几帧阻塞等待。时间戳解析和回读会增加开销，测帧率时使用 `--interaction`。

比较时使用相同的 Release 配置、浏览器和资源，轮换执行多次。计时模式不能代替上述画面回归。

`--progress` 用真实设备检查跨轮次恢复，并注入异常验证宿主在实例排空后才收到错误。
`--cancel` 在设备请求发起后注入关闭事件，验证主动退出路径。
`--fallback` 混绘纯色与带贴图的网格，检查单图失败时的材质绑定、场景序号和像素，
并确认后续贴图仍能发布。

`--present-smoke` 打开 768×512 和 512×384 两个窗口，使用同一设备与场景快照、
不同相机和独立阴影缓存。左窗暂停时右窗呈现，恢复左窗并再呈现一次，排空左侧
Surface 并销毁左窗后再向右窗呈现。错误尺寸、已取消图像和重复提交由[图库测试](../../tests/unit/gpu/mock/graph.inc)独立验证。
Windows 打开 `GRANIT_GPU_TEST_LIVE` 后可用 `ctest --preset windows-clang-debug -R viewer`
运行。Linux 在可用的 Wayland 桌面下同时配置 `-DGRANIT_GPU_TEST_LIVE=ON` 和
`-DGRANIT_VIEWER_TEST_WAYLAND=ON`，再运行
`ctest --preset linux-clang-debug -R '^viewer[.]present$' --no-tests=error -V`。
该用例强制 SDL3 选择 Wayland，需要真正取得并呈现两张窗口表面的图像。
[无桌面的复验方式](../../docs/guides/ci.md#桌面安装消费者)使用 Weston。该测试不捕获桌面像素。

`--check` 固定检查 Suzanne。`--smoke` 保留隐藏窗口的离屏回读路径，
在内存中检查深色首帧、天空、缺省材质预览，再验证俯仰、水平旋转、平移、
缩放和复位后的模型区域像素。启用头盔后，`--helmet` 另验六个部件、共享纹理与颜色。
`--cancel-decode` 在提交首张贴图解码后请求退出并检查排空。
有 Python 3 时，`viewer.embedded` 从 Suzanne 构造 GLB，检查独立 UV1、坐标变换、
错误输入诊断、HDR 亮度与上下方向。启用设备测试后，`viewer.material` 还会验证
遮罩与混合的预览、贴图替换和颜色读回。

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
