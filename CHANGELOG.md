# 变更记录

## 0.3.6 - 2026-12-30

- 修复登录时控制中心已经打开或正在启动，导致 Host 没有启动的问题。同一目录的控制中心会接收启动请求，并保留最小化状态。
- 登录时若 Host 启动失败或在首次连接前退出，控制中心会等待后重试一次。进程仍在初始化时只延长连接等待，避免重复启动。
- 安装版与便携版共用一个启动项。关闭自启或卸载时会核对目标路径，保留其他目录的启动命令。若旧版已误删启动项，在开启自启的副本中启动一次 Host 即可恢复。
- 修正单次点击的绘制顺序，先画溶解环，再叠加中心圆盘。配置保持 schema 21，无须重建预设。
- 新增可独立构建的 [C++20 仿真 SDK](sdk/README.md) 和[嵌入式渲染 SDK](sdk/render/README.md)，提供 CPU、OpenGL、OpenGL ES 后端、C 接口及回放对照工具。桌面版继续使用 D3D11。

**Windows sign-in and click rendering.** An open or starting Control Center can now receive a sign-in request from the same copy. If Host fails to start or exits before connecting, Control Center retries once. A slow process gets more time to connect. Disabling startup or uninstalling preserves entries owned by other copies. To restore a missing entry, start Host once from the copy with startup enabled.

Each click now draws the dissolve rings before the center disk. Settings remain at schema 21. The source tree adds standalone C++20 simulation and rendering SDKs, CPU, OpenGL and OpenGL ES backends, a C API and replay comparison tools. The desktop app continues to use D3D11.

## 0.3.5 - 2026-12-13

- 连续同材质粒子合批绘制，保留原有混合顺序、拖尾插入位置和默认视觉参数；复用模拟快照、拖尾网格和指针输入缓冲。
- 渲染循环共享不可变配置快照，不再每次复制程序规则。保存设置和增删预设时，文件写入不再占用渲染读取的状态锁；写入失败继续使用原配置和预设目录。
- 周期性能统计和写盘移至后台，队列繁忙时跳过报告而不等待，正常退出排空；新增呈现间隔、配置保存及捕获阶段计时。
- 纯特效性能采集改用浅色背景模式，兼容旧基线。运行时对照校验六场景配对、配置哈希、独立日志会话和背景实际参与情况，排除预热窗口与未配对样本。
- 配置仍为 schema 21，预设格式、默认开关与安装维护流程不变。未扩大 HDR、多屏、无边框捕获或录屏兼容的支持范围。

**Runtime performance and stability.** Consecutive particles now share draw calls without changing blend order or default visuals. Simulation, trail and input buffers are reused. The render loop reads immutable settings; configuration and profile writes no longer hold the render state lock during file I/O. Periodic performance reporting runs in the background. Benchmark tools distinguish actual background composition from WGC activity and reject incomplete or inconsistent comparisons. Settings remain at schema 21; preset formats and capture support are unchanged.

## 0.3.4 - 2026-10-26

- 安装更新、卸载与独立修复共用进程检查：按完整 EXE 路径核实目标，控制中心先保存快捷键草稿及待提交设置并退出，再关闭 Host；其他目录的同名便携实例不受影响。
- 保存失败或结果不明时中止维护并保留修改。控制中心和 Host 各共享 10 秒正常退出期限；仅已确认保存的控制中心和超时 Host 可强制结束，并在 3 秒内确认退出。旧控制中心无法正常退出时仍需手动退出。
- 用跨 Windows 会话的维护事件防止并行安装、卸载及修复，并阻止正式安装目录内的新版 Host、控制中心在维护期间启动；辅助进程持有句柄直到退出，避免协调者崩溃后过早解除保护。
- 在覆盖文件、身份变更和回滚前复检进程；卸载先固定当前辅助脚本，兼容文件尚未提交的失败升级。错误时保留恢复材料，成功安装后先释放维护状态，再执行控制中心启动选项。
- 增加仅供安装器使用的配置初始化入口，严格限制管理员、正式目录、维护状态和独立参数；复用原子保存，保留现有配置，不启动窗口、GPU 或 IPC。
- 同步双语说明、进程与控制中心回归，以及 Full／Slim 构建目录校验。配置保持 schema 21，用户数据保留规则不变。

Updates, uninstall and standalone repairs now share exact-path process checks. Control Center saves hotkey drafts and pending settings before exiting,
then Host closes. Failed or unconfirmed saves stop maintenance. Each application type shares a 10-second graceful deadline; only a Control Center
that acknowledged saving, or a timed-out Host, may be terminated, followed by up to 3 seconds to confirm exit. Legacy Control Centers require manual exit if normal close fails.
A cross-session maintenance event serializes operations and blocks new installed application launches; worker leases preserve protection if the coordinator crashes.
File/identity operations and recovery recheck processes, and uninstall freezes current helpers before rollback. The restricted installer-only configuration entry
preserves existing configuration without starting UI, GPU or IPC. Schema 21 and data retention are unchanged; Portable instances in other directories are unaffected.

