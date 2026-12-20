# 嵌入式点击特效渲染 SDK

Optional C++20 renderer and C ABI for embedding the desktop FX layer. Build this directory
separately. Choose CPU, OpenGL 3.3 or OpenGL ES 3.0. The host owns input, time, any GL
context and final composition. See the [C client](tests/client.c) and [C++ replay](tests/frames.cpp).

此目录复用桌面版的 `core`、`fx`、打包纹理和 D3D11 顶点生成代码，输出透明背景的特效层。
桌面应用继续使用原有的 D3D11 路径。宿主负责窗口、输入采集、桌面背景、HDR 映射和最终合成。
许可见仓库的 [GPL v2](../../LICENSE) 和 [测试辅助代码声明](THIRD_PARTY_NOTICES.md)。

## 构建与安装

在仓库根目录使用 CMake 3.25+ 和 C++20 编译器。下面以单配置生成器为例。
Visual Studio 等多配置生成器在构建、安装时加 `--config Release`，在 CTest 时加 `-C Release`。

```sh
cmake -S sdk/render -B build/render -DCMAKE_BUILD_TYPE=Release -DBAFX_RENDER_TESTS=ON
cmake --build build/render --parallel
cmake --install build/render --prefix build/render-sdk
ctest --test-dir build/render --output-on-failure
```

- 默认随包构建并安装 `bafx::core` 和 `bafx::fx`。已有同一版桌面库时，配置时传
  `-DBAFX_RENDER_USE_INSTALLED_SDK=ON -DCMAKE_PREFIX_PATH=<BAFX 安装前缀>`，
  即可仅构建渲染扩展。点击的绘制顺序由 `bafx::fx` 生成，旧安装需用更新后的源码重新构建。
  共享库需要以位置无关代码编译的依赖。
- `-DBAFX_RENDER_GL=OFF` 可只构建 CPU 后端。默认无须链接系统 GL 库。
- 测试默认关闭。启用时需 C 编译器，Windows 测试另需 Windows SDK 和 D3D11 WARP。
  测试用的窗口、EGL 加载器和 WARP 基准都不链接到渲染库。

使用方通过 `CMAKE_PREFIX_PATH` 指向安装前缀。分开安装时同时列出两个前缀。

```cmake
find_package(BAFXRender CONFIG REQUIRED)
target_link_libraries(my_cpp_app PRIVATE bafx::render)   # C++20 静态库
target_link_libraries(my_c_app PRIVATE bafx::render_c)   # C ABI 动态库
```

## 接入

### C++20

已有桌面版模拟器的调用方可以直接传入 `FrameSnapshot`。按帧复用 `Renderer` 和输出缓冲区。

```cpp
#include <bafx/render/renderer.hpp>
#include <chrono>
#include <vector>

void drawClick() {
    using namespace std::chrono_literals;
    bafx::fx::Viewport view{320, 180};
    bafx::fx::Simulation sim(42);
    sim.pointerDown({160, 90}, view, 0ns);
    sim.advance(100ms);
    bafx::render::Renderer renderer;
    std::vector<float> rgba(view.width * view.height * 4);
    renderer.render(sim.snapshot(view, 100ms), view, rgba);
}
```

[Renderer](include/bafx/render/renderer.hpp) 的可选 `Settings` 支持主题色和 Bloom 参数。
C++ 接口通过异常报告参数或渲染错误。

### C ABI v1

[公开头文件](include/bafx/render/render.h) 只使用 C 类型。一个不透明句柄持有一个表面的
模拟器和渲染器。调用方应检查版本、函数返回值，并确保运行时可以加载动态库。

```c
#include <bafx/render/render.h>

int draw_click(void) {
    static float rgba[320 * 180 * 4];
    bafx_renderer* fx = NULL;
    if (bafx_render_version() != BAFX_RENDER_ABI_VERSION) return 1;
    int rc = bafx_render_create(BAFX_RENDER_CPU, 320, 180, 42, NULL, &fx);
    if (!rc) rc = bafx_render_pointer(fx, BAFX_RENDER_DOWN, 160, 90, 0);
    if (!rc) rc = bafx_render_frame(fx, 100000000, rgba, 320 * 180 * 4);
    bafx_render_destroy(fx);
    return rc;
}
```

- 输入和帧使用同一条单调不减的纳秒时间线。坐标原点在左上角，单位为像素。
  支持单指按下、移动、抬起和取消。用 `bafx_render_active` 判断是否还需要绘制。
- 宽高各为 1 至 16384，实际大小受内存和设备限制。尺寸变化调用 `bafx_render_resize`。
  `bafx_render_clear` 丢弃当前模拟状态，下次绘制更新输出。负数返回值表示错误。
- 回读为从上到下紧密排列的线性 RGBA 浮点数。容量按 float 个数计。
  RGB 含发光贡献，可能超过 1 或 alpha。alpha 表示覆盖度。在线性空间合成时可用
  `out.rgb = fx.rgb + background.rgb * (1 - fx.a)`，避免再次乘 alpha。

