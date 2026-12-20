# BAFX · C++20 仿真 SDK

从仓库根目录独立构建 [core](../src/core) 与 [fx](../src/fx)，供应用内模拟、网格生成和离线回放使用。
宿主负责输入、时钟、绘制和合成。这个入口不构建 Windows Host、Control Center 或 D3D11 渲染器，
不需要 vcpkg、浏览器、Node.js 或 Unity 工程。沿用本仓库的 [GPL v2](../LICENSE)。

The standalone CMake project exports the existing C++20 simulation and mesh libraries.
It has no windowing or GPU dependency. The host supplies its own renderer. The replay
example consumes the installed package and exercises the same click and drag inputs
as the Windows capture tool. Build from the repository root.

## 构建与安装 / Build and install

CMake 3.25+，Visual Studio 2026 生成器需 CMake 4.2+。静态库与宿主使用相同的编译器、架构和运行库配置。

```sh
cmake -S sdk -B build/sdk -DCMAKE_BUILD_TYPE=Release
cmake --build build/sdk --config Release
cmake --install build/sdk --config Release --prefix build/bafx
```

在下游 CMake 项目中使用安装前缀查找包。链接 `bafx::fx` 会传递 `bafx::core`。

```cmake
find_package(BAFX CONFIG REQUIRED)
target_link_libraries(my_application PRIVATE bafx::fx)
```

[回放示例](replay/main.cpp) 是独立的下游项目。以下命令使用安装后的头文件和静态库。

```sh
cmake -S sdk/replay -B build/replay "-DCMAKE_PREFIX_PATH=$PWD/build/bafx" -DCMAKE_BUILD_TYPE=Release
cmake --build build/replay --config Release
ctest --test-dir build/replay -C Release --output-on-failure
```

以上命令适用于 PowerShell 和 Bash。若 CMake 无法自动选择生成器，请在两次配置时都指定已安装的生成器，
例如 `-G Ninja`。也可将 `BAFX_DIR` 设为包含 `BAFXConfig.cmake` 的绝对路径。

## 回放与对照 / Replay and compare

示例按 [GPU 捕获工具](../src/capture/main.cpp) 的输入逐行写出 JSON，包含时间、视口、种子、粒子、
包围盒和拖尾网格统计。十个点击时刻各自从按下开始，独立推进一次。拖拽先静止一段，再分 12 段移动
432 px，在 140 ms 使用编辑器诊断的双端点拖尾。单配置生成器运行 `build/replay/bafx_replay > build/frames.jsonl`。
使用 Visual Studio 和 PowerShell 时运行以下命令。

```powershell
build/replay/Release/bafx_replay.exe | Set-Content -Encoding utf8 build/frames.jsonl
```

可选的 Web 对照需要 Python、Playwright 和支持 WebGL2 的 Chromium。准备可信的本地
[ba-click-fx 源码](https://github.com/CialloKing/ba-click-fx/tree/a803ab2bf52e771a297603d258a7e350aef265b3)
（已测 1.3.15），将下方路径换成实际位置。工具在隔离页面内加载本地 JS，用固定时钟和随机序列执行
`scene` 模式，依赖该版本的内部仿真字段。输出目录须为新目录。已安装 Edge 时可跳过浏览器下载并加
`--channel msedge`。

```sh
python -m pip install playwright
python -m playwright install chromium
python -B tools/compare-web-replay.py --web-root ../ba-click-fx --sdk-frames build/frames.jsonl --output artifacts/local/web-only
```

Windows 上可同时传入原生离屏捕获目录。使用同一份源码构建 SDK 和捕获程序，在干净目录记录实际提交。
下面假定已按[开发指南](../docs/DEVELOPMENT.md)配置 x64-slim。

```powershell
cmake --build build/x64-slim --config Release --target ba_fx_gpu_capture
$revision = git rev-parse HEAD
$capture = "build/x64-slim/src/capture/Release/ba-click-fx-gpu-capture.exe"
& $capture "--revision=$revision" --output=artifacts/local/click
& $capture "--revision=$revision" --case=drag-trail --output=artifacts/local/drag
python -B tools/compare-web-replay.py --web-root ../ba-click-fx --sdk-frames build/frames.jsonl --channel msedge `
    --click-root artifacts/local/click --drag-root artifacts/local/drag --output artifacts/local/paired
```

- 返回码 0 表示采集与输入检查通过且圆盘、圆环和碎片计数吻合。1 表示计数差异。2 表示输入或采集失败。
  输出为 Web 黑底 PNG 和 `report.json`。报告分别记录 Web 源码摘要、SDK 输入摘要和可选的 WARP 版本。
- 提供 WARP 捕获时，复用[原有指标](../tools/verify-golden-metrics.py)校验两份 manifest 和用于比较的
  PNG/FP16 对应关系，再计算相对 Web 的 RGB 总和与覆盖相对误差、质心距离、径向分布和色度 L1。
  拖尾用同一时刻的有无拖尾两帧做差，统计最大通道差大于 24 的像素。Web 保留实际采样轨迹。
- 两端的随机序列和粒子步进不同。例如独立推进 50 ms 时，桌面版把 50 ms 分成两个子步，
  在第一步末发射粒子，粒子年龄为 25 ms。Web 按对象出生后的 50 ms 更新。
  图像指标仅辅助定位差异，视觉验收仍以 [Unity 参考](../docs/VALIDATION.md)为准。

Exit 0 confirms valid inputs and matching sprite counts only. Exit 1 indicates a count
difference, and 2 an input or capture error. Web and WARP image metrics are diagnostic.
The optional Web check is separate from the normal build and CTest suite.