验证边界：真实隔离子进程、原生 Inno 事件生命周期和自动化回归不替代 AppX、证书、Program Files 覆盖及完整卸载验收。
这些机器级故障恢复与跨会话验收仍待隔离管理员环境完成，详见[维护流程验证记录](docs/validation/installer-maintenance-20261026.md)。
Machine-level AppX, certificate, real installation/uninstall and cross-session acceptance remain outstanding; automated and isolated process tests do not replace them.

## 0.3.3 - 2026-10-25

- 将“程序规则”提升为顶部独立页签，位于“快捷键”和“系统”之间，所有页面均可直接进入；移除系统页旧入口和规则页返回按钮。
- 六个页签按当前字体测量文字宽度，并随语言、DPI 和窗口大小重新布局；规则页统一 24 逻辑像素边距，保持 860×600 最小客户区。
- 统一导航创建顺序、键盘分组、字体和选中状态，保留快捷键录制结束、显示状态轮询和异步进程刷新流程。配置保持 schema 21，自动停用行为不变。
- 同步中英文说明，扩展中英文、96 / 144 / 192 DPI、最小与默认窗口的原生界面回归，并验证真实 Host 连接后的规则编辑和命中展示。

**Program rules** is now a top-level tab between **Hotkeys** and **System**, accessible from every page. The old System entry and Back button are removed. Navigation sizes itself to translated text and responds to DPI and window changes; the rules page uses consistent 24-logical-pixel margins while retaining the 860×600 minimum client area. Keyboard grouping, exclusive selection and existing page lifecycles are preserved. Schema 21 and automatic suppression behavior are unchanged. Bilingual documentation, native UI layout coverage and live Host editing checks are updated.

## 0.3.2 - 2026-10-24

- 控制中心“系统”页新增程序规则，支持选择正在运行的程序或浏览 EXE，按完整路径或文件名匹配，并可启用、停用和删除规则；默认关闭、空名单。
- 指定程序运行时自动停用桌面和 OBS 特效并停止背景采集，所有匹配实例退出后按最新设置恢复；最小化、切换前台或驻留托盘不会提前恢复，关闭控制中心不影响检测。
- 自动停用独立于手动暂停和特效开关；立即清空粒子、拖尾和按压状态，OBS 保持连接并输出透明画面，恢复后从新输入开始。
- 进程检测限定当前登录会话，连续两次成功扫描无匹配才恢复；检测异常保留上次有效判断，路径查询失败不扩大匹配范围，旧名单的异步结果不会生效。
- 主配置升级为 schema 21，旧配置迁移为空名单；规则保存在本机，不随特效预设切换，也不会被“重置特效”清除。同步中英文界面、使用说明和验证记录。

Program rules are available under **System → Program rules…**. Add a running program or browse for an EXE, match by full path or file name, and manage individual rules. The feature defaults to off with an empty list. While a matching process is alive, desktop / OBS effects and background capture stop; after all matching instances exit, the latest user settings are restored. Manual pause remains independent, OBS stays connected with transparent output, and detection continues without Control Center. Configuration schema 21 preserves these machine-local rules across effect presets and effect resets.

## 0.3.1 - 2026-10-14

- 卸载器在任何挂起安装回滚或资源清理前只读检查运行实例；Host 或控制中心仍运行时提示先退出并中止卸载，不自动结束进程。
- 按完整安装路径区分进程，忽略已核实的其他目录实例；无法核实进程路径或查询失败时停止卸载，避免绕过检查。
- 修复回滚失败后 Inno 继续删除暂存文件和卸载入口、却返回成功的问题；恢复脚本缺失、无法启动、返回错误或仍残留恢复日志时真正中止并保留恢复材料。
- 将完整卸载的进程检查移到卸载日志写入前，增加只读检查入口，并兼容暂存及正式目录中的检查脚本选择。
- 同步中英文退出提示和卸载说明；新增进程检查独立运行，安装器契约保留全部断言并使用适合 CI 签名与恢复夹具的执行上限。

## 0.3.0 - 2026-10-14

- 修复回滚目录权限继承，恢复管理员和 SYSTEM 对已有及后续子目录、文件的访问，同时保留普通用户只读规则。
- 恢复 schema 3 挂起安装时使用当前安装器携带的脚本，避免旧版本脚本再次触发权限缺陷。
- 成功升级后归档尚未开始资源清理的旧卸载日志，保留原始内容与权限；已经进入清理的日志仍需完成恢复，损坏状态不会被覆盖。
- 增加 0.2.20 失败升级和旧卸载日志的源码修复入口，并扩展身份恢复、清理中断重试和真实 NTFS 权限回归检查。
- ACL 回归测试区分 CI 管理员身份、普通用户 SID，以及显式和继承权限；继续检查权限继承和普通用户不可写，避免管理员环境误判。

## 0.2.20 - 2026-10-11

