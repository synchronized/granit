<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Granit contributors -->

# 运行跨后端模型查看器

## 新架构桌面示例

在仓库根目录使用 Windows Clang Debug preset 时，首次配置显式打开示例。
[查看器](../../examples/model_viewer/main.cpp)直接链接当前构建的 `granit::standard`，
无需安装 SDK。首次配置可能下载 SDL3、ImGui 和 cgltf。

```powershell
cmake --preset windows-clang-debug -DGRANIT_BUILD_EXAMPLES=ON
cmake --build --preset windows-clang-debug
.\build\windows-clang-debug\bin\granit_model_viewer.exe
```

同一构建目录会保留开关。只编译查看器及其依赖时使用
`cmake --build --preset windows-clang-debug --target granit_model_viewer`。
关闭时重新配置并传入 `-DGRANIT_BUILD_EXAMPLES=OFF`。

也可独立配置示例，使用已安装的 GranitGPU standard 组件与
匹配的 Caors SDK。依赖和离线策略见[第三方依赖](third-party-dependencies.md#新架构)。
在仓库根目录执行，以下为 Ninja 单配置示例。

```sh
cmake -S examples/model_viewer -B build/viewer -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH="/path/to/granit;/path/to/caors" -DGRANIT_GPU_TEST_LIVE=ON
cmake --build build/viewer
ctest --test-dir build/viewer --output-on-failure
./build/viewer/granit_model_viewer
```

默认加载 [Suzanne](../../legacy/examples/assets/tutorials/02_pbr_assets/README.md)。
也可以把可信本地 glTF 或 GLB 路径作为唯一参数。使用活动场景的静态不透明三角网格，
需要位置和法线。读取节点世界变换、基色、金属度和粗糙度因子，并统一取景。
当前网格着色器未采样材质贴图，面板会提示省略纹理。暂不支持动画、蒙皮和变形。
加载器、示例模型和调试面板不进入 SDK。

在面板外按住左键或右键拖动，相机围绕目标水平旋转和俯仰。中键拖动平移目标，
滚轮改变相机距离。按 F 保留当前朝向重新取景，并将该视角保存为 Home 复位点。
面板可调整方向光照度、曝光补偿、水平角、俯仰角和距离。
按 Esc 或关闭窗口退出。宿主在等待设备时继续处理事件，退出时放弃待处理帧并排空设备。
示例使用 Forward PBR、方向光阴影、合成环境光与天空，在显示编码前合成 ImGui。
在 SDL3 的 Windows 和 Wayland 驱动上，交互模式通过交换链直接呈现。
图完成异步准备后才取得本帧图像，最后一个通道按窗口格式执行 sRGB 编码。
其他未适配的桌面驱动沿用 SDL3 回读显示。

`--present-smoke` 打开 768×512 和 512×384 两个窗口，使用同一设备与场景快照、
不同相机和独立阴影缓存。左窗暂停时右窗呈现，恢复左窗并再呈现一次，排空左侧
Surface 并销毁左窗后再向右窗呈现。测试还拒绝错误尺寸、已取消图像和重复提交。
Windows 打开 `GRANIT_GPU_TEST_LIVE` 后可用 `ctest --preset windows-clang-debug -R viewer`
运行。该测试检查提交和呈现结果，不捕获桌面像素。

`--check` 检查默认资产。`--smoke` 保留隐藏窗口的离屏回读路径，
在工作目录写入 `viewer.png` 和 `viewer-pitch.png`，依次验证俯仰、水平旋转、平移、
缩放和复位后的模型区域像素。

## legacy 跨后端查看器

本指南说明如何使用同一套 CPU Scene、GPU Scene 和 Render Pipeline，在桌面 Vulkan 与浏览器
Emscripten WebGPU 上显示 glTF 2.0 模型。两个目标叠加同一套 ImGui 调试面板；该示例及其 glTF 加载器
不属于 Granit 安装 SDK。本指南只负责模型资产、桌面运行、性能和固定画面验收；Emscripten
工具链、浏览器服务和通用浏览器测试见[浏览器 WebGPU 指南](webgpu-browser-example.md)。

## 运行时边界

桌面与浏览器入口使用同一个 `model_viewer_app` 状态机。它在 `application_host` 提供的 Window、
Input、循环和 Asset System 上依次推进 Renderer、Surface/Swapchain、资产读取、CPU Scene 准备、
GPU 上传、Pipeline 准备、运行帧和释放。`viewer_document` 保存 CPU Scene、相机、选择和查看设置，
`model_load_operation` 保存加载生命周期；`viewer_renderer` 独占 GPU 与呈现资源，
`render_dispatcher` 统一帧与不可丢弃控制任务的执行语义。`frame_builder` 负责输入消费、Viewer
Document 更新、面板构造、Canvas 捕获和帧包生成：

- Desktop 入口只设置 SDL3/Vulkan、文件位置和专用线程策略；threaded Executor 为共用
  Render Dispatcher 提供专用线程、异步上传和帧完成回执；普通帧允许替换，控制任务有序执行。
- Web 入口只设置 Emscripten/WebGPU、URL 和主线程策略；inline Executor 调用同一个 Render Dispatcher，
  Fetch 和资源上传在明确边界通过 Asyncify 让出事件循环。
  正式 `pipeline_warmup` 只预热场景材质；临时 Shader、Compute 和资源生命周期探针仅编入浏览器
  测试目标。

两条路径共享完整生命周期、Surface 恢复和任务语义。平台差异只作为入口描述传入；线程策略由
Executor 实现，文件与 Fetch 差异由 Asset System Source 处理，主循环差异由 Window 组件处理。
这些类型属于 Sample 私有实现，不会进入 Granit 安装 SDK。

## 构建桌面查看器

桌面目标通过 `granit::window` 的 SDL3 Backend 管理窗口和输入，并使用 ImGui Draw Data
Integration。顶层源码构建启用 Examples 时会准备锁定的 SDL3 与 ImGui 依赖；无需启用
`IntegrationSDL3`：

```powershell
cmake -S legacy -B build/model-viewer -G Ninja `
  -DCMAKE_BUILD_TYPE=Release `
  -DGRANIT_BUILD_EXAMPLES=ON `
  -DGRANIT_ENABLE_WINDOW_SDL3=ON `
  -DGRANIT_DEPENDENCY_POLICY=auto
cmake --build build/model-viewer --target granit_sample_model_viewer
```

## 获取验收模型

仓库不提交完整 FlightHelmet。以下命令按 manifest 下载锁定版本并逐文件校验 SHA-256：

```powershell
cmake `
  -DGRANIT_SOURCE_DIR="$PWD" `
  -DGRANIT_FLIGHT_HELMET_OUTPUT_DIR="$PWD/build/assets/FlightHelmet" `
  -P cmake/assets/fetch_flight_helmet.cmake
```

环境光源也采用独立清单下载，不进入默认 Git 工作树：

```powershell
cmake `
  -DGRANIT_SOURCE_DIR="$PWD" `
  -DGRANIT_MODEL_VIEWER_ENVIRONMENT_OUTPUT_DIR="$PWD/build/assets/StudioSmall03" `
  -P cmake/assets/fetch_model_viewer_environment.cmake
```

该命令获取 Poly Haven 以 CC0-1.0 发布的 `Studio Small 03` 1K HDR，并同时校验文件大小和
SHA-256。来源和固定校验值见
[`studio_small_03.manifest.json`](../../legacy/assets/generated/installed/environments/studio_small_03.manifest.json)。
当前文件是后续
离线预处理的输入，不是 model-viewer 可直接加载的运行时环境包。

使用 glTF IBL Sampler 生成未压缩 RGBA16F 输入后，通过仓库工具打包：

```powershell
<ibl-sampler> -inputPath studio_small_03_1k.hdr -outCubeMap diffuse.ktx2 `
  -distribution Lambertian -sampleCount 1024 -cubeMapResolution 32 `
  -targetFormat R16G16B16A16_SFLOAT
<ibl-sampler> -inputPath studio_small_03_1k.hdr -outCubeMap specular.ktx2 `
  -outLUT brdf_lut.png -distribution GGX -sampleCount 1024 -cubeMapResolution 128 `
  -mipLevelCount 8 -targetFormat R16G16B16A16_SFLOAT
<asset-pipeline> extract-rgba16f diffuse.ktx2 irradiance.rgba16f.bin
<asset-pipeline> extract-rgba16f-mips specular.ktx2 prefiltered
<asset-pipeline> convert-rgba16f brdf_lut.png brdf_lut.rgba16f.bin
build/windows-clang-debug/bin/granit_asset_tool.exe environment build `
  --irradiance irradiance.rgba16f.bin --irradiance-resolution 32 `
  --prefiltered 128=prefiltered/128.bin --prefiltered 64=prefiltered/64.bin `
  --prefiltered 32=prefiltered/32.bin --prefiltered 16=prefiltered/16.bin `
  --prefiltered 8=prefiltered/8.bin --prefiltered 4=prefiltered/4.bin `
  --prefiltered 2=prefiltered/2.bin --prefiltered 1=prefiltered/1.bin `
  --brdf-lut brdf_lut.rgba16f.bin --brdf-width 256 --brdf-height 256 `
  --output StudioSmall03.grenv `
  --intensity 0.12 --exposure -0.5
```

上游资产管线负责从 KTX2/PNG 提取紧密 RGBA16F 字节；Granit Environment Builder 只验证六面
Cube 布局、完整 mip 链和 LUT 尺寸并确定性编码。`--intensity` 和 `--exposure` 写入该环境推荐的
初始光照参数；查看器加载后采用这些值，用户仍可在 Lighting 面板继续调整。AssetTools 是可选
安装组件，不会成为应用运行时依赖。
仓库已提交同一参数生成的 `legacy/assets/generated/installed/environments/studio_small_03.grenv`；其大小、SHA-256、采样参数和
glTF IBL Sampler 修订号记录在 manifest 中。

查看器省略 `--environment` 时会创建一个低分辨率内置摄影棚环境，保证离线首次运行时金属与暗部
仍然可读；传入 GRENV v3 则使用预处理的高质量环境及其推荐光照参数进行跨后端图像验收。
查看器默认使用方向光作为主光，并以低强度环境光补充暗部和金属反射；两者均可在 Lighting 面板调整。

桌面查看器会在后台读取和解析 glTF、解码纹理，并在主线程持续显示阶段进度和处理窗口事件。
GPU 资源创建仍由拥有 Renderer 的线程执行，但纹理和几何数据会通过异步 Upload Batch 分批提交，
不会等待每个批次的 GPU 完成；在 Geometry、Texture、Sampler、Mesh 和 Material 资源边界刷新进度
与处理窗口事件。`--no-ui` 模式不绘制进度界面，但采用相同的异步提交路径。

资产来自 Khronos glTF Sample Assets，模型使用 CC0-1.0。锁定版本和第三方通知见
[`FlightHelmet 清单`](../../legacy/examples/assets/samples/model_viewer/FlightHelmet.manifest.json)
与
[`THIRD_PARTY_NOTICES.md`](../../legacy/examples/common/gltf/THIRD_PARTY_NOTICES.md)。

## 运行

使用 Vulkan：

```powershell
build/model-viewer/bin/granit_sample_model_viewer.exe `
  --asset build/assets/FlightHelmet/glTF/FlightHelmet.gltf `
  --environment legacy/assets/generated/installed/environments/studio_small_03.grenv `
  --backend=vulkan --validation
```

可用参数如下：

| 参数 | 作用 |
| --- | --- |
| `--asset <文件>` | 必填；指定 `.gltf` 或 `.glb` 主文件 |
| `--environment <文件>` | 可选；指定 GRENV v3 环境包，省略时使用内置低分辨率环境 |
| `--backend=auto\|vulkan` | 选择桌面 Renderer 后端 |
| `--validation` | 启用可用的后端验证层 |
| `--smoke-test` | 渲染少量帧后自动退出 |
| `--no-ui` | 不创建或绘制 ImGui 资源，用于测量纯场景渲染 |
| `--present-mode=fifo\|mailbox\|immediate` | 指定呈现模式；默认 Mailbox，不可用时后端可回退 FIFO；性能采样会拒绝回退 |
| `--profile-output <文件.json>` | 固定运行 300 帧预热和 1000 帧采样并写出性能报告 |

查看器支持右键环绕、中键平移、滚轮缩放、`F` 聚焦选择和 `Home` 恢复视图。窗口标题显示实际
后端与 Adapter；Renderer、场景、材质、灯光和性能信息位于 ImGui 面板。Renderer 面板允许在
运行时切换 1×/4× MSAA、FXAA、Specular AA 和 1×～16× 各向异性；超过设备上限的倍率不会
生效。管线选项会事务式创建新 Render Pipeline，各向异性变化会事务式重建 GPU Scene 中的
Sampler 和材质绑定；创建失败时保留原配置。

`--smoke-test` 与 `--profile-output` 用途不同，不能同时使用。

离屏验收程序 `granit_sample_model_viewer_offscreen_acceptance` 额外接受 `--msaa=1|4`、
`--fxaa=on|off`、`--specular-aa=on|off` 和 `--anisotropy=1|2|4|8|16`。它会通过公开的
Renderer Limits 严格校验请求，不支持的配置直接失败而不会静默回退。桌面 Vulkan 与浏览器
WebGPU 使用相同的公共配置语义。

## 采集 Release 性能基线

性能模式固定窗口像素尺寸为 1920×1080，并使用当前模型查看器的固定初始相机。正式数据应使用
Release、关闭 Validation，并分别采集 UI 开/关及 Immediate/FIFO。以下命令采集 Vulkan、
Immediate、无 UI 的基线：

```powershell
build/model-viewer/bin/granit_sample_model_viewer.exe `
  --asset build/assets/FlightHelmet/glTF/FlightHelmet.gltf `
  --backend=vulkan --present-mode=immediate --no-ui `
  --profile-output build/results/vulkan-immediate-no-ui.json
```

删除 `--no-ui` 可测量完整 ImGui 路径，将呈现模式改为 `fifo` 可测量垂直同步路径。若驱动不支持
请求的呈现模式或窗口像素尺寸不是 1920×1080，程序会失败而不会把回退结果混入基线。

JSON 记录资产、实际后端、Adapter、呈现模式、UI 和 Validation 状态，并分别报告 CPU 帧时间、
帧槽等待、Present 等待与 GPU 时间戳的 p50/p95/p99 和有效样本数。GPU Timestamp 不可用时对应
样本数为零；各项时间不得相加解释为总帧时间。首份结果用于建立可复现基线，不作为跨硬件 FPS
门槛。

## 生成固定验收截图

原生构建还会生成无窗口验收程序。它使用固定相机和 512×512 RGBA8 输出，预热三帧后将紧密
原始像素写入文件：

```powershell
build/model-viewer/bin/granit_sample_model_viewer_offscreen_acceptance.exe `
  --asset build/assets/FlightHelmet/glTF/FlightHelmet.gltf `
  --environment legacy/assets/generated/installed/environments/studio_small_03.grenv `
  --output build/acceptance/flight-helmet-vulkan.rgba `
  --backend=vulkan --validation
```

传入 `--expected` 时，程序会按一像素轮廓边缘容差、最多四个孤立轮廓残差、非边缘颜色 MAE
和异常像素比例比较期望图。该孤立像素上限用于吸收不同 Rasterizer 的边界覆盖规则，不允许
整段轮廓偏移。失败时
保留实际图，并在同一目录生成 `<输出名>.diff.rgba` 和 `<输出名>.report.json`；报告包含实际后端、
Adapter、资产路径及量化统计，供 Actions 一并上传。`.rgba` 文件固定为 1,048,576 字节，不含
行填充或文件头；基准更新必须随 Renderer、Adapter、模型 manifest 和变更原因一起评审。

## 浏览器运行与验证

Emscripten 构建生成面向使用者的 `granit_sample_model_viewer_web.html`，默认通过网络加载 Khronos
Flight Helmet；`?model=<URL>` 可以覆盖模型地址。它与桌面目标复用同一个 Application、
CPU/GPU Scene、PBR 和 Environment Map。详细构建及 URL 用法见
[浏览器 WebGPU 示例](webgpu-browser-example.md)。该指南负责浏览器构建和通用验证；本页只保留
模型查看器特有的页面行为说明。

页面使用与桌面相同的 ImGui Scene、Inspector、Lighting、Renderer 和 Performance 面板；字体、
材质预览纹理、输入捕获和 Draw Data 转换也走同一套实现。HTML 只显示 Canvas；Renderer 可呈现后，
加载、进度、取消和错误均由共享 ImGui 面板显示。隐藏 DOM 只保存浏览器自动化使用的结构化状态。

`granit_sample_model_viewer_web_test.html` 复用正式应用代码并额外编入测试控制接口与 Pipeline
生命周期探针；`granit_web_platform_smoke.html` 继续覆盖更底层的平台能力。它们验证模型 Fetch、PBR 绘制、60 帧循环、
输入、Resize、分阶段加载、取消回滚、错误资产诊断和退出时资源归零，并覆盖 WebGPU 资源传输与
Mipmap。浏览器加载在 CPU 与 GPU 资源边界通过 Asyncify 让出事件循环，进度取自已完成工作项；
Fixture 的 glTF
是用于确定性测试的三角模型，因此 Smoke 页面显示三角形不表示正式查看器回退。自动化测试还会
依次切换 1×/全关闭与 4×/FXAA/Specular AA 配置，按设备上限验证各向异性重建，并验证 Web
光照状态写入共享 Viewer Core：

```powershell
cmake -E chdir legacy cmake --preset emscripten-release
cmake -E chdir legacy cmake --build --preset emscripten-release
cd legacy/tests/web
npm ci
$env:CHROME_PATH = "C:\Program Files\Google\Chrome\Application\chrome.exe"
npm test -- ../../../build/emscripten-release/web granit_sample_model_viewer_web.html `
  model_viewer_fixture.gltf
npm test -- ../../../build/emscripten-release/web granit_sample_model_viewer_web_test.html `
  model_viewer_fixture.gltf
```

## 常见问题

- 没有生成桌面可执行文件：确认 `GRANIT_BUILD_EXAMPLES` 和 `GRANIT_ENABLE_WINDOW_SDL3` 已启用，
  且依赖获取策略可以找到或下载 SDL3 与 ImGui。
- 浏览器 WebGPU 不可用：确认使用锁定 emsdk 构建，并检查浏览器 WebGPU 支持与控制台诊断。
- 模型加载失败：保持 `.gltf` 与其 `.bin`、纹理的相对目录结构；远程模型及依赖资源必须允许跨域
  访问。加载器仍会拒绝父目录跳转和不支持的 glTF 扩展。
- 页面不能直接打开：浏览器产物必须通过 HTTP 服务访问；自动化测试会自行启动本地服务器。
