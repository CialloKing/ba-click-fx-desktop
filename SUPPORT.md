# 支持与验证范围

## 可以测试的范围

- Windows 10/11 x64，单个主显示器。
- 三种渲染模式下的点击与拖拽特效，以及基于 Unity/游戏资源的当前 D3D11/Bloom 渲染路径：
  `background-aware`（背景感知）、`recording-compatible`（录屏兼容拟合）和
  `light-background`（浅色背景优化）。背景感知启用 WGC，失败时回退内部 FX-only transport；
  其余两项关闭 WGC。
- 基础页还提供“核心性能模式（低配测试）”。该模式保留中心圆盘、圆环、点击/拖拽碎片和拖尾，
  仅跳过 Bloom 与 WGC/背景捕获，固定 60 FPS、保守 SDR 和 FX-only；它只用于低性能机器反馈，
  不证明完整背景合成、HDR 或 WGC 能力。
- `BAFX.ControlCenter.exe` 的原生 Win32 控制面：基础页管理启用状态、点击特效、鼠标拖尾、拖尾常驻、
  左/右/中键触发策略、效果大小、
  拖尾长度、拖尾宽度、输入采样率上限、Bloom 强度和 Bloom 质量；高级页按时间、粒子与材质、圆环、点击碎片、
  Bloom 和分层开关分为六个二级页面，并通过原生 `effects.*` 路径提供透明度、点击/拖尾时间倍率、拖尾寿命、
  `effects.diskRadius`、`effects.diskLifetimeMs`、`effects.ringsCount`、`effects.ringsLifetimeMs`、
  `effects.ringsRadiusMin`、`effects.ringsRadiusMax`、`effects.ringsAngularVelocityMultiplier`、
  `effects.ringsRotationDirection`、`effects.ringsHdrIntensity`、`effects.shardsHdrIntensity`、
  `effects.shardsClickCount`、点击寿命上下限、出生半径、速度上下限、`effects.shardsSizeMin`、
  `effects.shardsSizeMax`、`effects.trailOpacity`、Bloom 扩散/阈值/软阈值/亮度上限等参数。分层页可独立
  隐藏中心圆盘、圆环、点击碎片、拖尾碎片、拖尾线和 Bloom。基础页还提供背景模式、指针排除、系统捕获
  边框和空闲资源优化，并管理四个内置及用户保存的 effects-only 特效 Profile。“显示与性能”页选择并
  显示 Host 的逐屏实际状态，提供默认关闭的全局 HDR 请求、默认关闭的自适应 Active-FX ROI 实验开关，
  并在选中显示器下展示 primary/recording-rebuild 的近 5 秒路径、原因、分阶段像素、矩形和 GPU 工程面板，以及跟随
  显示器、固定 `60/120/144 FPS`、无限制五种帧率策略；具有稳定标识的显示器还可
  独立控制特效、HDR 请求和帧率策略。“系统”页提供随 Windows 启动、启动时最小化和关闭时隐藏到托盘，
  以及“打开日志目录”和“清理诊断日志”按钮；确认清理后汇总控制中心与 Host 的删除文件数、释放字节数和
  失败文件数，Host 未连接时仍可清理控制中心日志。“版本与维护”区域显示
  Control Center、Host、安装状态和最新公开版本，并提供手动检查、固定官方 Release 页面入口、固定项目
  仓库入口和 Star 提示。启用随
  Windows 启动后，登录时由 Control Center 复用正常激活路径启动 Host。通知区域菜单可在 Host 已连接时
  直接暂停或恢复特效；断开时该项置灰，操作不会写入持久化配置。
  “快捷键”页可录制、清除、整组保存和重试暂停／恢复、切换常驻拖尾、下一个特效预设、退出 Host
  四项全局快捷键；四项默认均未绑定。
  渲染配置改动会通过本地 Named Pipe 在下一帧应用到正在运行的 Host；快捷键保存事务在响应前完成；
  “重置默认”经确认后恢复其他持久化设置，但保留 Host 已保存的快捷键、当前暂停或运行状态和语言偏好。
- 控制中心支持简体中文与英文，在“系统 → 系统行为 → 界面语言”即时切换，Host 未启动时也可操作。
  默认跟随 Windows 当前用户显示语言；语言偏好独立保存在 `BAFX.ControlCenter.language`，便携版位于程序
  目录，安装版位于 `data` 目录。切换保留页面、显示器、预设和未保存草稿，不发送 Host 配置写入请求。
- 每次输入消费/呈现更新只为按压 FX 使用一份帧边界当前位置，并以同一 `renderTime` 按
  Down→Held→Up 处理普通路径；普通 Up-only 释放帧的 Held 为 false，不应用该帧的按住移动。输入采样率 `0` 不额外
  限频；`1..1000 Hz` 只按消息分派 QPC 推进可选位置采样相位，不影响边沿或模拟时间。
- Raw Input 的同帧多边沿仍按原序无损保留，仅用于诊断和 native 扩展；严格效果路径将其归约为
  Down/Held/Up 布尔帧态并按 Down→Held→Up 执行，Cancel 最后作为 native 硬边界处理。Unity
  `2021.3.45f1` Player 已确认 `Down-Up-Down` 的聚合帧三态同时为 true；其他边沿排列及游戏所用
  Unity `2021.3.56f2` 仍未验证。含任一边沿的帧不会从尾随 Move 重启常驻拖尾。
- 拖尾常驻是桌面版原生增强，不生成点击 burst。Unity TrailRenderer 的空间参数仍保持
  `m_MinVertexDistance=0.01`。