- 签名器和运行时统一使用完整证书名称比较，兼容同一名称的 UTF8String/PrintableString 编码，仍拒绝额外字段和其他 Publisher。
- 区分证书有效期、代码签名用途及查询错误；无边框信任日志增加检查阶段和原因，保留原始状态及 HRESULT。
- 允许核对历史包签名和受保护状态后修复缺失或过期的旧公钥；卸载允许公钥已不存在，仍严格核对本实例所有权。
- 修复或升级注销旧包前，以独立新证书准备旧版本回滚包；失败后恢复旧文件、数据和匹配的新证书状态。新挂起事务为 schema 3，正式状态保持 schema 2，支持恢复与清理中断后重试。
- 成功安装后将安装日志归档到 `data`，问题反馈提示可上传安装日志、运行日志和截图。
- Windows 11 无边框授权、实际画面及真实过期证书回滚矩阵仍待隔离环境验收。

## 0.2.19 - 2026-09-20

- 默认启用输入健康、路由、前台与覆盖窗口诊断，关联模拟采样、调度原因和逐显示会话的 Present；输入活动按秒汇总，窗口最多每 250 ms 观察，空闲保留 10 秒心跳。
- 保留 Raw Input 读取失败阶段、错误码及取消来源；显示会话使用独立实例编号，避免窗口句柄复用导致计数增量错误，正常退出刷新最后一条诊断。
- 补充运行时日志判读和 Issue #2 复现步骤；Issue #1、#2 仍需用户故障现场数据确认，不将诊断增强表述为问题已修复。
- 控制中心完整状态读取移至后台并校验异步结果版本，保留诊断详情阅读位置。
- 控制中心仅回填变化的控件，显示器与预设列表按内容更新，减少重复重绘并保留正在编辑的颜色和滑块。
- 安装、用户注册和卸载共享状态序列化、摘要、字节配对和账本解析；打包与跨版本恢复同步携带公共模块，并校验历史状态摘要兼容性。
- 主显示器输出协商、色彩刷新和有限重试移入独立运行模块；主循环保留安全执行时机，WGC 停止顺序和失败关闭行为保持一致。
- 特效字段注册表接管普通字段的必填读取，保留原有错误顺序、类型约束、主题色归一化和拖尾寿命联动。

## 0.2.18 - 2026-09-17

- 显示页状态查询与解析移到后台，合并重复请求、丢弃失效结果，减少界面线程等待；完整刷新保留配置一致性校验。
- 集中管理 Host 的 WGC 重试身份与待处理状态，主副显示器共用有限输出重试预算并保留溢出保护。
- 特效配置使用统一字段注册表驱动允许字段、补丁赋值和 JSON 输出，保留参数联动及历史别名边界。
- 32 个滑块与 86 个页面控件使用统一描述表，复用创建、数值回填、字体和页面显隐逻辑。
- 副显示器捕获、恢复和渲染移入独立模块，主副显示器复用同一视觉配置映射。
- Host 控制面与桌面运行时的公共实现改为共享构建目标，应用和对应测试复用同一源码清单及依赖。
- 文档检查覆盖当前路线图并自动发现历史快照，检查其中的本地链接与标题锚点。
- 拆出 Host 显示运行时快照组装与输出协商诊断，保持渲染线程状态所有权、日志字段及 IPC 发布顺序。
- 按职责拆分控制中心布局、显示状态页面，以及 Host 启动选项和性能样本转换；应用与界面测试共用同一
  控制中心实现库，减少重复源码清单与编译配置维护。现有功能、配置和渲染行为保持不变。
- Windows CI 新增现有自动测试、WARP 与文档检查，保留独立的三档 SDK 编译检查，并归档测试报告。
- 精简当前路线图并保留完整历史快照，补充中英文开发指南的模块入口与验证方式。
- 主配置保持 schema 20，IPC 命令和特效预设格式保持兼容，现有配置无需迁移。

## 0.2.17 - 2026-09-16

- 系统页新增“打开日志目录”，可直接在资源管理器中查看日志；清理操作汇总 Host 和控制中心日志结果，
  Host 未连接时仍可清理控制中心日志。
- 共用日志写入器记录写入、轮转、锁等待和维护失败及恢复；跨进程协调追加、轮转和清理，限制单条记录大小，
  降低遗留备份清理频率，避免轮转失败时日志无限增长。
- 控制中心记录启动/退出、连接、操作结果和 IPC 耗时，合并重复轮询错误；Host 记录配置变更来源、前后值、
  代次和错误，超大差异只省略超限内容，保留操作结果。
- Host 补齐退出原因、退出码、运行时长和清理前事件；性能窗口保留最慢帧的同帧上下文，
  并每十秒采样进程内存、句柄和日志阶段耗时，空闲窗口仍可观察资源趋势。
- 主配置保持 schema 20，支持日志保持 schema 2，现有配置与特效预设无需迁移。

## 0.2.15 - 2026-09-14

- 使用 Visual Studio 2026 与 Windows SDK `10.0.28000.0`（补丁版 `28000.2526`）重新构建发行包。
  Full 与 Slim 的 C++/WinRT 编译探测、Release 构建及现有测试通过。
- 录屏兼容模式继续面向 Windows 11 26H2 及以后，保留实际 WGC 能力检查与回退。
  本次更新不改变捕获或渲染逻辑，26H2／OBS 实机录制组合仍待验收。

## 0.2.14 - 2026-09-14