### OpenGL / OpenGL ES

- 创建、绘制、销毁都在同一线程并保持专用上下文为当前上下文。渲染器会更改 GL 状态。
  选择 `Api::OpenGL` 或 `Api::OpenGLES`，传入 `void* resolve(const char* name)`。
  C 接口对应 `BAFX_RENDER_OPENGL` 和 `BAFX_RENDER_OPENGLES`。解析器需覆盖所有入口，
  包括 Windows 上由 opengl32.dll 导出的基础函数，参考 [上下文示例](tests/context.cpp)。
- 需要 GL 3.3 或 GLES 3.0、两个可混合的 RGBA16F 颜色附件和线性过滤。
  回读还需要支持 `GL_RGBA / GL_FLOAT`。设备不满足要求时由宿主决定是否改用 CPU。
- 仅使用 GPU 纹理时，C++ 传空 span，C 传 `NULL, 0`，省去回读。
  成功绘制后通过 `texture()` 或 `bafx_render_texture` 借用 GL_TEXTURE_2D 名称。
  纹理坐标 (0, 0) 对应逻辑左上角。每次绘制后重新取值，勿删除借用纹理。

## 与桌面 D3D11 逐帧对照

Windows 测试使用 WGL，GLES 测试需将 `BAFX_EGL_DIR` 指向可信的 ANGLE 绝对目录，
其中含 `libEGL.dll` 和 `libGLESv2.dll`。Linux 测试使用 EGL，优先尝试 Mesa 无窗口平台。
上下文不可用时测试程序返回 77，CTest 将相应项标为跳过。跳过的后端没有通过验证。

默认 CTest 运行 120 帧连续回放，不落盘。下例另存 18 帧大图并执行逐帧检查，
需要 Python 3 和 NumPy。每个后端使用一个全新的目录，约占 0.9 GB。
Windows Visual Studio 构建可在 PowerShell 中运行以下命令。
有 D3D11 硬件设备时，可在循环中加上 `"d3d"`，使用桌面程序的硬件管线与 WARP 对照。

```powershell
$exe = "build/render/Release/render_frames.exe"
& $exe warp build/warp
if ($LASTEXITCODE) { throw "WARP capture failed" }
foreach ($mode in "cpu", "gl", "gles") {
    & $exe $mode "build/$mode"
    if ($LASTEXITCODE) { throw "capture failed or unavailable ($mode)" }
    python sdk/render/tests/compare.py --reference build/warp --candidate "build/$mode" --report "build/$mode.json"
    if ($LASTEXITCODE) { throw "comparison failed ($mode)" }
}
```

Linux 单配置构建使用 `build/render/tests/render_frames`，将 Windows 生成的 `warp` 目录
带到同一台机器进行比较。基准取自桌面 D3D11 WARP 的 `FinalOverlay`。每帧文件为小端 RGBA32F。

| 用例 | 帧数 | 尺寸 | 线性 RGB MAE | alpha MAE | 黑底 sRGB8 MAE | 任一 sRGB 通道差值大于 32 的像素数 |
|---|---:|---|---:|---:|---:|---:|
| 点击、Unity 粒子样本、拖尾拆分 | 18 | 1950 × 1097 | ≤ 0.002 | ≤ 0.001 | ≤ 0.04 | ≤ 128 |
| 边缘点击、拖动、释放、取消、消退 | 120 | 512 × 288 | ≤ 0.002 | ≤ 0.001 | ≤ 0.35 | ≤ 32 |

连续回放每 16 ms 采样一次，另逐帧要求同后端 C 和 C++ 的浮点输出值相等。
跨后端按整帧计算每项误差，每一帧都必须通过。缺帧、多帧、大小不符、非有限值、
整组空基准、特效丢失或空帧残留会失败。报告分别列出误差峰值和完全相同的帧数。
过滤、半精度舍入和三角形边界可造成局部差异。测试范围限于透明特效层。

## 直接对照 Unity 截图

另备 [Unity 基准](../../docs/UNITY_REFERENCE.md) 的 `Reference/Captures` 目录。
先按上节生成每个后端的帧，再分别运行以下命令，替换截图路径与待测目录。

```powershell
python sdk/render/tests/verify_unity.py --unity-captures "D:/UnityProject/Reference/Captures" --frames build/gl --report build/gl-unity.json
if ($LASTEXITCODE) { throw "Unity comparison failed" }
```

脚本核对 [清单](../../reference/unity-reference.json) 中的 SHA-256，并复用桌面版的
[判定规则](../../tools/verify-golden-metrics.py)。10 个独立点击时刻检查黑底画面的亮度、
覆盖、质心、径向分布和色度。其中 50、100、120、250、450 ms 另用固定粒子状态回放，
对同一批截图追加像素误差检查，分离随机粒子位置和绘制误差。每个后端共 15 项检查。
连续 120 帧和 3 个拖尾样本以 D3D11 WARP 为参照，没有对应的 Unity 截图。