- D3D11 硬件设备；硬件设备创建失败时尝试 WARP 软件设备。
- 当前验证范围为普通 SDR 桌面合成路径。
- Spout2 发送器名称固定为 `ba-click-fx-desktop`，输出合同为
  `BGRA8 + sRGB encoding + extended premultiplied alpha + FX-only v6`。空闲帧严格透明；圆盘保留
  Cross2 coverage Alpha，纯加法圆环、碎片、拖尾和 Bloom 只使用一个 BGRA8 Alpha 步进
  防止接收端清除，仍允许 `RGB > Alpha`。RGB 在发送端使用 sRGB 编码，恢复 0.2.2 的圆盘、
  Bloom、圆环、碎片和拖尾可见度；输出不混入或依赖 WGC 桌面背景；
  WGC 不可用或失败时仍能输出点击和拖尾。
  OBS 单独捕获游戏/桌面并置底，`Spout2 Capture` 源置顶，Composite Mode 必须选择
  `Premultiplied Alpha`，来源混合方式保持 `Default`、混合模式保持 `Normal`，再执行
  `Transform -> Fit to Screen`。
  旧的 `Default`/`Opaque` 或来源级 `Add` 设置需要显式迁移。`Add` 虽会掩盖旧 v3 对纯加法层
  的背景衰减，但也会破坏圆盘的 source-over coverage。Control Center 只读检查发送状态、
  `win-spout.dll` 版本/位数和 OBS
  实际加载状态，不会下载插件或修改场景。完整设置、迁移脚本和验收边界见
  [`docs/OBS_SPOUT2.md`](docs/OBS_SPOUT2.md)。旧的 `--spout2` 参数仍可用于诊断时临时开启，
  但不改变持久化开关。
- 支持报告保留主协调屏摘要，并按稳定顺序为每个显示会话记录角色、边界、DPI、显示/捕获刷新率、
  DisplayConfig 身份、请求/实际 GPU、HDR/Advanced Color、最终输出策略、WGC 状态和渲染故障；
  这些只是当前运行快照，不能据此宣称 HDR、多显示器、Advanced Color 或物理 nits 输出已经受支持。
  驱动未提供有效亮度时会记录 `luminance-unknown`。
- 支持报告的 `Hotkeys.StateScope=startup` 固定表示 Host 启动快照：记录注册掩码、四项动作各自的注册结果
  和 Win32 错误、清理错误。它不是生成报告时的实时快捷键状态；`Exit.PollingFallback=disabled` 表示旧的
  固定 F12 轮询退出路径未启用。
- `GetDisplayState` schema 4 通过本地 IPC 返回全局拓扑、配置/应用代次、权威离线 override、逐屏来源身份、
  物理/捕获刷新率、DRR、GPU、颜色查询 HRESULT、SDR white level、已应用特效/HDR/帧率策略、
  请求/解析/实际输出、cadence/output fallback、WGC、故障状态和 Active-FX ROI 工程快照。每个 session
  固定提供开关状态、样本窗/年龄/末帧，以及 primary 与 recording-rebuild 的实际路径、决策原因、
  帧/像素累计值、guard/phase、dirty/aligned rect、prefilter/downsample/upsample/resolve 的
  full/candidate/drawn/cleared 像素、阶段 GPU p50/p95 和原因计数。Control Center 严格拒绝旧 schema 以及
  未知、重复、缺失或超限字段；未知布尔能力使用 `null`，不会把全局 HDR 请求或当前配置冒充为实际支持状态。
  schema 4 不提供 schema 3 兼容层。完整拓扑下可删除未连接显示器的遗留 override；该条目不会显示
  伪造的 HDR、刷新率或 ROI 运行状态。
- `GetState.productVersion` 使用规范 `MAJOR.MINOR.PATCH` 标识 Host 版本。只有 Host 与 Control Center
  完全同版本时设置控件才可写；字段缺失、格式错误或版本不一致时 fail-closed，设置保持禁用，但 Host
  启动和关闭入口继续可用。当前主配置使用 schema 20；该 schema 由 0.2.10 引入全局快捷键配置。
- WGC FP16 scRGB 背景使用独立的背景 reference white 转入 Unity 相对工作空间；Unity authored color、粒子、
  材质、Trail 和 Bloom 仍在线性 FP16 中计算，最终呈现阶段才使用输出 reference white 选择 SDR/HDR 映射。
  HDR/WCG 下背景白点未知时 WGC 可保持预热，但该背景不得进入合成，当前画面回退 FX-only。
- 主副屏的最终输出重协商都最多尝试三次，后续尝试按一秒显示维护节拍执行。预算耗尽时，只有实际
  transport 已满足保守 SDR 才接受安全回退；仍为 scRGB、未知或其他不满足 SDR 合同的输出会 fail-closed。
  副屏立即隐藏并锁存 `Display.Session[n].OutputContractFaulted=true`，普通 Bloom 或输入配置成功不会解除；
  只有实际输出重新满足当前策略、完整拓扑重建或资源恢复才能重新显示。协调屏会先隐藏，再终止 Host，
  防止旧 HDR 表面继续驻留。`Display.Output.RenegotiationExhausted` 会记录请求/实际映射和最终处置。
- 首次生成的完整 schema 20 配置默认为 `background.mode=background-aware`、
  `background.allowSystemBorder=true`、`input.trailOnlyWhilePressed=true`、
  `input.samplingRateHz=0`、`display.hdrEnabled=false`、`performance.framePacing=match-display` 和
  `performance.activeFxRoiEnabled=false`；`hotkeys.togglePause`、`toggleAlwaysOnTrail`、`nextFxProfile`、
  `shutdown` 四项均为 `null`。
  `match-display` 使用目标显示器的精确刷新率，刷新率缺失或无效时回退到 60 FPS；`unlimited` 才保留
  不设置额外最小帧周期的行为。字段完整的 schema 14 至 19 只按固定迁移链升级到 schema 20；其他版本、
  缺失或未知字段以及枚举别名均被拒绝。Host 保留无效原文件并以内存中的当前默认值继续运行，不猜测或
  部分套用无效配置。背景感知授权、排除或会话失败时回退内部 FX-only transport；其余模式不启用 WGC。
- Active-FX ROI 当前裁剪纯特效 Bloom 的 prefilter 和完整 down/up 金字塔，并为最终 resolve 生成逻辑
  有效区。在 steady pure-FX primary 中，经过完整合同验证的 partial final output 只对 `resolveRect`
  执行 Context1 `ClearView`、绘制和 `Present1` dirty rect 提交；矩形移动时会合并并清理上一帧可见区。