- 录屏兼容测试模式改为 Windows 11 26H2 及以后，最低 OS build 从 `28000` 调整为 `26300`。
  同步中英文界面提示、Host 拒绝信息与使用文档；继续按实际 WGC Session 能力探测和回退，
  版本门槛放行不代表外部录屏兼容性已通过验收。

## 0.2.13 - 2026-09-13

### 新增

- Control Center 支持简体中文与英文。“系统 → 系统行为 → 界面语言”可选择跟随系统、简体中文或 English，
  立即生效，无需重启；Host 未启动、断开或版本不兼容时仍可切换。
- 默认跟随 Windows 当前用户的显示语言：中文使用简体中文，其余语言使用英文。五个页面、高级子页面、
  托盘菜单、应用确认弹窗、动态状态和已知错误说明均支持双语，原始诊断信息和用户自定义名称保持原值。

### 保存与兼容性

- 语言偏好独立保存到 `BAFX.ControlCenter.language`：便携版位于程序目录，安装版位于 `data` 目录。
  重启后保留选择，“重置默认”保留语言偏好；保存失败保持原选择，不覆盖已有偏好。
- 切换语言保留当前页面、显示器、预设、输入内容和快捷键草稿；不发送 Host 配置写入请求。
  内置预设翻译仅影响显示，内部名称、主配置 schema 20、IPC 协议和特效预设格式保持不变。

### 界面与文档

- 系统页将日志清理移入“版本与维护”；页签均分可用宽度，调整英文标签、预设按钮与状态区，
  保留 `860 × 600` 最小逻辑客户区。
- 更新中英文 README 的语言入口和偏好文件说明。发行包不携带本机语言偏好。

## 0.2.12 - 2026-09-10

### 修复

- 证书和 Package 信任校验限定在无边框 WGC 请求路径。证书过期、缺失或签名不匹配时，Host 仍可启动，
  只有无边框 WGC 回退到 FX-only。
- Control Center 不再因为目标机证书过期而阻止安装版 Host 启动；安装状态页会提示无边框 WGC 的回退结果。

### 发布验证

- Full `release-verify` 通过 `45/45`，Slim `slim-release-verify` 通过 `44/44`。
- Full 安装器候选完成未签名 Sparse 模板、原生签名器、Inno Setup 和 PE 静态依赖检查。
- Windows 11 目标硬件上的无边框授权、DWM 最终像素和真实用户授权仍未验收，本版本不新增相关硬件声明。

## 0.2.11 - 2026-09-04

### 新增

- Control Center 的“系统 > 版本与更新”新增常驻可用的“打开项目仓库”按钮和 Star 提示；按钮始终
  打开固定的官方项目仓库，不依赖更新检查结果或网络响应中的跳转地址。

### 同步

- 同步 Unity 重建工程更新后的材质、Shader、审计文档和基线图清单；原生渲染已符合更新后的材质队列、
  背面剔除和深度语义，不需要改变运行时绘制逻辑。
- 产品版本提升到 0.2.11，主配置继续使用 schema 20，现有配置、快捷键、显示器 override 和
  effects-only `fx-profiles` 无需迁移。

### 发布验证

- 本地 Full `release-verify` 已通过 `45/45`，总测试时间 `114.64 s`；Slim
  `slim-release-verify` 已通过 `44/44`，总测试时间 `92.17 s`。
- 最终 Portable 候选的 144 DPI 整窗捕获确认仓库按钮与 Star 提示完整、启用且没有重叠。Full 便携
  ZIP、ZIP 哈希、安装器和安装器哈希四个候选资产已生成并通过本地校验。
- Windows SDK `10.0.19041.0`、`10.0.22621.0`、`10.0.26100.0` 三档 CI 均已通过。正式版本使用
  annotated tag，只上传上述 Full 四资产，并在发布后按相同文件名回下载复核哈希。

## 0.2.10 - 2026-09-04

### 新增

- Control Center 新增“快捷键”页，可录制、清除、整组保存和重试暂停／恢复、切换常驻拖尾、
  下一个特效预设、退出 Host 四项全局快捷键；四项默认均未绑定。
- Host 使用 `RegisterHotKey`/`WM_HOTKEY` 并附加 `MOD_NOREPEAT`。支持单个非修饰主键及
  Ctrl/Alt/Shift/Win 加一个主键，不区分左右修饰键；重复组合、多普通键、仅修饰键和 F12 被拒绝。
- 录制期间保留旧注册但不执行动作，候选只进入草稿；失焦、取消、30 秒总时限或连续 5 秒未续期会
  自动结束。启动时被系统或其他软件占用的已保存组合可在页面查看 Win32 错误并重试注册。
- 快捷键页将动作、绑定、注册状态和录制操作分列显示，修复状态文本与按钮重叠、操作按钮拥挤及
  未绑定状态重复显示。

### 保存、兼容性与升级

- `SetHotkeys` 按 Host generation 执行注册准备、原子配置写入、动作映射发布和旧注册清理。注册、代次
  冲突或写盘失败保持旧配置和旧注册；配置已写入但激活无法确认，或旧注册清理失败时，Control Center
  以 Host 保存状态为权威并提示重启。重试只处理已保存绑定，不改写配置。
- 产品版本提升到 0.2.10，主配置升级为 schema 20。字段完整的 schema 14 至 19 按固定链迁移；
  schema 19 迁移只补充四项空绑定，不删除现有主配置字段、显示器 override、`data` 目录或 effects-only
  `fx-profiles`。Control Center 的“重置默认”保留 Host 已保存的快捷键和当前暂停状态。
- 删除旧的 `Ctrl+Alt+F12`、`Ctrl+Shift+F12` 固定退出组合及 `GetAsyncKeyState` 轮询兜底。

### 诊断与发布合同

- 支持报告增加 `Hotkeys.StateScope=startup`、启动注册掩码、四项动作的注册结果/Win32 错误和清理错误；
  `Exit.PollingFallback=disabled` 明确旧退出轮询未启用。该组字段是 Host 启动快照，不是报告导出时的
  实时快捷键状态。
- 正式 GitHub Release 只提供 Full 便携 ZIP、ZIP 哈希、安装器和安装器哈希四个资产；Slim 仅保留
  源码构建和本地验证，不生成或上传预编译 Release 资产。

### 发布验证

- 本地 Full `release-verify` 已通过 `45/45`，总测试时间 `104.08 s`；Slim
  `slim-release-verify` 已通过 `44/44`，总测试时间 `110.87 s`。
- 用户已确认快捷键设置和使用正常；最终 Portable 候选的 144 DPI 整窗捕获确认调整后的快捷键页无
  控件重叠。Full 便携 ZIP、ZIP 哈希、安装器和安装器哈希四个候选资产已生成并通过本地校验。
- Windows SDK `10.0.19041.0`、`10.0.22621.0`、`10.0.26100.0` 三档 CI 均已通过。正式版本
  使用 annotated tag，只上传上述 Full 四资产，并在发布后按相同文件名回下载复核哈希。

## 0.2.9 - 2026-09-04

### 修复

- 修复 0.2.3 起 Spout2 FX-only 输出使用共享峰值 SDR rolloff，导致 OBS 中圆盘、Bloom、圆环、
  碎片和拖尾明显变暗或量化丢失的问题。发送端恢复 0.2.2 的逐通道 sRGB 编码；完整与核心性能
  路径使用相同映射。

### 兼容性与升级

- Spout2 输出合同升级为 `bgra8-srgb-extended-premultiplied-fx-only-v6`。Cross2 coverage、纯加法层
  Alpha 步进和 BGRA8 扩展预乘语义不变；OBS 继续使用 `Premultiplied Alpha`、`Default`、`Normal`，
  已正确配置的场景和来源无需迁移。
- 产品版本提升到 0.2.9，主配置 schema 保持 19；现有主配置、显示器 override、`data` 目录和
  effects-only Profile 不需要迁移。

### 发布验证

- 本地 Full `release-verify` 已通过 `44/44`，Slim `slim-release-verify` 已通过 `43/43`；OBS
  `FixedComposite` 与 `DynamicLifecycle` 实机证据均通过。
- Windows SDK `10.0.19041.0`、`10.0.22621.0`、`10.0.26100.0` 三档 CI 均已通过。Full 便携 ZIP、
  ZIP 哈希、安装器和安装器哈希四个发布资产已生成并通过本地校验；Slim 只用于
  源码验证，不生成或上传发布资产。

## 0.2.8 - 2026-09-01

### 新增

- Control Center 通知区域菜单新增动态“暂停特效”/“恢复特效”入口。打开菜单前会刷新 Host 状态；
  Host 断开时该项置灰，原有“打开控制中心”和“退出控制中心”保持不变。
- 托盘入口复用现有 `Pause`/`Resume` IPC，不增加配置字段，也不持久化暂停状态。

### 兼容性与产品边界

- 产品版本提升到 0.2.8，主配置 schema 保持 19；现有主配置、显示器 override、`data` 目录和
  effects-only Profile 不需要迁移。
- Active-FX ROI 在本版及后续版本继续默认关闭。4K 170 Hz schema 4 晋级证据保持 `Not Run`，只阻塞
  整机性能、功耗、输入延迟声明和独立的 Differential Bloom ROI 实验里程碑，不阻塞本次普通体验更新。

### 工程维护与发布验证

- ROI 测试复用公共夹具并合并重复覆盖；非发布诊断报告测试改为显式
  `BAFX_ENABLE_ROI_DIAGNOSTIC_TESTS=ON` 才注册。六个测试文件合计 `205` 行新增、`804` 行删除，
  默认发布门只保留产品合同。
- 本地 Full `release-verify` 已通过 `44/44`，Slim `slim-release-verify` 已通过 `43/43`；通知区域菜单
  完整人工验收和 Windows SDK `10.0.19041.0`、`10.0.22621.0`、`10.0.26100.0` CI 均已通过。
- Full 便携 ZIP、ZIP 哈希、安装器和安装器哈希四个发布资产已生成并通过本地校验；Slim 只用于源码
  验证，不生成或上传发布资产。

## 0.2.7 - 2026-08-31

### 优化

- Active-FX ROI 从 Bloom 首级扩展到完整金字塔。规划器为 prefilter、每级 downsample/upsample 和
  resolve 生成独立矩形，同时保留全屏参考路径的 mip 数、UV、奇数尺寸、border mode 和 pixel-center
  phase；down/up 使用实际 scissor。