- 一帧内只允许完整 ROI 或完整全屏 Bloom。pass 计划、Context1、资源身份、相位或状态任一不满足约束时，
  所有 Bloom pass 同帧回退全屏。warmup、background-aware、recording-rebuild、WGC、Spout2 格式转换
  和回退路径保持完整输出与普通 Present。ROI 默认关闭并标记为实验性；WARP 与 dirty Present 计数只
  验证渲染器和路径合同，不证明 DWM 可见结果、功耗收益或跨硬件表现。
- Active-FX ROI 旧 capture schema 2/3 与对应报告的 `FAIL` 保留为历史结果，不追溯改判。新 report
  schema 4 将重复观察同一次同步等待的四项 Frame/Present 条件重分类为 non-blocking advisory；真实
  硬件性能与输入延迟仍为 `Not Run`，不能据此声明整机提速。collector 的系统空闲度检查仍为
  fail-closed，但不能替代 GPU、存储、DPC 和单核空闲确认。
- Host 为每个显示会话维护 5 秒滚动窗，每 500 ms 发布不可变快照；Control Center 只在“显示与性能”
  页可见时每秒轮询，离页停止，样本年龄超过 3 秒标记 stale。IPC 失败只让诊断保持旧值/显示错误，
  不会修改配置或改变 Host 渲染路径。
- portable 运行时把 `BAFX.config.json`、`fx-profiles`、`ba-click-fx-desktop-support.log` 和支持报告写入
  EXE 所在目录；Identity 安装版写入该目录下的 `data` 子目录。命令行支持报告即使传入绝对路径，也只采用文件名，
  不会写入 `%LOCALAPPDATA%`、当前工作目录或其他用户目录。
- 支持日志 schema 2 为每条记录写入会话 ID、单调时间、序号、进程/线程、级别和事件名；当前文件达到
  8 MiB 后轮转，最多保留 `.log.1`、`.log.2`、`.log.3` 三份备份，每个进程的日志总预算约 32 MiB。
  控制中心清理日志时分别清理自身和 Host 的当前文件及遗留备份，并汇总结果；Host 未连接时只清理
  `BAFX.ControlCenter.log` 及备份。各自重新写入清理结果事件；正常运行每 10 秒写一条
  `Performance.Interval`，退出时刷新最后一个未满窗口；它包含输入队列年龄、消息/Move 收敛、WGC
  callback/accepted、背景样本年龄、CPU 提交阶段、Present 调用、输入到 Present 返回，以及 WGC/copy、
  背景快照、FX 材质和 Bloom/最终复合的异步 D3D11 GPU 时间戳 `p50/p95/p99/max`。当前版本还分别记录
  primary 与 recording-rebuild 的 Prefilter、Pyramid、FinalComposite p50/p95，并保留原 Bloom 总耗时。
  GPU 分析器使用
  固定 8 槽查询环，每个渲染帧最多无阻塞轮询一次，不调用 `Flush` 或等待查询完成；日志会另外记录
  pending、环满跳过、disjoint、查询失败和取消回收数量。未取得 GPU 样本时相应指标保持
  `Available=false`，不会用 `0` 伪装结果；WGC、背景快照和 FX 阶段只统计原帧实际适用的样本。
  `WGC.DrainPolicy=visible-every-frame-idle-sensor-only-max-20hz` 表示可见帧每帧尝试 drain，暂停或空闲时
  最多每 `50 ms` 做一次 sensor-only 保鲜；`WGC.MaintenanceCycles` 统计这种不创建批次快照、不执行
  Bloom、不 Present 的维护轮询，它不增加 `Window.FrameCount`。
  进入暂停时，主协调屏和每个副屏都只有在当前 WGC 背景可用时才允许提交保留帧；没有当前样本时不会
  把旧桌面快照固化到可长期驻留的 DirectComposition 表面。FX-only 模式不受该背景时效门槛影响。
  CPU/API 时间不代表 GPU 执行，GPU 时间戳也不包含 Present、DWM 合成、扫描输出或物理上屏；异步完成的
  样本还可能属于较早的报告窗口，日志中会保留对应 semantic 字段。
  帧等待另外记录 `FramePacing.DeviceRemovedWakes`；非零表示 D3D 设备移除通知直接唤醒过 Host，并会把该
  性能窗提升为 Warning。它只说明通知路径被触发，不等同于恢复已经成功。
  排障时请同时提供 `BAFX.config.json`、Host 与控制中心的当前 `.log` 和仍存在的三个轮转备份。无需制作一键诊断包；
  若用户主动清理过日志，请保留清理后的新日志并说明清理时间。