- 每个实际 down/up 目标记录初始化、上一写入矩形、全屏写入状态和最后 writer。首次进入、全屏转 ROI、
  resize 或资源恢复时执行完整预热清理；稳态矩形移动或 writer 改变时通过
  `ID3D11DeviceContext1::ClearView` 清理上一写入区域，同一 writer 连续覆盖相同矩形时跳过冗余清理。
  primary 与 recording-rebuild 分别记账，但共享物理资源的写入状态只有一份。
- ROI 按帧执行全有或全无：pass 计划、Context1、资源身份、相位或状态任一无效时，整条 Bloom 在同一帧
  回退全屏，不混用局部与全屏 pass。
- 满足 `RoiPyramid + Applied`、非预热、无背景且最终输出矩形逐字段一致的 steady primary 帧，会只清理
  和绘制当前与上一帧视觉范围的并集，再以 `Present1` dirty rect 发布。选择器拒绝任何不完整合同；局部
  输出后若 Present 失败，不会错误退回 full Present，而是重置 ROI 状态并在下一帧完整重建。
- `GetDisplayState` 升级为严格 schema 4，新增 `roi-pyramid` 路径，并分别报告 prefilter、downsample、
  upsample、resolve 的 full/candidate/drawn/cleared 像素。Control Center 与支持日志同步消费同一合同。

### 兼容性与升级

- 源码产品版本提升到 0.2.7；主配置 schema 保持 19，`performance.activeFxRoiEnabled` 继续默认
  `false`，不增加第二个 ROI 开关或配置迁移。现有配置、显示器 override、effects-only Profile 和
  渲染协议均不重写。
- `GetDisplayState` schema 4 不提供 schema 3 兼容层；混合版本继续由 `GetState.productVersion`
  fail-closed 设置门拒绝写入，Host 启动和关闭入口保持可用。

### 验证与发布状态

- WARP 已覆盖完整金字塔、FP16/BGRA8 最终输出、MRT/录制完整输出、移动视觉范围和局部输出外哨兵，
  Full `release-verify` 为 `45/45`，Slim `slim-release-verify` 为 `44/44`。这些确定性结果不替代真实
  DWM、功耗、输入延迟或跨硬件证据。
- 旧 capture schema 3 / report schema 2 的 RTX 4060、4K 170 Hz、SDR 20-run 继续保留为当时 revision 的
  `FAIL`，不会用新规则追溯改判。复核表明 CPU FrameTotal 与 PresentCall 四项是同一 API 阻塞的重复
  观察，且固定场景禁用 Raw Input；正式 report schema 4 因此把它们保留为非阻塞 advisory，FPS、GPU
  command、pending、错误、ROI 收益和 dirty Present 覆盖继续是硬门。
- 当前实现的 schema 4 正式硬件采集尚未完成。2026-08-31 的短矩阵在首个 run 后因实际输出为
  `2560x1440 @ 165.003 Hz`、不满足预注册的 `3840x2160 @ 170 Hz` 合同而 fail-closed。ROI 保持默认关闭
  且不作整机性能声明；该晋级证据不阻塞 0.2.7 的普通发布，但继续阻塞性能宣传。0.2.7 发布时还把它
  列为默认启用的前置条件；2026-09-01 的后续产品决定改为所有版本均默认关闭，不再安排默认启用。

### 支持边界

- 默认 `background-aware` 的 Differential Bloom、WGC、Spout2 格式转换、recording-rebuild 最终输出和
  所有 fallback 仍完整输出并使用普通 Present。受限 dirty Present 只属于验证后的 steady pure-FX
  primary，不等于桌面捕获 ROI、全交换链局部化或普遍录屏支持。
- ROI 继续是默认关闭的实验项。AMD、Intel、HDR、Windows 11、多显示器和跨适配器硬件矩阵在真实
  执行前保持 `Not Run`，不能由 WARP、计数器或 RTX 4060 的单机结果外推。0.2.7 发布时原计划由
  0.2.8 承接 Differential Bloom ROI；2026-09-01 已将其顺延为版本未定的独立实验里程碑，仍须在
  新的性能晋级合同通过后另行开发。

## 0.2.6 - 未发布（2026-08-24 性能门禁失败）

### 新增

- Active-FX ROI 的 Bloom 首级目标新增真实局部清理状态机。首次进入 ROI 或从全屏切回 ROI 时先执行
  一次完整清理并报告预热帧；稳态通过 `ID3D11DeviceContext1::ClearView` 清理上一写入矩形，再以
  scissor 绘制当前矩形，避免 `ClearRenderTargetView` 的全资源清理抵消首级收益。
- ROI 使用内部自适应门：首级实际 scissor 面积不超过 50% 时进入，已进入后超过 65% 才退出；触边、
  Bloom 关闭、core 模式、背景差分、无有效计划和其他正确性门始终优先。Context1 不可用或渲染状态
  异常时，同帧回退完整全屏路径。
- `GetDisplayState` 升级为严格 schema 3。每个显示会话新增近 5 秒的 Active-FX ROI 不可变快照，分别
  报告 primary 与 recording-rebuild 的实际路径、决策原因、帧数、像素、矩形、guard/phase 和分阶段
  GPU p50/p95；快照每 500 ms 发布，不让 IPC 在逐帧路径获取互斥体。
- Control Center 的开关改名为“启用自适应 Active-FX ROI（实验）”，并为选中显示器增加工程面板。
  页面可见时每秒刷新，超过 3 秒标记为 stale；IPC 异常只影响诊断显示，不会改写配置或影响 Host。
- GPU 时间戳遥测拆分 primary 与 recording-rebuild 两条路径的 Prefilter、Pyramid 和 FinalComposite，
  同时保留既有 Bloom 总耗时；查询继续异步、非阻塞，不等待也不强制 `Flush`。
- 增加 Active-FX ROI 专用 A/B 采集与报告合同：同一 EXE、同一场景、schema 19 配置仅切换 ROI 开关，
  固定执行 5 个 ABBA 块、20 次采集，并按发布门槛判定结果。

### 兼容性与升级

- 产品版本提升到 0.2.6；主配置 schema 保持 19，`performance.activeFxRoiEnabled` 仍默认关闭。
  现有配置、显示器 override、effects-only Profile 和渲染协议均不迁移、不重写。
- `GetDisplayState` schema 3 是有意的破坏性协议更新，不提供 schema 2 兼容层；Host 与 Control Center
  必须使用同一产品版本。`GetState.productVersion` 的混合版本 fail-closed 设置门保持不变。

### 支持边界

- 本轮只局部化纯特效 Bloom 首级预滤波，以及需要执行时的录制/Spout2 纯特效重建首级。
  默认 `background-aware` 的 primary Differential Bloom、完整 Bloom down/up/resolve、最终合成、
  WGC、Spout2 格式转换、交换链与 Present 仍为全屏。
- 工程面板中的像素处理比例只描述首级工作量，不等于 GPU 或端到端性能节省。RTX 4060 4K SDR
  A/B 门槛通过前不发布性能声明；AMD、Intel、HDR、Windows 11、多显示器和跨适配器 ROI 矩阵保持
  `Not Run`。

## 0.2.5 - 2026-08-24

### 新增

- Host、Control Center、Windows 文件版本和安装状态改用同一份生成的产品版本来源。`GetState`
  新增 `productVersion`，Control Center 的窗口标题和系统页会同时显示自身版本、Host 版本、安装状态
  与最近一次手动查询到的最新公开版本。
- 系统页新增手动“检查更新”和“打开 Release”。程序不会在启动、连接 Host 或托盘恢复时自动联网，
  也不会自动下载或执行任何资产；Release 按钮只打开固定的
  `https://github.com/CialloKing/ba-click-fx-desktop/releases/latest` 官方页面。

### 兼容性与升级

- Control Center 只有在 Host `productVersion` 与自身版本完全一致时才开放设置写入。版本缺失、格式错误
  或不一致时会禁用设置控件，但仍保留 Host 启动和关闭入口，便于完成升级或恢复。
- 系统页把有效且版本一致的安装状态（包括从有效备份成功恢复）显示为“安装版”，主状态与备份均
  不存在时显示为“便携版”；状态损坏、产品/Package 版本冲突或只完成部分升级时显示
  “安装状态异常”，不会伪装成便携版。
- 配置 schema 保持为 19，特效 Profile 仍是 effects-only 独立 JSON。升级不迁移、不重置主配置、
  自定义 Profile、显示器 override、日志或其他 `data` 数据。旧 Control Center 没有本版检查入口，
  首次升级到 0.2.5 仍需用户从官方 Release 页面手动下载安装包或便携包。

### 优化

- Host 渲染循环改用只含配置、配置代次、暂停和退出状态的轻量快照，不再每帧
  复制特效 Profile 目录或序列化所有候选项来匹配活动 Profile；`GetState` 的完整
  Profile 状态保持不变。

### 修复

- Control Center 的单实例恢复改用固定窗口类名，不再依赖会随产品版本变化的窗口标题。

## 0.2.4 - 2026-08-23

### 新增

- 新增中心圆盘、圆环、点击碎片、拖尾碎片、拖尾线和 Bloom 六个独立分层开关；关闭 Bloom 时
  直接旁路整条 Bloom 金字塔，保留未关闭的直接材质层。
- 新增 Host-owned、effects-only 特效 Profile。Control Center 提供四个内置预设，并支持按名称
  保存、应用、覆盖和删除自定义预设；每个自定义项使用独立原子 JSON 文件保存。

### 优化

- 新增默认关闭的实验性 Active-FX ROI。当前只裁剪纯特效 Bloom 的首级预滤波；边界、面积或
  计划不满足约束时自动回退全屏路径，后续 Bloom、最终合成、WGC 与 Spout2 合同保持不变。

### 支持边界

- Active-FX ROI 尚未扩大硬件支持范围。真实 GPU 性能、边界像素、HDR、多显示器和跨适配器矩阵
  在完成硬件验收前仍为实验项或 `Not Run`。

## 0.2.3 - 2026-08-23

### 优化