- 0.2.19 起默认记录 `Input.Health`、`Input.Routing`、`Desktop.ForegroundChanged` 和
  `Desktop.SurfaceState`：补齐输入读取失败、取消来源、路由抑制、模拟采样、前台/覆盖窗口状态、
  调度原因及逐显示会话的 Present 累计。输入活动最多每秒汇总，窗口最多每 250 ms 采样、变化时写入，
  稳定空闲时保留 10 秒心跳；不会逐鼠标包或逐帧写盘。窗口类名和 PID 用于关联前台变化，
  不采集窗口标题或截图；窗口状态与 Present 成功均不证明实际可见像素。
  字段含义、计数时间窗及桌面拖尾排查步骤见 [运行时日志排查](https://github.com/CialloKing/ba-click-fx-desktop/blob/v0.2.19/docs/diagnostics/runtime-logging.md)。
- 日志追加、轮转和清理按文件路径协调跨进程访问，锁等待预算为 `25 ms`；超时丢弃该次记录并累加
  `Log.Health.LockFailures`。遗留备份在首次使用、每分钟或实际轮转时清理，清理失败单独记录为
  `Log.Health.CleanupFailures`，不阻止正常追加。单条记录采用 `64 KiB` 预算（包含预留的事件头空间），
  超大内容在格式化前替换为 `Log.RecordTruncated`，保留原事件名和级别。文件系统调用本身仍是同步调用。
- `Performance.Interval` 的 `Diagnostics.Previous*ElapsedUs` 分别记录上一报告窗口的统计汇总、字段构造、
  锁等待与路径准备、记录格式化、文件操作和报告总耗时；总耗时包含样本复制及排序。旧字段
  `Diagnostics.PreviousLogWriteCpuUs` 保持原含义以兼容分析脚本。这些都是包含等待的单调时钟经过时间，
  不是线程 CPU 使用时间；首次报告的上一窗口耗时为零。
- 控制中心把启动/退出、连接变化、操作结果及 IPC 耗时写入 `BAFX.ControlCenter.log`；成功查询不逐条写盘，
  重复轮询错误会合并，恢复时记录累计次数。Host 的 `Control.Mutation.Completed` 记录 IPC/快捷键来源、
  命令、成功与否、控制代次、配置代次、暂停状态及配置字段的前后值；失败时保留错误码与原因。
  请求和错误文本各限 4 KiB，配置差异限 16 KiB，超过 2 KiB 的单个前后值省略并标记原始长度，
  `Configuration.ChangesTruncated` 表示差异不完整。`Configuration.Applied` 的代次可用于对照渲染端实际应用情况。
- `Performance.Interval` 每十秒附带 Host 当前工作集、私有提交内存、进程生命周期峰值工作集、累计缺页次数
  和内核句柄数，退出时随最后一个报告窗口再采样。暂停/空闲窗口仍采样；没有逐帧查询或额外后台线程。
  `Process.Memory.Available` 和 `Process.Handles.Available` 分别表示查询成功，失败时保留 Win32 错误且省略
  对应数值。这些是报告时刻的进程快照，可连续对照趋势，不代表 GPU 显存或窗口内的峰值。
- `Performance.Interval` 的 `WorstFrame.*` 保留窗口内协调屏渲染调用耗时最大的一帧，相同耗时保留首帧。
  帧号、配置代次、输出尺寸、输入队列、Present、WGC 和 ROI 均来自该次观察；逐项 `Max` 可能属于其他帧。
  没有渲染帧时 `Available=false`。选择依据包含 API 等待时间，不包含帧率等待，也不代表 GPU 或物理上屏耗时；
  异步完成的旧帧 GPU 时间不会归到这帧上。窗口只保留一份固定大小快照，不逐帧写盘。
- Host 的 `Process.Exited` 记录退出码、运行时长、协调屏呈现帧数和退出阶段；原因区分参数错误、重复实例、
  启动/运行失败、控制请求、窗口关闭、消息退出、帧数/时长限制及支持报告完成。控制请求的 IPC/快捷键来源
  可对照前面的 `Control.Mutation.Completed`。正常渲染循环退出时，先写 `Process.ExitRequested`，再清理 WGC
  与其他资源；缺少最终退出记录时可结合最后的 WGC stop 阶段排查。强制终止、系统断电不保证有退出日志。
  捕获到异常后先记 `Process.Failed`，错误提示关闭、支持报告处理结束后再记 `Process.Exited`。
- 每个 `BackgroundCapture.Transaction.End` 后会追加累计的
  `WGC.ResourceLedger.*` 记录，包含 Frame/FramePool/Session、两类事件注册的
  created/closed/live 计数、recreate 次数和 `Failures`/`AllReleased`；它覆盖会话停止、
  ContentSize 重建、item.Closed 和失败回退，即使 sensor 对象已经销毁也保留本次进程的账本。
  Action 抛异常、状态机拒绝或超出固定 action budget 时会分别记录
  `Phase=action-failed|transition-rejected|budget-exceeded`；正常退出记录 `Phase=shutdown`。
  账本格式化失败只写固定的 `Reason=formatter-failed` 降级事件，不会改变渲染事务结果。
- WGC Sensor 活跃时，Host 最多每秒只读回查一次覆盖层是否仍为 `WDA_EXCLUDEFROMCAPTURE`。成功次数汇总到
  十秒 `Performance.Interval` 的 `WGC.CaptureExclusion.HealthChecks/HealthFailures`，不逐次写盘；查询失败或
  观察值变化时立即写 `WGC.CaptureExclusion.HealthFailed`，保留控制代次、待处理事务、期望值、观察值和
  Win32 错误，然后按 `StopSensor -> WDA_NONE -> FX-only` 回退。若无边框权限请求仍在等待，会先取消该请求，
  再执行同一回退；稳定配置不会在渲染循环中自动重启 WGC。该防护不等同于无边框 WGC 已通过跨版本验收。
- 每次 WGC stop 还会记录 `WGC.Stop.SensorPresent/Completed/DeferredReport`、FrameArrived/Closed 两类事件
  退订耗时、`SessionCloseUs`、`FramePoolCloseUs` 和 `TotalUs`。渲染阶段已经停止 sensor、随后清理事务再次
  执行无 sensor stop 时，真实耗时会保留到首次日志消费并标记 `DeferredReport=true`，不会被零值覆盖；消费
  后不会污染下一次 stop。四个同步调用前后还会各写一条 `BackgroundCapture.StopProgress`，其中
  `WGC.Stop.Stage/StageState` 指出当前阶段与 `begin|succeeded|failed`，owner/caller 线程字段用于发现跨线程
  误用。stop watchdog 会在 `Stop/begin` 日志前启动，整个 stop 共用默认 `10 s` 的单一硬截止，后续阶段只
  继承剩余时间；达到截止时间时 Host 会以退出码 `124` 强制结束。watchdog 不能取消已经阻塞的 WinRT
  调用，因此超时路径不会继续执行 `WDA_NONE`、FX-only 回退、事务结束或资源账本汇总，避免在旧 Session
  状态未知时重新捕获覆盖层。需完全重启 Host，并连同当前日志和轮转日志一起排查；只有已成功写入的
  四个阶段级 `begin` 能定位具体调用，`Stop/begin` 只表示 watchdog 已启动。
  四个 `*Failed` 字段分别对应 FrameArrived/item.Closed 退订、Session Close 和 FramePool Close；
  对于能够返回的 stop，`OwnerThreadMismatch=true` 或任一阶段失败时 `OverallSucceeded=false`，仍执行
  included/FX-only 回退，并把 `SensorStopFailed` 保留到控制事务。
  为避免旧 WinRT 资源被重新使用，本进程之后永久阻止 WGC 重启，必须完全重启 Host 才能再次尝试。
- Host 会尝试通过 D3D11.4 注册 device-removed event。启动及每次成功资源恢复后，
  `Graphics.DeviceRemovalNotification.Status` 记录 `Phase`、`Available` 和 `RegistrationHRESULT`；接口
  不可用或注册失败时，活跃渲染等待仍以每 `250 ms` 一次的 device-removed reason 查询兜底，不会把注册
  失败当作渲染失败。通知可用时，Host 暂停期间也等待该事件；信号会请求一个恢复帧，但不会推进冻结的
  特效模拟时间。渲染/Present、Bloom 和 FramePool 路径都会在可能失败的调用前锁存 WGC 状态；设备恢复
  只会为故障前实际活跃的 WGC Sensor 安排一次重试。WDA 丢失、权限拒绝或
  Session 停止形成的 FX-only 终态不会因无关的设备恢复而获得新 `retryToken`。
- WGC 只由 `background-aware` 模式使用。portable EXE 没有 package identity，也不会自行声明
  `graphicsCaptureWithoutBorder` capability。新配置默认允许 Windows 显示捕获边框；可见边框状态记录为
  `system-border=visible-allowed`。用户可在 Control Center 中取消勾选“允许黄色捕获边框”；关闭后会在
  任何 stop、WDA/profile 变更或 `StartCapture` 前确认无边框会话。权限请求按帧非阻塞轮询，默认用户
  提示截止时间为 `120 s`；等待期间 Host 继续处理输入、渲染、IPC 和退出。接口缺失、权限不足、超时
  或系统仍要求边框时直接报告
  `Support.WGC=fallback-fx-only`，并把当前渲染批次回退到内部 FX-only transport，不会先启动带黄色
  边框的会话。每次权限结论由 `WGC.BorderlessAccess.Checked` 结构化记录控制代次、事务动作序号、
  `AllowSystemBorder`、状态、HRESULT、`AsyncStatus`、`ElapsedMs`、`CancelRequested` 和 Allowed；配置、
  resize、device recovery 或退出覆盖等待请求时，`BackgroundCapture.Transaction.Cancel` 记录旧控制代次、
  动作序号和原因，终态与回滚各只记录一次；被新意图覆盖后，相同捕获配置可在新代次重新申请。broker
  拒绝、错误或超时仍是稳定终态，不会由渲染循环自动重复弹出权限 UI。portable 身份的预期拒绝状态是
  `not-packaged`，不能与
  packaged 用户/系统拒绝混为一谈。切换到 `recording-compatible` 或 `light-background` 会关闭 WGC。日志中的
  `BackgroundComposite.Participated` 才是背景样本进入最终 pass 的结构化判据；它记录已应用控制代次、
  成功 Present 的帧号以及 WGC/快照 epoch/generation。旧文本
  `WGC background sample entered the final desktop composite` 仅为既有验收工具保留。
  `BackgroundSnapshot.Invalidated` 只在原快照有效时产生一次，记录失效原因和失效时两侧身份；帧号 `0`
  表示发生在 render frame 外的生命周期事务。正常 WGC generation 刷新不会写该事件，避免逐帧刷盘。
- 主显示器拓扑通知由渲染所有者串行处理。`Display.Topology.Observed` 记录已应用和新观察到的
  monitor/device/bounds、上次已应用 DPI、通知时窗口有效 DPI 和 DPI 变化标记；
  `BackgroundCapture.Transaction.Begin` 固定本次事务目标；只有目标 resize
  真正完成后才写 `Display.Topology.Applied` 并更新支持报告。等待无边框权限时若又出现更新目标，旧事务
  会先完成 WGC/可见性清理，但不会重放旧目标的 resize；最新目标随后以自己的事务提交。仅配置代次、
  device recovery 或会话故障取消且没有新几何替代时，会保留已消费的 resize，避免输出永久停留在旧尺寸。
- RecordingCompatible 按 Web 版截图的透明覆盖层、`visual-max`、`bright-core`、`0.90` Alpha 上限、
  `source-over` 和未知透明背景设置拟合；LightBackground 使用同一策略，但将 Alpha 上限收紧为
  `0.85`。原生 DirectComposition 没有 DOM 背景表面的逐像素等价物，因此这两种模式都不读取桌面，
  也不是任意桌面像素的逐点捕获。`recording-compatible` 只有在用户主动选择且 Windows build
  `>=28000` 时才尝试，实际路径按 `SessionLocalExclusion -> LegacyGlobalExclusion -> FxOnly`
  顺序回退；低版本或版本探测失败时拒绝请求并保持安全模式。该入口是测试模式，不构成 Session-local
  WGC 或外部录屏兼容性的正式支持声明。
- Release Host 静态链接 Visual C++ 运行库；仍使用 Windows 自带的 D3D11、DirectComposition 和
  D3DCompiler 系统组件。四张纹理以 raw LZ4 字节编译进 EXE，运行时不读取图片，也不使用 WIC；
  仅开发用的 GPU 捕获工具使用 WIC 写出验证 PNG。

直接运行 `ba-click-fx-desktop.exe` 后，窗口保持鼠标穿透。右键通知区域中的程序图标并选择
`Exit` 可退出；也可在控制中心“快捷键”页绑定退出键。四项默认均未绑定，旧的两个 F12 固定退出键
及轮询兜底已删除。仅支持 `RegisterHotKey` 原生的单主键／修饰键加单主键，注册统一使用
`MOD_NOREPEAT`，不承诺透传，F12 禁止绑定。录制保留旧注册但暂时不执行动作，失焦、取消、30 秒总时限
或连续 5 秒未续期都会结束；系统保留或已占用组合可能无法录制／注册。

“保存全部”按 Host `generation` 提交完整快捷键对象：先保留旧注册并申请新增组合，再原子写盘，最后切换
动作映射并释放旧组合。注册、代次冲突或写盘失败不改变旧绑定；配置已写入但激活无法确认，或旧注册清理
失败时，需要按页面提示重启 Host。启动时注册失败不阻止特效运行，页面逐项显示 Win32 错误；“重试注册”
只处理已保存绑定并显示保存、注册和失败数量。重复绑定不能保存。重置默认设置保留已保存快捷键。

需要调整效果时，先启动 Host，再从同一目录启动
`BAFX.ControlCenter.exe`；Control Center 与 Host 是独立进程，关闭或退出控制窗口不会停止 Host。启用托盘隐藏后，
通知区域图标可重新打开、暂停或恢复特效，也可单独退出 Control Center；Explorer 重启后会自动恢复该入口。

安装版和便携版共用当前用户的一个 Windows 启动项。建议只在常用副本中开启“随 Windows 启动”。
如果移动了便携版目录，或旧版误删了启动项，请从目标目录打开控制中心并启动一次 Host。
只要该副本保存的自启设置仍然开启，Host 就会重新注册当前路径。关闭自启只会移除指向当前副本的启动命令。

登录时，如果同一目录的控制中心已经打开，它会接收启动 Host 的请求。若首次启动失败或 Host 在连接前退出，
控制中心会在等待连接后重试一次，并在 `BAFX.ControlCenter.log` 中记录 `Host.LoginLaunchRetry`。
如果 Host 仍在初始化，控制中心会继续等待连接，避免重复启动。

可用下列命令生成完整便携包。脚本会构建 Release Host 与 Control Center，并验证 ZIP 中的文件清单、
校验和、可执行文件依赖和 Control Center 启动；输出包位于
`artifacts\local\ba-click-fx-desktop-<version>-Portable-windows-x64.zip`：

```powershell
pwsh -NoProfile -ExecutionPolicy Bypass -File .\tools\package-test-bundle.ps1
```

普通安装版和便携版默认包含 Spout2；需要不含 Spout2 的精简版时，在上述脚本以及 Host-only
或安装器脚本后追加 `-Slim`。精简版包名带有 `-slim`，控制中心不会显示 Spout2 输出开关，
但核心点击、圆环、碎片和拖尾特效保持不变。官方 Release 只发布 Full 版的便携 ZIP、ZIP 哈希、
安装器和安装器哈希四个资产；Slim 版仅保留源码构建和本地验证，不提供预编译 Release 下载。

解压便携包时必须保留其完整目录结构。Control Center 不携带 Windows App SDK 运行时，只有在需要
通过按钮启动 Host 时才要求与 Host EXE 位于同一目录。

## 普通用户安装

Release 页面中的 `*-setup-windows-x64.exe` 是面向普通用户的单文件安装器。运行时不需要 Windows SDK、Visual
Studio、Inno Setup 或旁置 Windows App SDK；安装器会在一次 UAC 确认后完成程序文件部署、当前用户的 Sparse
Package 注册和 Control Center 快捷方式创建。安装完成后打开 Control Center，点击“启动 Host”即可开始使用。

安装器使用目标机生成的两年期本机证书签名 Package，因此 SmartScreen 可能显示“Unknown Publisher”。Release 不提供
可单独安装的证书、MSIX、私钥或 SDK 工具；Setup 内部携带的是未签名模板和约束到 `LocalMachine\My` 的原生
签名器。公钥只导入 `LocalMachine\TrustedPeople`，签名后使用 `-DeleteKey` 删除安装器新建证书的私钥。每次运行当前版本
安装器（包括同版本修复）都会生成新的目标机证书并重新签署新的 `.msix`，不会复用旧包或旧证书。证书只按实际有效期判断：
`NotAfter` 尚未到达时，即使剩余不足 30 天仍可使用；证书实际过期、缺失、损坏、签名不匹配或证书存储不一致时，仅无边框 WGC
请求会 fail-closed 并回退 FX-only，Host 仍可启动。重新运行当前安装器进行重新签名修复；安装状态、Host、旧包或可信未签名模板不完整时会报错并保留材料。卸载可从开始菜单或 Windows“已安装的应用”执行，默认保留安装目录
下的 `data` 用户配置。卸载器按安装用户 SID 查找 `BAFX Control Center` 启动项，仅在其命令指向本安装目录时删除该值。
需要无管理员权限时可改用 portable ZIP，但它没有 Package Identity。

从 0.3.4 起，安装器、卸载器和独立修复入口共用进程检查与维护保护：先确认完整 EXE 路径，再让控制中心保存快捷键草稿和待提交设置、退出，最后关闭 Host。
控制中心保存失败、结果不明、无法核实进程身份或权限不足时，中止维护；请处理修改并退出对应实例后重试。
控制中心和 Host 各有最多 10 秒正常退出期限，同类实例共享期限；仅已确认保存的控制中心或超时 Host 可以被强制结束，再等待最多 3 秒确认退出。
旧控制中心只请求普通关闭，超时需手动退出；同名的其他目录实例不受影响。其他 Windows 会话中的控制中心若无法取得保存确认，也需由该会话手动退出。
维护期间仅固定 Program Files 安装目录中的新版程序拒绝启动（退出码 `1618`）；便携版不受影响。第二个安装、卸载或修复流程中止。
维护标记随持有进程退出自动释放；成功安装先释放标记，再执行完成页的控制中心启动选项，不恢复 Host 或特效运行状态。
旧程序不认识维护标记，首次升级仍依靠关键阶段复检和文件操作错误保护。复制、删除或回滚失败时，中止并保留现有恢复材料；不要手动删除状态文件。
这些行为需使用包含本改动的安装器；已发布的旧卸载器仍需先手动退出程序，仅替换 EXE 不会更新卸载器。

Starting with 0.3.4, the installer, uninstaller and standalone repairs share process checks and maintenance protection. They verify full executable paths,
ask Control Center to save hotkey drafts and pending settings and exit, then close Host. Failed or unconfirmed saves, unverifiable process identity or insufficient
permissions stop maintenance. Resolve edits and exit the affected instance before retrying. Each application type shares a 10-second graceful deadline;
only a Control Center that acknowledged saving, or a timed-out Host, may be terminated, followed by up to 3 seconds to confirm exit.
An older Control Center receives a normal close request and requires manual exit on timeout. Verified instances in other directories are ignored;
a Control Center in another Windows session requires manual exit if its save acknowledgement cannot be obtained.
During maintenance, new programs in the fixed Program Files installation refuse to start with exit code `1618`; Portable remains unaffected.
A second installer, uninstaller or repair stops. The maintenance event is released when its owner exits. Successful installation releases it before the finish-page
Control Center launch option; it does not restart Host or effects. Older programs need the additional checks before file and identity operations.
Copy, deletion or recovery failures stop the operation and retain available recovery materials. Do not delete state files manually.
These behaviors require an installer built with this change. Published older uninstallers still require manual exit; replacing EXEs alone does not update them.

系统页显示“安装版”表示 `INSTALL-STATE.json` 与 `.bak` 状态文件完整成对、属于同一事务且内容相符（新格式要求
摘要一致，兼容的旧格式要求内容完全一致），产品版本和 Package 版本也匹配当前 Control Center；主状态和备份都不存在时显示“便携版”。状态文件损坏、不一致、只剩一份、
版本冲突、部分升级或挂起安装事务都会显示“安装状态异常”，并且 Host 保持 fail-closed，不会把单独备份视为有效状态。
请由需要运行 Host 的同一 Windows 用户重新运行当前安装器：它会先恢复或清理可安全处理的挂起事务，再继续安装或修复。
若安装器仍报告恢复未完成，请保留安装目录中的状态、暂存和回滚文件，并提供安装日志；不要手动删除它们或证书。有效但
剩余不足 30 天的证书不会触发提示；证书已过期时安装版 Host 仍可启动，但无边框 WGC 会回退 FX-only，请重新运行当前安装器重新签名修复。
0.2.10 仅通过固定链迁移主配置并补充空快捷键，不删除现有 `data`、显示器 override 与 effects-only `fx-profiles`。

0.2.20 的修复入口允许记录中的旧公钥缺失或过期，但仍核对状态配对、摘要、权限、用户 SID、Host 和包哈希，以及包内证书的指纹、DER SHA-256 和完整 Publisher。历史签名检查不要求旧证书当前可信；运行时无边框检查仍要求完整 Windows 信任。卸载也允许公钥已不存在，只清理本安装实例能证明拥有的材料。

修复或升级在注销旧包前，用独立的新证书签署旧版本回滚包并删除私钥。新包注册失败时，恢复原程序和数据、注册回滚包，再保存与新回滚证书匹配的状态。新挂起事务使用 schema 3，正式安装状态仍为 schema 2；恢复材料不足时停止并保留证据，不猜测生成状态。旧 schema 1/2 继续识别，但旧证书过期且没有可用回滚材料时可能无法自动恢复。

0.3.0 修复回滚目录权限继承，并在恢复 schema 3 挂起安装时使用当前安装器携带的脚本。成功升级后，仅归档仍处于 `started` 的旧卸载日志，保留其原始内容与权限；已经进入资源清理的日志必须先完成恢复。旧卸载日志残留时请使用新安装器修复或升级，保留安装日志和恢复材料，不要手动删除状态文件。

0.3.1 修复卸载前检查及回滚失败中止。已安装的旧版本需要先退出 Host 和控制中心，再运行 0.3.1 安装器升级或修复，
才能更新卸载器与辅助脚本；仅替换应用 EXE 不会更新旧卸载入口。挂起安装回滚失败时请保留日志与恢复材料后修复安装。

运行日志保留 `WGC.BorderlessAccess.ExternalHostTrust` 状态与 HRESULT，并新增 `.Check` 和 `.Reason`，分别指出签名验证、指纹/哈希、完整名称、有效期、用途或证书存储检查。`CERT_E_EXPIRED` 与 `CERT_E_WRONG_USAGE` 分别表示有效期和代码签名用途错误；查询错误保留原始系统错误。`WinVerifyTrust` 先失败时保持其原始结果，后续检查不会冒充已执行。

更新检查严格由用户点击触发。Control Center 不会在启动、连接 Host 或托盘恢复时自动联网，也不会
自动下载、替换文件或执行安装器；“打开 Release”只前往固定的
[官方最新 Release 页面](https://github.com/CialloKing/ba-click-fx-desktop/releases/latest)。0.2.4 及更早的
Control Center 不具备该入口，因此首次升级到 0.2.5 仍需用户手动下载。
“打开项目仓库”不依赖更新检查或网络响应中的地址，始终前往
[官方项目仓库](https://github.com/CialloKing/ba-click-fx-desktop)，用户可在仓库页面点 Star。

使用包含日志归档功能的安装器成功安装后，退出安装器会启动后台归档，将完整 Inno 安装日志移动到安装目录的
`data` 子目录，命名为 `ba-click-fx-desktop-install-<UTC 时间>-<唯一标识>.log`。控制中心“系统 → 打开日志目录”
可同时查看安装日志与运行日志；重复安装不覆盖旧记录。归档先核对内容，再删除原文件；归档失败时保留原日志，
并尽可能在同一目录写入 `ba-click-fx-desktop-install-archive-error.log`，记录原路径与错误原因。
安装未成功完成时不归档；“清理诊断日志”只清理 Host 与控制中心的运行日志，安装归档继续保留。

安装或卸载失败时，错误框会显示失败阶段、步骤、HRESULT、脚本行号和 Inno 日志的完整路径。反馈问题时请
提供该日志文件，不要只提供错误框截图。日志中的 `BAFX_INSTALL_FAILURE:` 是便于人工定位的单行摘要，
`BAFX_INSTALL_DIAGNOSTIC_JSON:` 保存 PowerShell 版本、Windows 版本、异常类型、ErrorDetails、调用位置、
内部异常和回滚/清理关联错误。日志可能包含本机用户名与目录路径，公开上传前应先检查这些信息。

## 尚未支持或尚未验证

- HDR、Advanced Color 和物理 nits 输出声明。
- Active-FX ROI 的 AMD、Intel、HDR、Windows 11、多显示器与跨适配器真实硬件矩阵。当前开关默认关闭，
  steady pure-FX primary 的局部 Present 不代表 Differential Bloom、桌面/捕获 ROI、DWM 可见正确性、
  功耗或跨硬件性能已经通过。旧 capture schema 2/3 的正式失败记录不追溯改判；schema 4 的 advisory 也不替代
  尚为 `Not Run` 的硬件性能与输入延迟验收，因此不发布整机性能收益声明。
- WGC 背景感知的外部录屏兼容性、会话长时间压力与 packaged 权限允许/拒绝矩阵。Control Center 中三种模式和
  “允许黄色捕获边框”仍是实验入口；“显示与性能”页的 HDR 开关、逐屏状态和帧率策略同样只是生产代码入口与
  诊断视图。本版不将 HDR、多显示器、混合 DPI/刷新率、跨适配器、真实 device lost 或 Session-local WGC
  作为可依赖的效果路径。
  `background-aware` 启动失败或会话中止后回退内部 FX-only transport，并撤销窗口捕获排除，避免
  回退画面被录屏器隐藏；`recording-compatible` 和 `light-background` 始终关闭 WGC。
- 当前 Windows 10 19045 portable 实测中，允许可见系统边框时 WGC 会话和背景参与正常；关闭黄色边框后，
  当前跨帧 package identity 预检以 `not-packaged / 0x80073D54 / not-started` 在 stop、WDA 变化和新
  Session/FramePool 创建前拒绝，随后回退 FX-only、恢复 `WDA_NONE`，且该控制代次没有背景参与。
  重新允许边框后 WGC 和背景参与可以恢复。
  原始证据见
  [`artifacts/spikes/spk-002/rtx4060-win10-19045-portable-borderless-async-current-head-2026-08-15`](artifacts/spikes/spk-002/rtx4060-win10-19045-portable-borderless-async-current-head-2026-08-15/README.md)。
  该结果不证明 packaged 权限拒绝或无边框成功，也不覆盖 Windows 11 权限 UI 的 Pending、取消或超时路径。
- 无论 WGC 是否可用，都不能移除 Layered/Transparent 样式来换取背景采样；这会破坏跨进程按钮点击。
- Host 已实现主显示器变化的事务化重绑定和负虚拟桌面坐标处理，但真实多显示器、跨显示器输入、
  混合 DPI/刷新率、多适配器和热插拔矩阵仍为 `Not Run`。同分辨率换屏的确定性测试只证明目标身份
  不会被尺寸相等掩盖，不等同于真实硬件验收。
- 协调屏拓扑补全会在同一轮原子应用目标、`displayKey`、override、HDR 和帧率策略；不完整快照继续保留
  最后有效资源域。Advanced Color 只有在专用颜色通知、DisplayInformation generation、显示恢复或物理
  路径证据改善时重开一次三次有限查询窗口，普通 DPI/刷新率通知不会无限重置预算。混合克隆刷新率冲突时
  WGC producer 和背景时效明确回退 `60 Hz`，Present 仍由交换链 waitable 驱动。这些是生产逻辑，相关
  真实硬件单元格仍为 `Not Run`。
- device removed/reset 后已有事件通知、一次性重建实现和主动探针，但当前只证明通知注册及主动重建后的
  重新注册；真实 GPU reset、热插拔、跨适配器以及 device-lost 下 WGC 同步关闭仍未完成硬件验收，
  因此不属于本版的支持范围。
- 自动检查、自动下载、自动安装、公有代码签名，以及无边框 WGC 的跨版本稳定性。从 0.2.5 起仅支持用户
  主动点击后的版本查询和固定 Release 页面入口；方案 C 安装器仍需用户手动运行，其背景感知能力受
  Windows 版本、权限和显卡环境影响；portable ZIP 继续作为无安装权限的备选。

这些能力即使存在实验代码或架构文档，也不属于本版的支持合同。

## 测试入口

- `ba-click-fx-desktop.exe --demo-click`：在主屏中心生成一次可见点击后继续运行。
- `ba-click-fx-desktop.exe --spout2 --demo-click`：启用透明预乘 Spout2 FX-only 输出并生成
  一次可见点击；OBS 需先安装兼容插件，把 `Spout2 捕获` 源置顶并选择
  `Premultiplied Alpha`。
- `ba-click-fx-desktop.exe --smoke-test`：执行有界的 D3D11/DirectComposition 中心像素检查并退出；
  成功退出码为 `0`。
- `ba-click-fx-desktop.exe --quit-after-ms=1000`：运行正常消息/渲染循环并在约一秒后退出，用于验证
  退出清理路径。
- `ba-click-fx-desktop.exe --device-recovery-probe`：主动重建 D3D/DComp 资源域并重渲染同一快照；只验证
  恢复实现，不制造真实 device-lost。
- `ba-click-fx-desktop.exe --frame-pacing-stall-probe --quit-after-ms=250`：内部回归入口，以永久不信号句柄
  验证运行截止检查不会被帧等待 timeout 绕过。
- `BAFX.ControlCenter.exe`：在 Host 已运行时打开 Win32 设置窗口，通过本地 IPC 读取并调整三种
  渲染模式、FX 参数、分层开关、特效 Profile、全局快捷键、Active-FX ROI、HDR 请求和帧率策略，并用
  `GetDisplayState` 查看逐屏实际状态；系统页显示双方版本和安装状态，并提供手动更新检查、固定官方
  Release 页面入口、固定项目仓库入口和 Star 提示。它不是独立渲染器。

smoke 只证明当前 Windows 会话中的基本渲染链路可用。运行日志中的
`Support.WGC=active` 表示本次背景感知会话成功创建了 WGC 路径；随后出现背景合成日志才表示样本已
参与；`fallback-fx-only` 表示已安全降级到内部 FX-only transport。RecordingCompatible 和
LightBackground 不创建 WGC，但仍可进行人工视觉审核；这些状态都不替代 HDR、多显示器、
录屏兼容性或其他硬件矩阵验证。