- `match-display` 现在使用目标显示器报告的精确刷新率分数限制提交节拍；刷新率缺失或无效时
  保守回退到 60 FPS。新增 `unlimited` 帧率策略，显式保留此前不设置额外帧周期的行为。
- 启用空闲资源优化时，Spout2 在特效结束并提交透明清屏帧后停止完整 FX/Bloom 渲染，改用
  低频纹理心跳维持发送者生命周期，降低 OBS 空闲输出的 GPU 占用。

### 修复

- 修复 Spout2/OBS 把独立 Bloom 做 sRGB 提亮后直接叠加到编码游戏画面，导致光晕暗部被放大、
  中心高光过早削顶的问题。v5 输出改用保色相 SDR rolloff，并保留 v4 的扩展预乘 Alpha 合同。

## 0.2.2 - 2026-08-21

### 修复

- 修复 Host 启动前已经连接 HDMI 采集卡时，采集端的活动 DisplayConfig source 没有
  `HMONITOR`，导致全局拓扑为 `incomplete / ERROR_NOT_FOUND`，内置主屏的 SDR white
  查询被一并阻断，WGC 虽持续取得帧但背景无法参与合成的问题。
- 新增逐显示器的颜色路径完整性门。采集端等无法映射到桌面显示器的独立路径仍保留全局
  `incomplete` 诊断，但不再污染证据完整的内置屏颜色状态。
- 无法归属到具体 source、source 身份不完整或缺少物理 target 时继续 fail-closed，避免在
  HDR、克隆显示或真实不完整路径中误用颜色状态。

### 验证与支持边界

- 已在笔记本内置屏加 HDMI 采集卡的真实冷启动场景确认：全局拓扑保持
  `incomplete / ERROR_NOT_FOUND` 时，内屏仍取得 fresh SDR 颜色快照，WGC 帧和背景合成帧
  持续推进，无需重新热插拔采集卡。
- 本补丁不扩大单主屏 SDR 支持合同。多显示器、HDR/Advanced Color、混合 DPI/刷新率、
  跨适配器和完整热插拔矩阵仍为实验项或 `Not Run`。

## 0.2.1 - 2026-08-21

### 修复

- 修复笔记本内置屏幕使用 `background-aware` 时，HDMI 采集卡引起显示拓扑变化后
  WGC 会话停止但背景捕获没有重启，画面长期回退为 FX-only 的问题。
- 新增一次性、5 秒有界的显示拓扑恢复门，兼容 Win32 拓扑通知与 WGC
  `session-stopped` 的两种到达顺序。恢复只在硬件渲染、配置仍请求背景捕获、
  WGC 允许重启且显示器供电可用时发生。
- 新增 `WGC.DisplayTopologyRecovery.Requested` 结构化日志，记录恢复原因、重试令牌、
  拓扑状态与恢复窗口，便于后续硬件验收。

### 支持边界

- 本补丁仅恢复 HDMI 拓扑变化后的内置主屏 WGC 背景捕获，不扩大 0.2.0 的
  单主屏 SDR 支持合同。多显示器、混合 DPI/刷新率、跨适配器和完整热插拔矩阵
  仍为实验项或 `Not Run`。

## 0.2.0 - 2026-08-21

0.2.0 是首个不带 prerelease 后缀的正式版本。公共版本号从本版起严格使用
`MAJOR.MINOR.PATCH`；Windows 文件和 Package Identity 版本使用对应的
`MAJOR.MINOR.PATCH.0`。

### 当前能力

- Windows 10/11 x64、单主屏 SDR 下的原生点击、拖尾、圆环、碎片和 Bloom 特效。
- `background-aware`、`recording-compatible`、`light-background` 三种渲染模式，以及低配 `core` 模式。
- Host 与原生 Win32 Control Center 的本地配置、暂停/恢复、主题色、逐屏状态、帧率策略和日志清理。
- 标准版 Spout2/OBS v4 透明扩展预乘输出；Slim 版移除 Spout2 依赖和控制项，保留核心特效。
- 便携 ZIP 和目标机自签名单文件安装器；安装器支持安装、升级、卸载和保留 `data` 配置目录。

### 支持边界

- 正式测试范围是 Windows 10/11 x64、单主屏、SDR。便携版没有 Package Identity，不能承诺无边框 WGC。
- HDR、Advanced Color、多显示器、混合 DPI/刷新率、跨适配器、真实 device lost、ROI、外部录屏兼容性和
  Session-local WGC 仍是实验项或 `Not Run`，不属于 0.2.0 支持声明。
- `recording-compatible` 是用户主动选择的测试入口。Windows build `>=28000` 才允许尝试，失败时按
  `SessionLocalExclusion -> LegacyGlobalExclusion -> FxOnly` 回退；这不等于 Session-local WGC 已通过验收。

### 安装与升级

- 从 Alpha 版本升级时保留现有配置和 `data` 目录；配置 schema 不匹配继续采用当前安全回退策略，不覆盖原文件。
- 安装器使用目标机自签名证书，Windows SmartScreen 可能显示 `Unknown Publisher`。这是预期行为，Release 不提供
  可单独安装的证书、MSIX、私钥或 SDK 工具。
