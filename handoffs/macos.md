# macOS 交接记录

## DS-008 / DS-029 P2 USB 基线连续性复核（2026-12-20）

- 基线与范围：分支 `codex/macos-usb-baseline`，基线 `d082f83`；仅修改 macOS USB coordinator、删除后运行时刷新、对应 XCTest、本平台清单与交接。不改协议、schema、版本、Windows、USBMonitor 架构或真实硬件路径。
- 存在性根因：`USBMonitor` 在离线显示器删除后按设计不重启并保留 `lastPresence`，但 `reloadRuntimeAfterDisplayDeletion()` 调用 `LocalUSBSwitchCoordinator.updateConfiguration`，无条件清空 `baselinePresence` 和 `lastWakeAtMs`。因此下一条真实相反 presence 通知会被误当作初始基线吞掉；同时删除这种纯映射变化会意外打断网络 `wake_display` 与 USB 接入的 2 秒唤醒合并窗口。
- 最小修复：新增仅供删除映射刷新使用的 `refreshDisplayMappingsPreservingUSBState`。它始终采用最新显示器映射，并且只有 USB enabled、learning、safeState 三个执行门均未变化时才保留 presence/唤醒窗口；删除导致启用状态变化时仍重置。协同唤醒开关或配置有效性不是 USB presence 触发条件，不因此丢弃基线。普通 reload、触发设备变更、禁用/启用、学习和安全状态仍走既有完整 `updateConfiguration`，没有全局取消重置。
- 异步审查：删除确认 sheet 返回后会重新校验删除资格；原子保存成功才同步调用 `onDisplayDeleted`，失败先进入配置安全状态且不执行删除回调。设置保存、sheet completion、删除回调与 USBMonitor presence 回调均串行落到主线程；任一先到事件使用当时一致配置，删除回调完成后事件使用已移除显示器的最新映射。触发设备学习/更换会 stop/start monitor 并走完整重置，重新检测不经过删除专用入口。
- 测试新增：已接入时删除离线显示器后拔出只按最新剩余映射切换一次；已离开时删除后接入只唤醒一次；删除本身零硬件副作用；重复通知幂等；被删显示器不进入请求；执行门变化和完整配置转换重新建基线；仅协同有效性变化保留 USB 基线；网络唤醒与 USB 接入继续在 2 秒内合并。测试只使用模拟时钟和 action sink。
- 验证边界：编辑前静态验收探针因缺少删除专用刷新按预期失败，修改后源码/测试合同探针通过，`git diff --check` 通过。主控在 Linux 临时目录补齐依赖后，协议和 USB 合同验证均通过。独立只读审核未发现阻断项。[PR #114 的 macOS CI](https://github.com/maizihk/SFlip/actions/runs/50580167692) 在 `895bd00` 上通过 322 项 XCTest、Debug 构建、`build-app.sh`、严格 codesign 和产物验证。未执行真实 USB、DDC、网络、唤醒或系统修改，GUI/实机项目保持待验。

## DS-055 双端统一发布 2.4.1（2026-09-17）

- 用户授权正式发布；基线 `main@d491be4`，协调分支 `codex/windows-release-2-4-1`。本次双端版本统一为 2.4.1（build 25），不修改协议、配置格式或运行时逻辑。
- macOS 修改 `Resources/Info.plist`、本平台清单及交接；共享 README 和发布说明由本次双端任务同步。新版包含已合并的 DS-050 / DS-051 登录启动和权限流程、DS-052 / DS-053 图标更新。
- 验证及交付：完整 XCTest、Debug/Release、严格签名和 DMG/ZIP 校验由发布 PR 的 macOS CI 执行；从成功的同一提交下载附件，核对归档摘要、包内版本后发布 [v2.4.1](https://github.com/maizihk/SFlip/releases/tag/v2.4.1)。最终 CI 和附件校验以该 PR 及 Release 记录为准。
- 本机为 Linux，无 Xcode；未执行真实权限、登录项、DDC、USB、网络探测或唤醒。既有实机待验项不改勾选，保持当前未公证分发及手动放行说明。

## DS-054 项目文档与协议 CI 触发一致性（2026-09-17）

- 基线 `main@0ee1fe3`，分支 `codex/macos-project-check-fixes`；开始时工作区干净，已快进同步确认远端无新增提交。DS-052 / DS-053 已由未合并的图标 PR #109 使用，本次保留其编号与修改。
- 原因：发布及产品改名后，清单首页版本和项目约束验签路径未同步；两个平台工作流的路径过滤未包含唯一生效规范 `PROTOCOL.md`。
- 修复：清单当前版本与现有 Info.plist 对齐为 2.4.0（build 24），验签目标对齐实际 `SFlip.app`；两份工作流仅增加 `PROTOCOL.md` 的 PR 触发路径。按用户要求将默认子 agent 模型 `gpt-5.6-sol`、推理强度 `low` 写入项目约束，用户另有说明时优先。
- 修改文件：`AGENTS.md`、`macOS/DEVELOPMENT_CHECKLIST.md`、`handoffs/macos.md`、`.github/workflows/macos.yml`、`.github/workflows/windows.yml`。不修改协议内容、应用实现、版本配置或 Windows 平台完成状态。
- 本地验证：工作流 YAML 1.2 解析和路径匹配检查通过，协议文件命中双端、平台目录各自命中；其余工作流配置保持不变。清单版本、应用产物名称与生产配置一致，`git diff --check` 通过。
- 提交与验证入口：实现提交 `3b8261e`；[PR #112](https://github.com/maizihk/SFlip/pull/112) 的双端检查记录各提交的完整验证状态。该实现提交的 macOS CI [35139558633](https://github.com/maizihk/SFlip/actions/runs/35139558633) 已通过 315 项 XCTest、Debug/Release、严格签名和 DMG/ZIP 验证；后续文档提交不改变已测应用代码及工作流，仍以对应提交的 PR 检查结果为准。
- 环境与实机边界：本机缺少 Xcode / MSBuild，双端原生测试与构建由 PR 的现有 CI 执行。未执行真实硬件、网络探测、权限或系统设置操作；既有实机待验项保持。

## 当前任务：DS-047 中英双语与本机语言选择

- 日期：2026-09-13；分支：`codex/windows-english-localization`；基线：`main@7aa467d`，跨端任务由协调端统一提交、推送和 PR。
- 原界面只含中文硬编码文字，且展示静态 let/缓存状态会阻止即时切换。新增 `Localization.swift`，以独立 UserDefaults 本机偏好解析 System/zh-Hans/en，精确模板分别接收参数；用户命名、协议字段、存储键、旧名称识别和 UDP 诊断分类保持稳定。
- 常规页选择默认跟随系统，中文系统选简体中文，其他选英文。语言修改仅重建同一 SettingsWindowController 的展示；保留内存配置、选中页/配置、DDC 样本和回调；读取/学习/检测期间禁用。菜单与媒体/USB/DDC 状态从模型或原模板重新生成，不执行 reloadSettings、检测、保存配置或硬件动作。
- 修改 Mac 目录：中央语言实现；`SettingsWindowController.swift`、`main.swift`、DDC/输入源/USB/媒体/协同展示与错误来源；Xcode 工程、`Info.plist`、en/zh-Hans `InfoPlist.strings`；`LocalizationTests.swift` 和既有 11 个测试文件的可恢复中文语言 fixture；本机清单及此交接文件。Windows 和共享文档由协调端负责。
- 静态确认：303 个界面/错误模板都有英文，无缺失调用键；新目录占位符匹配；剩余源码汉字只为兼容旧名称正则、稳定 UDP 日志/操作 tag，以及展示时再本地化的原状态模板。临时库存文件已删除。`git diff --check` 通过。
- 新测试覆盖系统语言/显式选择、缺失/未知偏好、全目录英文及占位符、含中文与 `{1}`/`%` 的用户名称原样保留、语言切换不改变序列化配置、动态标题更新、诊断分类跨语言稳定。初版代码 `9faa523`、PR [#104](https://github.com/maizihk/SFlip/pull/104) 的 macOS CI [run 34751479215](https://github.com/maizihk/SFlip/actions/runs/34751479215) 通过 297 项 XCTest（零失败）、Debug/Release 构建、严格签名校验及产物验证。
- arm64 测试包已下载：`macOS/outputs/english-9faa523/package/SFlip-macOS-arm64.dmg`（不提交）；artifact `10316206336`，SHA-256：`3bc18a5ed0fa05d29fe203bfc567237b454c3c988a478e1bbcae35007bd3eeee`。
- DS-047 用户验收布局修复：语言行原用无图标的 `labeledControlRow`，左标题列及扩展控件不同于常规图标行。提取原 `switchRow` 的既有图标设置行布局为 `iconSettingRow`，旧 switchRow 仅转调保持原效果；语言行使用相同 22 点图标、13 点 medium 标题、8/12/16 点边距及原分隔线，右侧 NSPopUpButton 固定 140 点，空描述不生成额外文本行。System/简体中文/English 选择和语言逻辑保持。
- 此次仅修改 `SettingsWindowController.swift`、Mac 清单和本交接文件。代码 `2f121e4` 通过 CI [34752734642](https://github.com/maizihk/SFlip/actions/runs/34752734642)：297 项 XCTest、Debug/Release、严格签名和产物验证。测试 DMG：`macOS/outputs/language-row-2f121e4/package/SFlip-macOS-arm64.dmg`；artifact `10315872798`，下载 ZIP SHA-256 `9cb7f74e62f13b17ddc0d96564dd8783b04fe8ce7255105927472c42e5c8f263` 已校验。语言行 GUI 待用户复验，未执行真实硬件流程。
- 尚需 GUI：六页及托盘英文布局/长错误、浅深模式、即时语言切换和重启持久化、System 回退、授权用途说明。系统权限弹窗由 macOS 选择 bundle 本地化，不宣称 App 偏好能即时改变系统弹窗；没有触发任何真实权限、网络、USB、DDC、睡眠或唤醒测试。

## 当前任务：DS-046 联动控制列对齐与集中读取

- 日期：2026-09-12；分支：`codex/windows-linked-controls-alignment`；基线：`36b3b5a`，主任务已确认 `origin/main@f12a224`。
- Mac 联动行五列已有 required 固定宽度和 centerY，混合文本也固定宽度，因此没有 Windows 自适应列宽根因；实际发现联动表头默认右对齐而开关/数值靠左，最小修复为表头左对齐，列宽和一次表头保持。
- 用户本轮新增要求将联动读取集中成一个入口：联动时公共标题旁显示一个读取按钮，单台卡仅保留结果及离线删除，关闭联动恢复单台读取。目标来自 `resolvedDisplayConfigurations` 的已解析在线配置；未猜测离线目标或新增读取码。
- 原 `onReadDDC` / `readDDCForSettings` 收敛为多 ID 与完成回调，单台同路调用；一次串行队列 `read(targets:)` 保留安全门、原 enabledCommands、每目标 skipReason/失败和可信样本刷新。共享 pending 禁用读取按钮，完成回调在安全门拒绝、零目标、正常/取消批次返回及窗口隐藏时均释放；完成布尔值表示批次已返回，逐台成功/失败继续显示原结果。
- 修改：`SettingsWindowController.swift`、`main.swift`、`DDCBackendTests.swift`、Mac 清单及本交接文件。新增一个模拟多目标读取测试，覆盖首台失败不阻塞另一台、启用码过滤、空码跳过及零写入。未修改协议、配置格式、USB、网络或滑杆绘制。
- 静态审查与 `git diff --check` 通过；提交 `e33a4e6`、PR [#103](https://github.com/maizihk/SFlip/pull/103)（base：`codex/windows-collaboration-status-top`）的 macOS CI run `34685593717`、job `103531920510` 通过 291 项 XCTest（零失败）、Debug/Release 构建、严格签名验证和打包。真实 Mac 列对齐、浅/深主题已知/未知轨道端点、集中读取/取消与切换联动的 GUI 和实际统一读取仍待验证。未启动真实 DDC、USB、网络、唤醒或 App；不单独提交推送。

## 当前任务：DS-045 协同状态移至顶部

- 日期：2026-09-12
- 分支：`codex/windows-collaboration-status-top`
- 基线：`7a107af`；`origin/main@f12a224`（主任务已确认）。
- 原顶部状态卡只有右侧按钮，唯一连接主状态和权限行动详情位于配置卡底部，检测后需向下查看。
- 将原 `peerStatusLabel` 挂到顶部动作行左侧并启用扩展宽度，沿用 wrapping label 与按钮尺寸优先级；检测中、成功、失败、配置切换和周期刷新仍更新同一实例。权限详情移同卡下一行，空详情隐藏，配置卡移除旧挂载及其专用分隔线。
- Mac 源码没有“已开启；连接状态见上方”类重复提示，实际配置错误保持。仅修改 `SettingsWindowController.swift`、`macOS/DEVELOPMENT_CHECKLIST.md` 和本交接文件；未修改协议、连接运行时、网络权限、USB、DDC 或系统设置。
- 本次为最小 AppKit 布局调整，未新增自证测试；静态 diff 与 `git diff --check` 通过。提交 `fd780a6`、PR [#102](https://github.com/maizihk/SFlip/pull/102)（base：`codex/windows-linked-display-controls`）的 macOS CI run `34684156968`、job `103528077828` 全部通过：290 项 XCTest（零失败）、Debug/Release 构建、严格签名验证和打包。
- 紧凑窗口长配置名/长错误换行、检测中/成功/失败和明确权限拒绝详情仍待真实 GUI 验证；未访问真实网络或硬件。提交、推送和 PR 由主任务统一处理。

## 当前任务：DS-044 联动显示器集中控制

- 日期：2026-09-12
- 分支：`codex/windows-linked-display-controls`
- 基线：`1634bb7`；`origin/main@f12a224`
- 联动开启后亮度/对比度/音量固定各一行，集中功能开关、托盘开关和现有滑杆；单台卡仅保留设备与读取操作。全部功能关闭仍保留开启入口，关闭联动展示当前逐台偏好，不恢复历史快照。
- 新增纯偏好聚合/修改策略，功能点击覆盖全部已配置显示器含离线，关闭清托盘；托盘点击仅开启该功能的显示器，禁用功能托盘保持关闭。混合显示“部分开启”，零显示器禁用开关。
- 联动主开关不批改偏好或读写 DDC；硬件滑杆仍使用原已启用/可用目标投影，缺目标显示 unknown 且禁用。共享行列宽合计 580 点，适配现有 602 点卡内容宽；保存沿用原子写盘与失败回退。
- 生产文件：`DS007SettingsModels.swift`、`SettingsWindowController.swift`；测试由并行代理修改 `DS007Tests.swift` 和 `PublicPresentationModelsTests.swift`。清单和本交接记录同步更新。
- 提交 `5699eaa` 已推送；PR [#101](https://github.com/maizihk/SFlip/pull/101) 的 base 为 `docs-refresh`。macOS CI run `34682847024`、job `103524550707` 全部通过：290 项 XCTest（零失败）、Debug/Release 构建、严格签名验证与打包。
- 真实混合状态、窗口布局、联动切换和显示器调节仍待 GUI/实机验证。自动验证未执行真实 DDC、USB、网络、唤醒或系统设置操作。

## 当前任务：DS-043 配置检测状态一致性

- 日期：2026-09-12
- 分支：`codex/windows-product-flow-review`
- 基线：`32d8299`；`origin/main@f12a224`
- 产品审查确认：切换配置未立即刷新状态，旧配置检测回调仍能写入新配置界面；认证失败与无响应被粗化完成，旧认证时间使周期刷新继续显示已连接或断开。
- 切换配置现在刷新当前状态并清空旧权限详情；轻量 presentation predicate 检查返回配置仍是当前配置，异步主状态与详情写入共用该限制。
- 新增认证失败连接状态；手动认证失败和无响应复用现有 inspectionFailure 保存，优先于旧在线证据。新检测与实际认证成功清除失败，不修改网络发送或协议。
- 生产修改：`DS007SettingsModels.swift`、`SettingsWindowController.swift`、`main.swift`；`DS007Tests.swift` 新增 2 项模拟测试，覆盖失败终态优先旧在线证据、配置隔离、恢复和迟到结果展示限制。清单与本交接记录同步更新。
- 提交 `5f3892a494a5e70e82cf81d9815d17b8edabfb7a` 的 macOS CI run `34680288128`、job `103517589810` 全部通过：286 项 XCTest（零失败）、Debug/Release 构建打包及严格签名验证。
- 真实配置切换、迟到回调和失败恢复界面仍待实机验证。自动验证未执行真实网络、USB、DDC、唤醒、输入源或系统设置操作。

## 当前任务：DS-042 设置页说明文案清理

- 日期：2026-09-11
- 分支：`codex/windows-settings-copy-cleanup`
- 基线：`2371f44`；`origin/main@f12a224`
- 协同页删除重复的零副作用说明及其分隔线；权限状态只在系统明确拒绝时显示系统设置路径，其他状态的空详情标签隐藏。
- 网络权限和连接检测按钮保持在协同页顶部右侧；配置内容后的底部删除独立网络权限状态标签，只由连接状态标签显示当前结果。连接成功仅显示“已和对端（配置名）建立连接”，不再同时出现“协同连接正常”。
- 明确系统拒绝仍使用同一主状态显示，并保留系统设置行动路径；其他权限 evidence 不另写一行，现有连接失败终态继续由连接状态存储供周期刷新使用。
- 诊断页保留“在常规中开启记录并复现问题”的行动提示，删除重复的内部行为清单。
- 修改 `PublicPresentationModels.swift`、`SettingsWindowController.swift`、`PublicPresentationModelsTests.swift`、`macOS/DEVELOPMENT_CHECKLIST.md` 和本交接文件。
- 未修改诊断导出、协议、连接、权限、网络或硬件行为；危险删除、安全模式和真实失败提示保持原样。Windows 主机无法运行 Xcode，状态合并后的自动测试与真实单一状态布局待根任务验证。

## 当前任务：DS-041 协同连接成功文案统一

- 日期：2026-09-11
- 分支：`codex/macos-connection-status-copy`
- 基线：`91d5f00`；`origin/main@f12a224`
- 手动检测成功和周期刷新此前分别生成“配置名：已连接”与“已连接”，导致同一次成功在界面中短暂跳变。
- 新增单一轻量展示规则，两条路径现在都显示“已和对端（配置名）建立连接”；配置名仅为空白时回退“已和对端建立连接”。其他连接与失败状态继续使用既有文案。
- 修改 `DS007SettingsModels.swift`、`SettingsWindowController.swift`、`DS007Tests.swift`、`macOS/DEVELOPMENT_CHECKLIST.md` 和本交接文件。
- 提交 `abf26581ec6ec101c4062a59be04028ba821ca94` 已通过 284 项 XCTest、Debug/Release 构建、应用打包和严格签名验证；macOS CI run `34612953775`、job `103307734140` 完成且零失败。
- 仍需真实设置页确认手动成功到周期刷新时文案不再跳变。自动验证未执行真实网络、DDC、USB、唤醒或输入源动作。

## 当前任务：DS-040 协同监听与发送失败终态诊断

- 日期：2026-09-11
- 分支：`codex/macos-send-failure-diagnostics`
- 基线：`codex/windows-independent-settings@eb022c5`（PR #95 待合并）；`origin/main@f12a224`
- 提交 / PR / CI：本轮按任务边界不提交、不推送，由根任务统一审查与运行 macOS CI。

### 原因与实现

- 最新实机诊断显示 listener 成功后发送完成为失败，最后却统一落到 timeout/no-response；原实现只记录粗分类，发送失败回调也没有结束对应 pending。
- 传输结果现保留安全错误域和 `Int32` 系统码；BSD `sendto` 失败返回后立即捕获 `errno`。详细诊断输出数字域/码，不输出地址、配对码、authTag 或 endpoint 原值。
- 监听启动失败在发送前立即完成为 `listenerFailed`；异步发送失败只按自己的 inspection ID 完成为 `sendFailed`。完成入口先移除 pending、取消 timeout 并登记 event 已结束，因此迟到回调、取消和计时器不能重复完成或误伤其他检测。
- 手动检测的失败终态保存在连接状态存储中，周期刷新仍显示监听/发送失败和系统码；新检测开始或认证成功会清除。后台 `reportsStatus=false` 探测不写该状态。
- 本地网络权限证据把监听和发送失败统一视为 ordinary network failure。现有 BSD UDP 路径没有公开可靠证据将任意 errno（包括 65）等价为 TCC 明确拒绝，因此不作该断言。

### 修改范围与待验

- 生产源码：`PeerTransport.swift`、`PeerProtocolV2.swift`、`main.swift`、`DS007SettingsModels.swift`、`PublicPresentationModels.swift`、`SettingsWindowController.swift`。
- 测试源码由并行测试任务补充：`PeerTransportTests.swift`、`PeerProtocolV2Tests.swift`、`PublicPresentationModelsTests.swift`、`DS007Tests.swift`。
- 文档：`macOS/DEVELOPMENT_CHECKLIST.md`、`handoffs/macos.md`。
- Windows 主机无法运行 Xcode；自动测试、Release 构建、严格验签和 macOS CI 由根任务继续。仍需用户实机确认发送失败显示真实系统码、成功恢复状态，以及双向协同检测。未执行真实网络或硬件操作。

## 当前任务：DS-039 配对码直接连接（2026-09-11）

- 基线：共享分支 `codex/windows-pairing-code-connection`，已包含批准后的协议与 22 条公共消息向量；本任务只修改 macOS 源码、测试、清单和本交接文件，不改协议、schema、版本、工作流或 Windows 实现。
- 原因：旧实现把随机 endpoint 同时作为探测 target、响应来源门和用户确认身份。首次连接或对端重装后，即使地址、端口和配对码正确，也会被旧缓存拒绝或要求人工确认。
- 实现：主动人工与后台探测统一发送空 target；接收端按数据报实际地址、端口和配对码唯一验证，允许带旧合法 target 的已认证探测。DNS 配置由 transport 的可注入解析器映射到数值来源地址。非探测消息仍要求当前 endpoint 并校验来源地址、端口、HMAC、时间窗和重放。
- 缓存与安全：有效状态交换自动缓存 endpoint，关闭配置保持关闭；相同缓存只刷新六秒在线状态。变化先原子保存，再用 `configuration_changed` 清理旧事件并发布新路由；保存失败进入既有安全状态且不连接、不回复。后台探测不改变手动检测状态，不会周期性闪烁或用一次超时覆盖在线窗口。
- 界面：删除首次/变更身份确认框和旧身份检查模型；用户状态使用“未启用、正在连接、已连接、无响应”等产品文案。字段完整即可保存开启意愿，尚无路由时应用持续自动连接。
- 自动测试源码：公共消息向量改为 22 条；覆盖任意合法旧 target、篡改 target 未重签拒绝、地址/端口/配对码唯一匹配、DNS 解析匹配、缓存替换、相同缓存幂等、关闭配置不自动开启和零硬件副作用。当前主机是 Windows，没有 Xcode，未声称运行 XCTest、构建或签名；结果待 macOS CI。
- 待验：macOS CI 的完整 XCTest、Debug/Release、`build-app.sh` 与严格 codesign；双端升级后首次自动连接、单端重装自动恢复、错误地址/端口/配对码和重复配置，以及仅状态连接实机验证。未执行真实 UDP、DDC、USB、唤醒、切屏或系统设置修改。

## 当前任务：v2.3.0 正式发布（2026-09-07）

- 用户确认已经实机测试，明确授权正式发布；基线 `main@28de478`，分支 `codex/macos-release-2-3-0`。
- 双端版本统一为 2.3.0 / build 21；README 下载入口更新为 DMG、macOS ZIP、Windows Setup EXE、绿色版 ZIP 和 SHA256SUMS。
- 仅修改版本资源与发布文档，协议、配置与应用行为不变。版本构建及 Release 校验以本任务 PR 和 v2.3.0 Release 为准；此前 PR #86 双端 CI 均通过。
- 用户实机确认不代表覆盖全部硬件组合；本次代理不执行真实硬件动作。

## 当前任务：M-102 分发文案简化（2026-09-06）

- 在 `codex/windows-installer` / PR #86 的 `3cc1090` 基线上继续，远端 main 为 `bad06b4`；用户明确授权双端清理。
- 删除关于页、安装说明和公开文档中的签名状态提示，新构建附件按产品、平台、架构和格式命名；保留历史 Release URL 与构件标识，避免失效。
- 构建签名与校验、运行库检测、安装和升级行为不变；无协议、schema、版本变更。
- 验证：平台自动测试与 Release 打包正在执行，最终结果以 PR #86 检查为准。未启动应用或执行硬件流程；关于页显示、安装与首次启动仍待实机验证。

## 当前任务：README 仓库更名遗漏修正（2026-09-06）

- 分支：`codex/macos-readme-repo-rename`；基线：`e300a94`，已合并 PR #84。
- 原因：GitHub 仓库改名后，README 仍使用旧仓库 URL、克隆目录及“仓库地址保留原名”的说明。
- 修改：徽章、仓库/发布/PR 链接、克隆命令和说明统一指向 SFlip，明确当前 ZIP 名称；已通过 GitHub API 核对 v2.2.0 仍使用旧附件名，下载文件名与内部工程路径保持真实值。
- 验证：文档链接/路径与旧名称残留分类检查、`git diff --check`；纯 README 和交接记录修改，不重复平台构建或执行硬件流程，平台 CI 路径过滤不触发。

## 当前任务：M-102 SFlip 对外命名统一（2026-09-06）

- 分支：`codex/macos-dmg-packaging`，在 PR #84 已完成的 DMG 基础上继续，改名前基线 `0285071`。用户明确授权双端对外名称统一；协议、schema 和版本不变。
- macOS 元数据、权限/诊断提示、App/DMG/ZIP 和 CI 附件统一为 SFlip；保留 Bundle ID、配置、实例锁和协议认证字符串。272 项 XCTest、Release、DMG 及签名检查通过。
- README 保留旧 Release 下载链接，补充旧名升级与登录启动重新确认步骤；未更名 GitHub 仓库或历史记录。
- 待实机：旧版升级、权限复用、快捷方式和登录启动；未安装/启动应用或执行硬件流程。

## 当前任务：M-102 DMG 分发打包（2026-09-06）

- 分支：`codex/macos-dmg-packaging`；基线：`945b005`，包含 PR #82 修复及 #83 首次使用文档。
- 原因：ZIP 需要用户自行寻找应用程序目录；DMG 提供应用与 Applications 快捷方式，明确拖拽安装路径。
- 修改：新增 `macOS/scripts/package-dmg.sh`，接入现有构建及 macOS CI，保留 ZIP；README 补充安装和替换步骤。未改变版本、协议或发布 Release。
- 自动验证：272 项 XCTest 全过，Release arm64 构建成功；DMG 校验和、只读挂载、Applications 链接、挂载应用和临时目录复制后的严格签名检查通过，默认 ad-hoc 签名。macOS 27 对 hdiutil 发出弃用提示但执行成功；为兼容现有系统保留此工具。
- 外观补充：新增 AppKit Retina 背景生成脚本、dmgbuild 布局和固定依赖清单；首次打包在构建目录建立 Python 虚拟环境。固定图标坐标、卷图标、箭头与安装提示，文本说明隐藏以保持双图标界面。本机 Finder 已查看，窗口为状态栏及路径栏预留高度；美化后 272 项测试仍全过。
- 待验：干净 Mac 下载后的 Finder 拖拽安装、替换和首次启动。未安装或启动应用，未修改权限或执行硬件操作；CI 结果以本次 PR checks 为准。

## 当前任务：README 首次使用指引（2026-09-06）

- 分支：`codex/macos-readme-onboarding`；基线：`e5a571f`，已包含 PR #82 双端审核修复。
- 范围：只修改共享 `README.md` 和本交接记录，不涉及平台功能清单、代码、协议、版本或发布包。
- 调整：下载/安装前置；更正先启用 DDC 项再读取的顺序，补齐检测和确认对端身份；解释 USB 物理转接边界、媒体键权限、发布包与主线差异；构建要求以工程和 CI 配置为准。
- 验证：发布附件名称与当前 v2.2.0 Release 核对；相对链接及 Markdown 代码块检查通过，按钮名称、权限和工具链要求与源码对应，`git diff --check` 通过。
- 首次使用补充：新增 `docs/INPUT_SOURCES.md`，说明 0x60 与输入值、目标接口方向、Windows/macOS 手动查询、十六进制换算和失败边界；README 的 USB/协同步骤均链接教程。依据工具官方文档和源码核验，仅提供操作指引，未安装工具或实测硬件。
- 纯文档变更不执行硬件操作或重复平台构建；现有工作流路径过滤不覆盖根 README / handoffs，本次 PR 不预期触发平台 CI。

## 当前任务：DS-007 / DS-031 审核修复（2026-09-06）

- 分支：`codex/macos-windows-audit-fixes`；基线：`8179ea2`（2.2.0）。本次用户授权双端修复，各端只改平台实现和测试；协议、contracts、schema 与版本不变。
- 根因：离线目标错误进入立即切屏分支；旧代次 DDC 完成回调错误删除新代次活动标记；HUD 固定行为模型无生产消费者。
- 修复：离线手动事件取消并提示、迟到确认零 DDC；旧代次回调直接退出；删除无效模型及对应固定值测试。
- 本机自动验证：完整 272 项 XCTest 全过；`./macOS/scripts/build-app.sh` 成功；`codesign --verify --deep --strict macOS/outputs/DisplaySwitcher.app` 通过，默认 ad-hoc 签名。
- 新回归覆盖离线与迟到确认、重新在线后 600 ms 兜底、取消后新写入与旧回调交错并保持 latest-wins。
- 待实机：离线提示、连续调节期间重新检测显示器；未执行真实 USB、DDC、唤醒或输入源切换。最终双端 CI 结果以本次 PR checks 为准。

## 当前状态：DS-031 原生媒体键关联 DDC 与 HDMI/DP 音量接管

- 日期：2026-09-04
- 分支：`codex/macos-media-keys-ddc`
- 堆叠基线：`codex/macos-tray-icons-shortcuts-audit@eef0785b18f16f6c8ed71072378fdf62222a6a10`，即 PR #77；未叠加 Windows 分支。
- 实现提交：`e251a2e`、新鲜读取修复 `2c95e21`、事件顺序修复 `bfaa101`、音量接管 `be15fd8`、fail-open/路由修复 `321dcdd`、session arming 修复 `206ebf6`、权限布局与 HUD `0e02ae3`、clear glass HUD `5a32f07`、macOS 27 菜单图标可见性 `46f8a42`；PR：[#79](https://github.com/maizihk/DisplaySwitch/pull/79)，目标为前置图标分支，保持开放且不合并。
- CI：PR #79 当前没有检查；macOS workflow 只对目标为 `main` 的 PR 自动运行。前置 #77 合并并将 #79 改为 `main` 后再执行最终 GitHub Actions 验证，不用手动 workflow 代替。
- 原实现根因：启动、托盘打开、显示器检测和配置重载只从本地缓存恢复 DDC 值，并明确标记为 `estimated`；媒体键路由为避免猜值会拒绝所有估算样本，所以冷启动即使 event tap 已收到 F1/F2/F10/F11/F12 对应的系统媒体动作，也会停在 `missingTrustedValues`，外接显示器保持零写入。菜单图标则只验证了 SF Symbol 名称能解析，没有对最终标准菜单项和自定义行的实际 image 所有权作生产覆盖。
- 监听与权限：新增 listen-only `CGEvent` session event tap，只接受 `NX_SYSDEFINED` 的辅助控制 key-down，并归一化系统亮度减/加、静音、音量减/加；普通 F 键和 Fn 本身不匹配。回调始终返回原 `CGEvent`，不会吞键或重发事件。权限使用 `CGPreflightListenEventAccess` / 用户按钮触发的 `CGRequestListenEventAccess`，属于输入监控，不要求辅助功能；拒绝或监听不可用只停用快捷键关联，其他功能保持工作。
- DDC 语义：媒体事件到达后，由可替换 fake 的 coordinator 在既有串行 worker 上对完整可信 CG/IOAV 一一匹配的在线启用目标执行新鲜 DDC 读取；只有真实、范围有效且非估算的结果进入路由。联动关闭时单台读取失败只跳过该目标；联动开启时任一失败、未知或混合值均整组零写入。只在队列为空时与 active 连续同动作 repeat 合并，或与 FIFO 队尾连续同动作 repeat 合并；不同动作按到达顺序进入最多八批的队列，不再覆盖或重排。当前批在主线程完成路由并把写入提交到串行 worker 后显式确认，下一批读取才会排入 worker。repeat 最多合并 32 次，重复或队列超限均返回明确 disposition 并显示阻止状态；配置/拓扑 generation、安全门或退出变化会清空整队并拒绝迟到结果。所有写入继续走 per-display latest-wins coordinator，乐观投影在每批新鲜读取前清除。
- 静音语义：只对已启用音量的可信目标工作；会话内按 stable ID 保存最近非零音量，第一次写 0，再次恢复。静音 repeat 不切换，缺失可信值/恢复值、能力不支持或联动恢复值不一致时零写入；状态不落盘，并在检测、配置重载、安全状态和退出时清空。
- 菜单图标：用户在 macOS 27.0（26A5421a）的实拍证明 USB 状态、协同切换、设置和退出等标准项没有渲染图标，而自定义亮度/音量行正常。对象测试虽证明 image 非空，但漏掉了 macOS 27 起 `NSMenuItem.preferredImageVisibility` 默认 `.automatic`、AppKit 通常隐藏 image 的新行为。`TrayImageFactory.apply` 现于 macOS 27+ 显式设为 `.visible`，覆盖 USB 启用/停用、协同切换、显示器子菜单、设置和退出六种生产标准角色；availability 分支保证 macOS 12–26 不引用运行时不可用 API。亮度/对比度/音量自定义行继续使用独立 `NSImageView`，未改变。
- 实机新证据：F1/F2 已正确调节外接屏 DDC 亮度；F10/F11/F12 也已实际改变外接屏 VCP `0x62`。残留 macOS 音量 OSD 的根因是现有 tap 使用 `.listenOnly` 并始终返回原事件，不是 volume target、可信读取或 DDC 后端失败。
- 安全接管：常规页新增默认关闭、local-only 且向后兼容的 HDMI/DP DDC 音量 opt-in 和辅助功能授权入口。公开 CoreAudio `AudioObject` API 只读监听默认输出、alive、精确 transport、输出声道和系统 volume/mute 可写性；只接受 HDMI/DisplayPort 且两项均不可写。启用 opt-in 后，未知、内建、耳机、USB、Bluetooth、AirPlay、系统可调输出或监听注册失败均纯交给 macOS，零 DDC 读取/写入，避免双重调节；opt-in 关闭时保留既有 listen-only + DDC 行为。辅助功能未授权但已确认是符合条件的 HDMI/DP 时仍放行系统并执行 DDC，以保留首键和授权引导。
- armed 与新鲜值分层：符合条件 HDMI/DP 的首次按键永远放行 macOS 并照常完成 DDC 新鲜读/写；只有完整可信物理拓扑、全部在线 `volumeEnabled` 目标、非估算 `0x62` 样本、配置/DDC/audio generation 一致且整批写成功才 session armed 并切为 active/default tap。armed 不按普通时间间隔自动解除，长时间闲置后的下一键仍可接管；但每个已吞 down/repeat 都必须重新完成与本动作绑定的全目标新鲜读取，证据在生成当前写入批次或边界展示后立即清除，不能跨事件复用陈旧值。active callback 只读取锁内不可变资格快照，仅吞 F10/F11/F12 down/repeat 与已吞 down 的配对 key-up；F1/F2 和其他事件始终放行。不申请 Post Event，不合成或重放事件。读写失败、输出/拓扑/配置/目标/generation 变化或队列拒绝立即 disarm；已吞事件任一目标读取失败整批零写并只显示一次失败 HUD。tap timeout/user-disable 会先在 callback 线程同步锁内清空消费快照和残留 key-up ownership，再由主线程切回 passive；active tap 不会在安全状态更新前重启，下一键 fail-open。
- 权限布局与 HUD：常规页原先只隐藏权限按钮，却保留固定 64/82 点容器，状态切换后可能留下只见图标的大空行。现输入监控与辅助功能分别在自己的完整状态行内动态加入/移除操作按钮，移除固定高度并立即重新布局；权限满足时没有空动作行/孤立分隔，两种权限和 VoiceOver 语义独立，按钮统一 regular/rounded。实机截图进一步确认旧 HUD 的 `.regular` 玻璃被手工描边、外层裁剪和重复背景压成近乎不透明卡片；macOS 26+ 现直接以公开 `NSGlassEffectView.Style.clear` 作为唯一材质根视图，由系统合成圆角/背景，内容层透明且无手工重描边或外层裁剪，只保留面板柔和阴影。macOS 12–15 使用单层 `NSVisualEffectView.Material.popover` 回退。template 音量/静音/失败图标、紧凑进度、“DDC 音量/已提交”文案、鼠标屏幕右上角定位、非激活/忽略鼠标/跨 Space/全屏与单窗口计时复用保持不变。
- 自动验证：媒体键/HUD 定向 XCTest 47/47、DS007 定向 XCTest 35/35、完整 XCTest 271/271 通过。新增 macOS 27 生产路径断言逐一确认六种标准角色经 `apply` 后 image 非空且 `preferredImageVisibility == .visible`；既有材质/层级、权限布局、多屏右上角、连续更新、失败状态、窗口非激活/鼠标/Space、CoreAudio、FIFO、联动、虚拟拓扑、tap fail-open、F10 恢复、每键 fresh read、长时 armed 和九类图标覆盖继续通过。Release arm64 构建成功，输出 App 与最终 ZIP 解压副本均通过 Apple Development `codesign --verify --deep --strict`，ZIP 完整性及 arm64 架构通过。
- 测试包：`macOS/outputs/DisplaySwitcher-DS-030-macOS27-menu-icons-test.zip`，853172 bytes，SHA-256 `7788948603dd488df26f79362cf7892c2ce7bcaf8f71c4dd7cbab33837313d77`。测试身份只适用于本机开发验证，不等于 Developer ID、公证或正式发布。
- 待验证：新包需要在 macOS 27 实机复核 USB 状态、协同切换、显示器子菜单、设置和退出图标实际渲染，并覆盖浅深色/Retina；其余仍包括 opt-in 开关、辅助功能拒绝/允许/撤销，内建扬声器/耳机/USB/Bluetooth/AirPlay/macOS 可调 HDMI 的原生行为，符合条件 HDMI/DP 的首键放行、后续 F10/F11/F12 吞键/长按/配对 key-up、默认输出切换，权限行和 HUD。公开 AppKit 可接近系统材质但无法像素级复制私有控制中心；公开 API 也没有稳定的 CoreAudio 输出到 CGDisplay 映射，因此 DDC 范围严格采用用户显式启用的全部在线音量目标，不猜测目标。未执行真实 DDC、USB、网络、唤醒、输入源或系统权限修改。
- 安全边界：未修改 Windows、`PROTOCOL.md`、共享合同、配置 schema 或版本；没有为权限失败添加绕过，也未自动打开系统设置或改写 TCC。

## 上一状态：DS-030 托盘图标完整性与媒体键审计

- 日期：2026-09-03
- 分支：`codex/macos-tray-icons-shortcuts-audit`
- 基线：`origin/main@975b46993369d7dbe3839f1ec27fc0faa908409f`，未叠加任何 Windows 待合并 PR。
- PR：[#77](https://github.com/maizihk/DisplaySwitch/pull/77)，目标 `main`，保持开放等待 GUI 验收。
- 根因：状态栏仍硬编码为 `display.2`；菜单虽然已有语义名称，但每个入口直接获取一个 SF Symbol，未统一配置尺寸/template 属性，也没有最低系统候选，因此无法保证所有真实菜单项都显示且重量一致。
- 实现：USB 状态、协同切换、显示器分组、亮度、对比度、音量、设置与退出统一经过 `TrayImageFactory`，使用 16 点 regular template SF Symbol 及语义候选。状态栏改为代码绘制的透明单色“显示器 + 百分号”，18 点画布、90% 主体、6% 线宽；仅替换 `NSStatusItem` 图像，彩色 AppIcon、Dock 与设置窗口图标不变。
- 后续 macOS 27 修复：用户实拍证明标准菜单项仍被系统隐藏，而自定义行正常；根因是 macOS 27 新增的 `preferredImageVisibility` 默认 `.automatic`，并非 image 生成失败。后续提交 `46f8a42` 在统一 `apply` 入口显式选择 `.visible`，并在 macOS 27 真实执行环境覆盖全部六种标准角色。
- 自动验证：完整 XCTest 222/222 通过，覆盖全部菜单语义可解析、状态图标画布/主体/线宽/安全边界；`./macOS/scripts/build-app.sh` Release arm64 构建成功；输出 App 与 ZIP 解压副本均通过 `codesign --verify --deep --strict`，ZIP 完整性检查通过。测试包使用 ad-hoc 签名，SHA-256 为 `c87573d8f4b6d2f7fcbd03ce4d740ed72b45db14dc7208514fb64b26d531dd55`。GitHub Actions `build-and-test` 通过，产物为 `DisplaySwitcher-macOS-ARM64-unsigned`。
- 快捷键审计：当前源码没有 `CGEvent`/`NSEvent` 全局媒体键监听，没有 `NX_KEYTYPE` 媒体动作解析，也没有相关权限或设置项，因此功能确实尚未落实。正确入口应是系统产生的亮度减/加、静音、音量减/加媒体动作，不按 F1/F2/F10/F11/F12 普通键码识别；标准功能键模式下 Fn 只负责让系统生成相同媒体动作，应用不单独监听 Fn。
- 快捷键阻塞语义：联动关闭时的目标显示器、是否同时保留系统自身亮度/音量变化、F10 静音恢复值以及不支持显示器静音 VCP 时的行为尚未确认。本分支不监听/吞按键、不申请辅助功能或输入监控权限、不执行 DDC，避免先做出不可逆的错误交互。
- 待验证：真实菜单中所有入口图标、状态图标在 1x/2x Retina 与浅深菜单栏的视觉重量和裁切；快捷键需语义确认后另立任务实现与权限安全失败 UI。
- 安全边界：未修改 Windows、`PROTOCOL.md`、共享合同、配置 schema、版本、系统权限或签名配置；未执行真实 DDC、USB、网络、唤醒或输入源动作。

## 上一状态：DS-028 托盘/设置窗口与 DS-029 离线显示器删除

- 日期：2026-09-02
- 分支：`codex/macos-tray-window-offline-display`
- 基线：`origin/main@e9ba85513b98388e3aa64095ec945a8bc1d255be`。
- 实现提交：DS-028 `075e5369af30a17ec8cac1490508af6d31fbc54e`；DS-029 `fc064b133c8e0b189a9311c40cb577aa63bc963c`。
- PR：[#72](https://github.com/maizihk/DisplaySwitch/pull/72)，目标 `main`，保持开放等待 GUI/实机验收。
- DS-028 根因：托盘 DDC 自定义视图固定为 280×48 的标题/滑杆两行，菜单没有 USB 总状态，静态动作缺少图标；设置窗口打开/关闭也没有显式管理应用 activation policy，所以 Dock 与普通窗口生命周期不完整。首版匿名状态又把持久化开关与学习/安全执行门相与，导致用户已开启设置时可能显示“已关闭”。
- DS-028 实现：新增只投影持久化 `usbSwitch.enabled` 的匿名 `TrayUSBStatusPresentation` 和统一语义图标投影；学习与配置安全门继续只约束执行能力，不进入这行设置状态。逐显示器与联动 DDC 共用 252×30 的图标+名称+滑杆+值单行组件，菜单按内容最小宽度展示。状态栏按钮监听左右 mouse-up 且只绑定菜单；“设置…”显式切换 `.regular` 并复用/激活 key/main 普通窗口，关闭后切回 `.accessory`，窗口不随应用停用隐藏、不释放且不置顶。
- DS-029 根因：旧 `DisplayConfigurationStore.merge` 只保存本次枚举结果，暂时未出现的物理显示器会连同所有设置被静默删除；运行时也没有“检测结果可信”和“明确离线”的独立证据，无法安全提供手动删除。
- DS-029 实现：检测协调改为分别产出持久全集与在线运行时集合，未出现的保存条目继续留在磁盘。删除资格先要求 CG 外接身份与 IOKit 外部 DCPAV/IOAV 物理服务数量一致且全部唯一匹配，再要求连续两次缺失；虚拟/未解析 CG 身份、CG 漏掉仍存在的物理服务、CoreDisplay 身份抽取不完整、IORegistry 失败、空集、重复 selector、检测中和单次缺失全部拒绝并清空连续证据。确认删除通过现有原子文档写入一次级联移除 USB/协同映射，并按 DS-026 完整性规则仅在没有有效映射时停用；成功后只清理该 stable ID/selector 的缓存和内存安全投影，不重启 USB/网络或执行硬件动作。
- 自动验证：原 DS-007/配置/DDC 定向 XCTest 124/124、USB 设置状态定向 XCTest 32/32 通过；物理拓扑可信度复核后的 DDC/配置定向 XCTest 95/95、完整 XCTest 221/221 通过。覆盖精确持久化 USB 开关文案、开启设置在学习/安全态仍显示开启、图标、紧凑单行、左右键、窗口生命周期、虚拟/不完整枚举拒绝、可信离线判定、取消/确认级联、部分映射、最后映射停用、保存失败回滚、身份不猜测和缓存隔离。
- 构建/签名：Release `build-app.sh` 使用本机有效 Apple Development 身份完成；输出 App 与 ZIP 解压副本均通过 `codesign --verify --deep --strict --verbose=2`，ZIP `unzip -t` 完整性通过。测试包 `macOS/outputs/DisplaySwitcher-macOS-arm64.zip`，SHA-256 `c23004f5a0b0e41fe443d2262b44e06717c8dea068108bd60183d7021ea40bd3`。
- CI：PR #72 使用 macOS workflow 验证；本轮物理拓扑可信度修复 push 后以最新 head 的检查状态为准，禁止合并未通过检查的 head。
- 待验证：真实托盘左右键与宽度、长名称/键盘/VoiceOver、Dock 图标 regular/accessory 切换、切换 App 后窗口保留；真实显示器断开/重接后的两次可信检测、删除确认/取消和保存失败 UI。
- 安全边界：未执行真实 DDC、USB、网络、唤醒或输入源动作；未修改 Windows、`PROTOCOL.md`、共享合同、schema、版本、系统权限或签名配置。

## 上一状态：DS-027 联动 DDC 统一控件

- 日期：2026-09-02
- 分支：`codex/macos-linked-ddc-unified-controls`
- 基线：`origin/main@b7d2cc9ccef26b757f8b82d3aeaa0831c98f3908`。
- 实现提交：`6962ae955608b00b9b8558e66736a6d0eb37dffe`；CI 状态记录为后续文档提交。
- PR：[#70](https://github.com/maizihk/DisplaySwitch/pull/70)，目标 `main`，保持开放等待 GUI/实机验收。
- 根因：持久配置 `linkAllDisplays` 只在 `setControl` 中扩大写入目标；设置页仍为每台显示器创建完整滑杆，托盘仍为每台显示器创建子菜单，因此“联动”没有对应的展示投影。另一个隐患是任意设置保存都会从磁盘重载 `configurations`，不能把该数组继续当作可信在线拓扑。
- 实现：新增纯 `LinkedDDCControlProjection`，分别投影已配置可见性和最后一次成功检测后在线、稳定 ID/selector 均唯一的写入目标。联动开启时，设置页统一投影亮度/对比度/音量公共滑杆；逐显示器卡片只保留功能、托盘开关、读取按钮和状态。托盘改为最多三个顶层公共滑杆，不再创建显示器分组；联动关闭时原逐显示器结构原样恢复。
- 值与安全：所有目标可信值相同才显示该值；不同显示“混合”，缺任一可信值显示“—”，不求平均。最大值取所有在线目标有效最大值的最小值，未知最大值以 100 参与安全交集；越界值生成零请求。一次拖动向所有启用该功能的在线唯一目标提交相同绝对值，仍由原 `DDCLatestWinsCoordinator` 提供按目标 latest-wins、取消、代次与部分失败隔离。
- 审核修复：首版虽然把文本投影为“混合”或“—”，AppKit 原生滑杆仍按默认/历史 `integerValue` 绘制具体拇指。现设置页与托盘共同使用 `LinkedDDCSliderVisualState`/`LinkedDDCSlider`：不确定状态绘制无拇指的系统语义中性轨道且保持可交互，首次真实动作才切到确定值、显示拇指并提交该绝对值；确定值和逐显示器滑杆外观/行为不变，辅助功能值同步为“混合”“未知”或具体值。
- 运行时拓扑：最后一次成功检测的目标另存于运行时集合；磁盘保存/重载只更新功能与托盘偏好，不会把离线持久条目重新加入写入目标。检测开始或失败期间公共滑杆保留配置可见性但无运行目标并禁用；成功后设置页与托盘立即重建。
- 自动验证：DS-007/DS-024 定向投影、fake 写入和中性轨道状态/视图 68/68 通过；完整 XCTest 203/203 通过，仅保留既有 `InputSourceSwitching.swift` QoS runtime warning。Release `build-app.sh` 使用有效 Apple Development 身份完成，输出 App 与 ZIP 解压副本均通过 `codesign --verify --deep --strict --verbose=4`，ZIP 完整性通过；最新测试包 SHA-256 `a39bc6f67607fd4d61acfe972db290dc7ee4ba143c6ee564394043346924afa8`。未运行真实 DDC、USB、网络、唤醒或输入源动作。
- CI：GitHub Actions macOS run `33596233906` 全绿；完成 Debug、201 项 XCTest、Release 构建/打包/验签、artifact 校验与上传。
- 待验证：真实 0/1/多显示器、值相同/不同、不同最大值、离线/重新检测、联动开关即时重建、托盘扁平布局、浅/深色与 VoiceOver，以及单台写入失败不影响其他目标。
- 安全边界：未修改 Windows、`PROTOCOL.md`、共享合同、schema、版本、系统权限或签名配置；未执行真实硬件或网络动作。

## 上一状态：DS-025 USB 与协同设置布局对齐

- 日期：2026-09-02
- 分支：`codex/macos-safe-input-mapping-feedback`（普通快进更新 PR head `codex/macos-usb-collaboration-layout`）
- 基线：`origin/codex/macos-tray-empty-group@f4b1cdf222c82822c23785ae41812838b1230b0d`，并以普通 merge 同步 `origin/main@0e377256d177cd40ce45fb47b9da300789100dce`；因此保留 DS-023/DS-024 堆叠实现，同时包含已合并 Windows PR #65 的最新主线事实。
- 实现提交：`6181b2a8010b6fb9cdb1b8d9ef959a62024c978d`。
- 横向对齐修复提交：`10a3aa94d07b773575e29f127371b50236f85424`。
- 视觉样式修复提交：`c08bcbb29aa4685abf3e14e31b04e7cfa9d7100b`。
- 双背景画布修复提交：`3d42c4d01b0c08adae447cae2806061d1cadd759`。
- 显示器控制顶部横线修复提交：本任务提交。
- 输入源并发顺序测试稳定性修复提交：本任务提交。
- 配置详情基线与无用按钮清理提交：本任务提交。
- 对端输入源两列映射布局提交：本任务提交。
- 底部唯一保存状态提交：本任务提交。
- 固定窗口底栏保存状态提交：本任务提交。
- 短暂真实保存事件反馈提交：本任务提交。
- USB 对端输入源两列布局提交：本任务提交。
- USB/协同卡片合并与配置名称列约束提交：本任务提交。
- 可选输入源映射与非零硬安全门提交：本任务提交。
- USB/协同隔离保存反馈提交：本任务提交。
- PR：[#67](https://github.com/maizihk/DisplaySwitch/pull/67)，目标为 `codex/macos-tray-empty-group`，保持开放等待 GUI 验收；前置依赖仍为 PR #62 → #63 → #64。
- 根因：USB 与协同页面最初沿用单个粗粒度卡片，拆分后又形成过多独立卡片；相关控制在视觉上被割裂。配置名称行把字段、弹性空白和开关放在同一 590 点行，空白吸收剩余宽度，字段只保留接近内容的固有宽度。
- 实现：USB 固定为“自动切换 / 联动协同”两组，映射并入自动切换卡片；协同固定为“协同状态 / 配置”两组，当前配置与详情合并。配置名称改为 90 点标签列 + 490 点右控制列，字段只在右列内弹性扩展，开关固定尾部；当前配置下拉框与添加按钮复用相同合同。
- 实机反馈与根因：功能流程正常，但“添加配置”“学习”和联动开关仍贴左；原因是横向 helper 使用 `NSStackView` 默认 `.gravityAreas`，空 spacer 只有低 hugging 而不会扩展，带 accessory 的行还未插 spacer。现统一使用 `.fill`，分栏行插入最低 hugging 的弹性间隔，需填充的配置下拉框单独扩展，尾部控件保持 required hugging/compression 并贴齐卡片右缘。
- 第二轮视觉根因：原卡片用 `controlBackgroundColor`、页面用 `windowBackgroundColor`，两者在浅色下近似且卡片没有语义边框/裁切，深色下圆角轮廓同样不可辨；配置按钮又单独设为 small/texturedRounded，与其他默认按钮分裂。
- 第二轮实现：共享 `SettingsCardView`、`SettingsPageBackgroundView` 和 `SettingsPageScrollView` 统一使用动态系统语义色、separator 边框、连续圆角及裁切，appearance 变化时实时更新；共享 `SettingsActionButtonStyle` 统一普通动作按钮的 regular/rounded 样式和最小高度，module 标题附件也复用 trailing 对齐。
- 第三轮视觉根因：窗口内容区和标签页内 page/scroll/document 同时绘制不同语义背景，tabView 四边留白处暴露外层颜色，页面内部又出现直角大矩形；卡片层本身是预期模块层，不应删除。
- 第三轮实现：窗口背景统一为 `underPageBackgroundColor`；普通页、USB、协同、显示器、诊断和关于页的 page/scroll/document 只作为透明承载层，不再绘制第二块画布；卡片继续使用 `controlBackgroundColor`、separator 边框、连续圆角和裁切。
- 第四轮视觉根因：`makeDisplayPage()` 和显示器重建路径把“显示器控制”的标题与刷新按钮放在 module header，而内容首项仍是 `separator()`，所以卡片正文最上方出现一条没有分隔语义的孤立横线。
- 第四轮实现：仅删除“显示器控制”卡片开头的分隔线，改为生产展示模型声明该卡片内容从联动开关开始；每台显示器卡片仍保留读取状态与具体控制项之间的有效分隔线，未全局改动 `separator()`。
- 第五轮视觉根因：协同“配置详情”中表单行使用固定 label 列且右对齐，导致“配置名称 / 对端地址 / 配对密码”文字视觉上比下方“对端输入源”、显示器列表和触发设备状态右缩；底部还保留了当前自动保存流程不需要的上移/下移按钮。
- 第五轮实现：新增共享表单行布局契约，表单 label 改为与卡片内容左边对齐，输入控件起始列和宽度仍由统一固定列维护；删除“上移/下移”按钮、样式、accessibility、布局占位、展示 action 和私有 action 方法，保留删除配置与自动保存状态。
- 第六轮视觉根因：“对端输入源”仍作为独立 section title 放在映射列表上方，虽然左基线已统一，但信息结构仍与上方表单行割裂。
- 第六轮实现：把“对端输入源”改为与配置名称等一致的左标题列，右侧使用完整映射列表容器；标题按容器 centerY 垂直居中，右侧列表从输入控件起始列展开，0 台显示器时仍显示安全空态且不出现独立标题。
- 第七轮视觉根因：即时保存状态仍嵌在配置详情卡片操作行里，成功态又以红字呈现，既占用卡片内部横向空间，也容易被理解为错误。
- 第七轮实现：复用原 `peerSaveStatusLabel` 与 `persistDocument` 保存结果，把唯一保存状态迁移到协同页内容底部；成功态为系统 checkmark 图标 + 次级文字“已保存”，失败态为红色错误图标 + “保存失败，已恢复”，并补充 VoiceOver label/value。配置详情卡片内不再保留重复保存状态。
- 第八轮视觉根因：上一轮把保存状态放到协同页滚动内容末尾，仍属于 `NSScrollView` 的 documentView，长内容或滚动时不会固定在窗口底部。
- 第八轮实现：新增窗口级固定 footer stack，`tabView` 在 footer 上方结束；`peerSaveStatusRow` 只在协同标签显示，并与全局错误提示共同锚定到窗口底部。展示模型改为 `windowFooterRows`，并明确 `scrollContentFooterRows` 为空，避免再次把保存状态放回滚动内容。
- 第九轮视觉根因：`loadSelectedProfileFields()` 在磁盘加载和配置切换时无条件投影 `.saved`，而 footer 可见性只判断“协同标签 + 有当前配置”，导致没有任何保存事件也常驻“已保存”，状态反馈失去可信度。
- 第九轮实现：增加可注入、可取消的纯 `SettingsSaveFeedbackController`。初始和磁盘加载保持隐藏，切换标签/配置只清除短暂成功态；仅 `persistDocument` 写盘成功后显示绿色 `checkmark.circle.fill` 与“已保存”约 2 秒。连续成功取消旧任务并以 generation 防止旧回调提前隐藏新提示；失败取消隐藏计划并持续显示红色“保存失败，已恢复”，跨标签/配置切换保留，直至下一次真实成功；窗口关闭和控制器释放均安全取消。footer 继续与 `tabView` 同级、位于所有滚动 documentView 外，并改为左对齐。
- 第十轮审核根因：`persistDocument` 是 USB、显示器与协同共用的全局入口，第九轮在入口内无条件记录保存结果，使非协同写盘也污染协同 footer；之后进入协同页时可能显示与协同无关的成功或失败。
- 第十轮实现：为持久化入口增加显式 `SettingsSaveFeedbackScope`，默认 `.none`；只有协同 profile 编辑/启用、添加、删除和确认 endpoint 的调用点传 `.collaboration`。路由由纯状态模型处理，不读取当前标签猜测来源；USB、显示器、全显示器联动等成功或失败继续只走既有全局 validation 反馈，绝不改变协同保存状态。
- 第十一轮视觉根因：USB“对端输入源”仍把同一文案作为卡片外部模块标题，并让映射行占满整卡 590 点；协同配置详情已使用左标签列 + 右列表容器的 90/490 两列表单合同，两个入口视觉结构不一致。
- 第十一轮实现：USB 映射卡片取消外部标题，只在卡片内保留一次“对端输入源”；USB 与协同共同调用生产 `labeledVerticalControlRow`，左标签按右侧完整列表容器 `centerY`，不计算行数偏移。USB 右列新增与协同一致的列表/空态容器，映射行宽收敛到共享 490 点控制列；独立卡片、圆角、背景、间距、稳定 ID、显示器名称和输入框宽度均保持。
- 第十二轮结构根因：USB 的自动切换与对端输入源、协同的当前配置与配置详情属于同一配置流程，继续各占一张卡会制造无必要的模块边界；生产投影仍保留三组时也会让测试与新 UI 结构不一致。配置名称行并不存在固定 490 点字段与开关的硬约束冲突，真实问题是字段和弹性 spacer 并列，spacer 占据剩余空间。
- 第十二轮实现：USB 的映射列表通过语义 separator 并入自动切换卡，协同的选择行通过 separator 并入“配置”卡；两页生产投影均从三组收敛为两组，删除旧映射/选择/详情组 ID，并以显式 separator row 固定内部顺序。新增通用尾部附件表单行：顶层只包含 90 点标签与 490 点右列，右列内字段低 hugging、尾部开关或按钮 required，从结构上消除窄字段与列外附件竞争。
- 第十三轮安全根因：输入源完整性把“每台都有映射”误当为启用条件，底层整数校验又把 `0` 当成可写值，导致用户无法表达“跳过这台显示器”，旧 `0` 还可能抵达 VCP `0x60`。现 USB/协同都把空值建模为映射缺失，只执行 `1...65535` 的显式映射；至少一台有效映射即可启用，其余显示器跳过。USB 运行时按现行 `contracts/usb-switch-v1` 把 nil、0、负数和越界值统一投影为无副作用 `missing_mapping` 报告，没有新增平台私有 reason，也没有修改共享合同。旧 `0` 在加载时归一为缺失；输入源服务、DDC 路由及原生后端各自再次拒绝 0、负数与越界值，避免绕过上层验证。
- 第十四轮反馈根因：既有状态机只保存单个协同状态，USB 即时保存没有可信反馈；直接复用单状态又会让两页互相污染。现同一可注入调度器按 `.usb` / `.collaboration` 分别维护状态、generation 与隐藏任务；只有显式 scope 且文档真实变化的持久化结果触发对应页 footer，其他设置使用 `.none`。失败取消定时器并持续，下一次同 scope 成功恢复绿色并约 2 秒隐藏。
- 协调端复查发现：完整 XCTest 首次出现 1 项间歇失败，`InputSourceSwitchingTests.testResolverFailureIsAttributedToStableIDAndDoesNotSkipNextTarget` 固定断言不同显示器并发 resolver 调用顺序为 A→B；生产并发设计没有也不应有该顺序合同，结果归因才是稳定合同。
- 稳定性修复：只调整测试 recorder 快照和断言，验证 `selector-a`/`selector-b` 各解析一次且集合完整、`outcomes` 继续按输入顺序和 stable ID 归因、只有 `selector-b` 发生 write；未修改生产输入源并发、USB、协同或 DDC 逻辑。
- 适配：两页改为 AppKit 滚动内容区；长显示器名称保留同型号序号，输入源字段固定紧凑宽度；补充输入控件、操作按钮和动态映射的 VoiceOver 标签，继续使用系统语义颜色。
- 行为边界：即时原子保存、失败回退、USB 学习、v2 协同、网络与并发失败隔离保持；只把输入源值合同收紧到显式非零安全范围，并允许未配置显示器安全跳过。DS-023 详细诊断默认关闭、DS-024 托盘静态入口清理均未回退。
- 自动验证：USB-001～016 公共向量按原始 expectedActions 逐条比较且不做筛选；完整 XCTest 194/194 通过。新增 fake 覆盖 USB 三台中一台留空只写两台并报告 `missing_mapping`、旧/输入 0 零写入且同样使用既有 `missing_mapping`、协同空映射跳过、最终 DDC 路由拒绝 0，以及 USB/协同保存反馈初始隐藏、成功定时隐藏、连续重置、失败持续、失败后成功和跨 scope 隔离；调度测试不使用真实 sleep。既有布局、失败隔离和诊断回归继续通过。
- 构建验证：合入 `origin/main@e23417738bab1c1abf8df115584b081fdc60efd8` 后，Release `./macOS/scripts/build-app.sh` 通过，使用本机有效 Apple Development 身份签名；App、打包暂存副本与 ZIP 解压副本均通过脚本内 `codesign --verify --deep --strict`，额外 App/解压副本严格验签与 ZIP 完整性通过。测试包 SHA-256 `7ba6068a886d86c090a5acbb4866f3ea74c199169d755c79b52d543e039c1fbb`。
- 待验证：窄窗口、0/1/2/3+ 台真实显示器下 USB/协同映射留空与部分填写、浅色/深色、键盘导航、VoiceOver，以及两页真实编辑后的隔离保存反馈，仍需 GUI 验收；不通过实机写入 0 验证安全门。
- 安全边界：未执行真实 DDC、USB、网络、唤醒或输入源动作；未修改协议、schema、版本、系统权限或签名配置。

## 上一状态：DS-023 + DS-024 组合验收

- 日期：2026-08-31
- 分支：`codex/macos-tray-empty-group`
- 堆叠基线：`origin/codex/macos-diagnostic-recording-toggle@d30516f`
- 实现提交：`606f3164d3d3967753e2a61d72ad4504dedd95b0`
- 托盘收敛提交：`37f8a74f76ffb5ea05ca86db1cc29a332f15f7c1`
- 前置诊断提交：`bef1ca9ccd44539d627a9f20894cb1e5908ca2c6`
- 组合合并提交：`df35036e8af4e2c27eef0117c46d9c17463c68e9`
- PR：[#64](https://github.com/maizihk/DisplaySwitch/pull/64)，目标分支改为 `codex/macos-diagnostic-recording-toggle`，保持开放等待组合 GUI 验收。
- CI：当前无检查；macOS workflow 只监听目标为 `main` 的 PR。本任务不手动触发 `workflow_dispatch`，待前置 PR 依次合并并将 #64 改为 `main` 后运行最终 CI。
- 组合原因：PR #63 与 #64 原为共同基线 `53024bb` 上的兄弟分支，旧 #64 测试包没有包含 DS-023，导致详细诊断门控和简洁 DDC 状态回退；本轮通过普通 merge 建立 DS-023 → DS-024 堆叠关系，不改写历史。
- 根因：`DisplaySettingsSemantics.trayCommands` 已正确过滤功能开关和“在托盘显示”，但 `rebuildDisplayMenuItems` 在过滤结果为空时仍无条件创建显示器 `NSMenuItem` 与子菜单，产生只有标题的空分组。
- 追加根因：托盘 `linkedItem.state` 同时被用作滑杆联动业务真值，不能在隐藏该入口后继续保留；检测项还承担托盘进度文案，诊断跳转 action 只服务托盘入口。
- 实现：新增纯 `TrayDisplayMenuProjection`，先按稳定显示器身份生成可见分组；只有至少一个托盘控制项时才交给 AppKit 创建显示器标题和子菜单。
- 菜单收敛：静态托盘动作只保留“设置…”和“退出”；联动、检测和诊断预览仅移除托盘入口，设置窗口中的联动开关、检测按钮、诊断页及复制功能保留。
- 联动与分隔线：`setControl` 直接读取持久 `linkAllDisplays`；动态协同/显示器区域为空时隐藏唯一分隔线，避免孤立或重复分隔线。
- 行为边界：有可见控制项的显示器名称、滑杆和值以及协同菜单保持不变；未按品牌、型号、数量或枚举顺序特判。
- 诊断边界：“常规”保留默认关闭的详细诊断开关；关闭时显示器页只展示简洁读写结果且不记录详细轨迹，开启后才记录并进入诊断预览，任意切换清空 DDC、输入源和协同会话记录。
- 自动验证：DS-023/DS-024 定向回归 33/33、完整 XCTest 159/159 通过；仅有既存 InputSource QoS runtime warning，本任务未修改该路径。
- 构建验证：Release `build-app.sh` 通过；输出 App 与组合 ZIP 解压副本均通过 Apple Development 完整信任链严格验签。
- 测试包：`macOS/outputs/DisplaySwitcher-DS-023-DS-024-combined-macOS-test.zip`，SHA-256 `fb0a8e3e265718dc71052448d6d92dd25c08f5dfa9623e783b68af8ee016722e`；此前 DS-023 与 DS-024 单项测试包及哈希均作废。
- 待验证：真实托盘只剩动态协同/可见显示器、设置和退出；全部动态内容为空时无孤立分隔线；设置页联动、检测和诊断页继续可用。
- 安全边界：未执行真实 DDC、USB、网络、唤醒或输入源动作，未修改协议、schema、版本、系统权限或签名配置。

## 堆叠前置任务：DS-023 按需详细诊断记录

- 日期：2026-08-31
- 分支：`codex/macos-diagnostic-recording-toggle`
- 堆叠基线：`codex/macos-stable-local-signing@53024bb`；本任务 PR 应以该分支为 base，待 PR #62 合并后再改为 `main`。
- 实现提交：`bef1ca9ccd44539d627a9f20894cb1e5908ca2c6`
- PR：[#63](https://github.com/maizihk/DisplaySwitch/pull/63)，保持开放等待用户 GUI 验收。
- 原因：显示器页直接拼接 DDC 内部诊断，同时 DDC、输入源和协同记录器始终工作，导致正常使用也持续保留排障轨迹；诊断采集与用户状态展示没有边界。
- 实现：“常规”增加默认关闭的全局开关；关闭时只保留基本操作状态，开启后才记录详细轨迹；任意切换清空三类会话记录。显示器页只展示单行读取/写入结果，内部 transport、chip、offset、attempts、checksum、IOReturn 和 rebuild 仅在开启后的诊断预览出现。
- 安全边界：开关是本机 `UserDefaults` 偏好，不修改 schema、协议或硬件路径；诊断预览仍为只读，自动测试未访问网络、USB、DDC、唤醒或输入源。
- 自动验证：完整 XCTest 153/153 通过；已知 InputSource QoS runtime warning 仍存在且测试通过，本任务未修改该调度路径。
- 构建：Apple Development 签名测试包 `DisplaySwitcher-DS-023-diagnostic-toggle-macOS-test.zip`，SHA-256 `bc47d960258a0195172317c65c2d70c95920e84cff0b93d2b090c896f2a71c3d`；输出 App 与 ZIP 解压副本均通过完整信任链严格验签。
- CI：workflow 仅监听 base=`main` 的 PR，因此堆叠 PR #63 当前不会自动触发；不得用 `workflow_dispatch` 替代最终验证，PR #62 合并并将 #63 改为 `main` 后再检查正式 CI。
- 待验证：真实 GUI 中确认开关默认关闭、关闭时预览无详细轨迹、开启并复现后出现轨迹、再次关闭后旧轨迹消失，以及显示器页状态保持单行简明。

## 上一任务：DS-022 稳定本地开发签名

- 日期：2026-08-31
- 分支：`codex/macos-stable-local-signing`
- 基线：`origin/main@c7c08f999d4c8d58c37401379e15f60ad34969d9`
- 实现提交：`e0da1296b43054dfd7a6dc571484d32eafac4709`
- PR：[#62](https://github.com/maizihk/DisplaySwitch/pull/62)
- CI：macOS run `33376900709` 全绿；Debug、149 项 XCTest、Release、打包、严格验签及 artifact 上传通过。
- 根因：持续使用 ad-hoc 签名并从不同解压路径启动测试包，不能为 macOS 本地网络权限提供稳定的 Apple 代码签名身份，造成大量同名权限记录；本机最初还只有已过期的旧 WWDR 中间证书，导致新 Apple Development 身份无法建立可信链。
- 本机准备：用户已将 WWDR G3 导入登录钥匙串，`security find-identity -p codesigning -v` 确认 1 个有效 Apple Development 身份；证书和私钥不进入仓库。
- 实现：`build-app.sh` 在可选环境变量设置时使用有效钥匙串身份，未设置时保持 ad-hoc；三份 App 均严格验签，身份模式额外拒绝 ad-hoc 或缺少 TeamIdentifier 的结果。
- 自动验证：完整 XCTest 149/149 通过；默认 ad-hoc 与 Apple Development 两种 Release 构建成功；输出 App、打包副本及 ZIP 解压副本均通过 `codesign --verify --deep --strict`，身份模式确认包含 TeamIdentifier 且不是 ad-hoc。
- 测试说明：完整套件首次运行有一项并行 resolver 调用顺序断言波动，单项复跑和随后完整 149 项复跑均通过；没有为签名任务修改输入源并发行为。
- 使用边界：Apple Development 只用于同一开发 Mac，不替代 Developer ID、公证或正式发布；测试 App 固定替换到 `/Applications/DisplaySwitcher.app`，不会自动清理已有权限记录。
- 待验证：固定路径替换后的本地网络权限复用；本任务未修改 TCC，也未执行网络、USB、DDC、唤醒或输入源动作。

## 上一任务：DS-021 发布准备事实同步

- 日期：2026-08-31
- 分支：`codex/docs-ds-021-release-readiness`
- 基线：`origin/main@ee6bc5bacc582841351c4b89b23ae842151a21cc`
- PR：[#61](https://github.com/maizihk/DisplaySwitch/pull/61)
- 范围：仅公共兼容性、清单与交接文档；不修改 macOS 运行时、协议、schema、合约、workflow、版本或硬件状态。
- 主线集成：PR [#59](https://github.com/maizihk/DisplaySwitch/pull/59) 已合并为 `ee6bc5bacc582841351c4b89b23ae842151a21cc`；macOS run `33316481986` 全绿。
- 用户验收：三台显示器诊断状态均保留成功；内建 HDMI、直连 C2DP、扩展坞 HDMI 读取通过；C2DP 诊断样本 3/3，C2C 2/3。
- 剩余边界：DS-010 的真实 TCC 允许/拒绝/重新允许、通用浅深色/键盘/辅助功能，以及清单中明确保留的未覆盖硬件场景。

## 上一任务：M-006 诊断与脱敏预览

- 日期：2026-08-30
- 功能：M-006 / 诊断与脱敏预览
- 分支：`codex/macos-m006-diagnostics`
- 基线：`origin/main@0ddf9ae`
- 实现提交：`21dcbe3`；诊断状态生命周期修复：`9c09212`、`7e56bf6`
- PR：[#59](https://github.com/maizihk/DisplaySwitch/pull/59)，已合并为 `ee6bc5bacc582841351c4b89b23ae842151a21cc`
- 修复版 CI：macOS run `33316481986` 全绿；149 项 XCTest、Release 打包、严格验签和 artifact 上传均通过

## M-006 原因与决策

- 现有输入源与协同诊断由两个菜单项直接写入剪贴板，用户无法在复制前核对内容，也没有涵盖版本、协议、USB、显示器匹配和 DDC 后端能力的统一快照。
- 诊断页只读取配置快照与会话内存状态；刷新和复制均不发网络请求，不执行 USB、唤醒、DDC 写入或输入源切换。
- 报告不输出配置名称、主机地址、配对码、endpoint、USB 标识、显示器原始 UUID 或本机路径。对端、显示器、会话和操作使用会话内 `P`、`D`、`S`、`O` 匿名编号。
- 菜单只负责打开诊断预览；只有诊断页的“复制诊断”按钮会复制，而且复制内容与当前可见预览完全一致。
- 首版实机验收发现按 D1、D2、D3 依次读取后，统一诊断只保留 D3 成功。根因是每次显式 DDC 操作前的全量重新枚举把所有已匹配显示器的最后操作状态覆盖为 `idle`，显示器页自身保存的成功文本未受影响。
- 修复后，相同 selector、service identity 和传输类型的重新枚举保留最后操作结果；service、接口或匹配状态变化时仍重置，避免把旧链路成功状态错误关联到新链路。

## M-006 实现与自动验证

- 新增统一 `DiagnosticReport`，报告应用版本、架构、协议与配置安全状态、协同配置状态、USB 状态、DDC 后端能力、显示器匹配与会话诊断。
- 设置窗口新增第六个“诊断”页，提供只读可选择的等宽文本预览、刷新与复制操作。
- 输入源诊断操作 ID 由随机 UUID 改为会话内 `O1`、`O2` 编号；既有协同诊断继续使用匿名标识。
- 新增脱敏测试，注入私网 IP、配对码、UUID、USB 引用以及配置、显示器和设备名称，验证报告均不泄露，同时保留决策所需状态。
- 新增三项 DDC 诊断状态回归测试，覆盖相同绑定保留结果、service identity 变化重置和传输类型变化重置。
- 本机 Command Line Tools 环境以 `swiftc -warnings-as-errors -typecheck` 完成全部 macOS 正式 Swift 源码类型检查。此环境没有完整 Xcode 和 XCTest SDK，因此本机未声称运行 XCTest 或打包。
- PR #59 修复版 CI 已完成 149/149 XCTest、Debug/Release 构建、`build-app.sh`、`codesign --verify --deep --strict` 和 artifact 上传。

## M-006 尚需 GUI 验证

1. 浅色和深色模式打开设置，确认六页导航、诊断预览和按钮布局正常。
2. 从菜单选择“查看诊断预览…”，确认只打开预览且不会自动改写剪贴板；点击“复制诊断”后再核对剪贴板与可见文本一致。
3. 人工检查真实配置生成的预览不含 IP、配对码、UUID、USB 标识、显示器原始设备标识或本机路径。
4. 依次读取三台显示器，重新打开诊断页；D1、D2、D3 均应保留各自最后一次 `read-succeeded`，而不是只有最后读取的显示器成功。
5. 本任务未执行真实 USB、唤醒、输入源切换或协同网络探测。

## M-006 实机验收结果

- 用户使用修复版依次读取三台显示器后重新打开诊断页并复制预览，D1、D2、D3 均保留各自的 `read-succeeded`。
- D1 内建 HDMI 保留 `offset 0 · attempts 1 · checksum standard`；D2 直连 C2DP 保留 `offset 0x51 · attempts 1 · checksum legacy`；D3 扩展坞 HDMI 保留 `offset 0 · attempts 11 · checksum standard`。
- 导出文本未出现 IP、配对码、endpoint、显示器 UUID、USB 标识或本机路径；对端与显示器继续使用 `P1`、`D1`、`D2`、`D3` 会话匿名编号。
- 诊断状态生命周期修复复验通过，M-006 满足合并条件；通用浅色/深色、键盘和辅助功能检查仍归 DS-007 总体验收，不伪记为本轮已完成。

## M-006 修改文件

- `macOS/Sources/DisplaySwitcher/InputSourceSwitching.swift`
- `macOS/Sources/DisplaySwitcher/DDCBackend.swift`
- `macOS/Sources/DisplaySwitcher/NativeDDC.swift`
- `macOS/Sources/DisplaySwitcher/PublicPresentationModels.swift`
- `macOS/Sources/DisplaySwitcher/SettingsWindowController.swift`
- `macOS/Sources/DisplaySwitcher/main.swift`
- `macOS/Tests/DisplaySwitcherTests/InputSourceSwitchingTests.swift`
- `macOS/Tests/DisplaySwitcherTests/DDCBackendTests.swift`
- `macOS/Tests/DisplaySwitcherTests/PublicPresentationModelsTests.swift`
- `macOS/DEVELOPMENT_CHECKLIST.md`
- `handoffs/macos.md`

## 上一任务：DS-020 扩展坞 HDMI Get VCP 校验策略

- 日期：2026-08-30
- 功能：DS-020 / 扩展坞 HDMI Get VCP 校验策略
- 基线：`origin/main@edeacd0`
- 实现提交：`b2f22d7`；实机验收记录：`71081ab`
- PR：[#57](https://github.com/maizihk/DisplaySwitch/pull/57)，已 squash 合并为 `aeadc9d`
- CI：macOS run `33313325787` 全绿；Debug、145 项 XCTest、Release 打包、验签和 artifact 均通过

## DS-020 原因与决策

- 第二台显示器经 USB-C 扩展坞 HDMI 接入，但当前 IORegistry 拓扑只把上游链路分类为 `typec-dp-alt`。其失败回复包含旧 Get VCP 请求的 `FD` 校验字节，与 DS-019 已确认的“显示器未接受请求、驱动读回请求或无关帧”证据一致。
- 不能按显示器名称、第二台、扩展坞品牌或枚举顺序写死，也不能把全部 Type-C/DP 改成标准校验，因为第一台直连 C2DP 已连续严格成功。
- 因此先用当前显示器当前 service 的首选策略；严格失败且请求写入未被拒绝时，再从最后失败 offset 以另一校验方式重试。成功立即停止，并把 offset + 校验策略绑定当前 selector/service/transport 缓存。

## DS-020 实现与验证边界

- 新增纯校验策略 runner：默认保留 Type-C/DP 的 legacy 帧，失败后尝试 DS-019 已验证的 standard 帧；缓存 standard 后下次从该策略起步，失败仍可回到 legacy。
- service identity 或 transport 变化时既有读取偏好自动失效；同型号显示器仍保持一对一 selector/service 匹配。
- 设置页诊断增加 `checksum legacy` 或 `checksum standard`，便于实机确认实际胜出策略。
- 写入、输入源 VCP `0x60`、USB、协同网络和共享协议未修改；自动测试不访问真实显示器。
- DDC 专项 XCTest 60/60、完整 XCTest 145/145 通过；Release `build-app.sh`、App 与 ZIP 解压后严格 codesign、ZIP 完整性验证通过。
- 测试包：`macOS/outputs/DisplaySwitcher-DS-020-dock-hdmi-read-macOS-test.zip`；SHA-256 `f85f4637f6a873a5217b460fcb2f3fbd40b0c0351e3466e877f88469e82fb5e3`；大小 660625 bytes。

## DS-020 实机验收结果

- 用户截图确认内建 HDMI 为 `read-succeeded · offset 0 · attempts 1 · checksum standard`。
- 第一台直连 C2DP 为 `read-succeeded · offset 0x51 · attempts 1 · checksum legacy`，既有成功路径没有回归。
- 第二台 USB-C 扩展坞 HDMI 虽枚举为 `typec-dp-alt`，首次读取在 legacy 严格失败后以 `offset 0 · attempts 11 · checksum standard` 成功，证明下游 HDMI 需要标准校验和。
- 用户继续读取后确认只有第一次较慢、后续明显加快，符合成功的 `standard + offset 0` 偏好在当前 selector/service/transport 上命中缓存。
- DS-020 满足合并条件；结论是动态链路策略差异，不是显示器型号、枚举序号或固定接口映射。

## DS-020 用户实机验收

1. 完全退出 BetterDisplay，运行 DS-020 测试包。
2. 第一台直连 C2DP 读取 3 次，应继续显示 `checksum legacy` 且严格成功。
3. 第二台 USB-C 扩展坞 HDMI 读取 10 次；若 standard 是根因，首次可能先经历 legacy 回退，成功后应显示 `checksum standard`，后续读取从缓存策略起步。
4. 本轮不需要调节亮度或切换输入源；写路径没有变化。

## 上一任务：DS-019 内建 HDMI Get VCP 请求校验和

- 日期：2026-08-30
- 功能：DS-019 / 内建 HDMI Get VCP 请求校验和
- 堆叠基线：`codex/macos-ds-017-production-read-transactions@85691cf`
- 分支：`codex/macos-ds-017-production-read-transactions`
- 实现提交：`8ed8830`；实机验收记录为本次后续提交
- PR：[#56](https://github.com/maizihk/DisplaySwitch/pull/56)，面向 `main` 的最终净状态；等待 CI 通过后 squash 合并

## DS-019 原因与决策

- DS-018 实机中小米内建 HDMI 连续 20 次读取全部失败，同一构建的 Dell C2DP 保持严格成功；service 生命周期假设被否定，因此本任务完整撤回 service 复用实现。
- 旧公开 AppleSiliconDDC 对单字节 Get VCP 请求使用 `chipWriteAddress` 作为校验和种子，却漏掉实际写入目标地址 `0x51`。当前代码由此发送 `82 01 10 FD`；包含 `0x51` 的标准帧应为 `82 01 10 AC`。
- 既有 HDMI 诊断曾把回复解析为 `payloadLength=0x82 / opcode=0x01 / result=0x10 / command=0xFD`，字段与本机错误请求逐字对应。这说明显示器没有接受请求，ReadI2C 随后读回了请求或无关数据，不是权限、offset、service 生命周期或严格回复校验问题。
- 静态审计 BetterDisplay 当前生产二进制确认普通 Get VCP 构造校验和时同时异或 chip 写地址和 `0x51`。动态 interpose 受运行时保护限制，未取得动态调用记录，因此不把动态验证写成已完成。

## DS-019 实现与自动验证

- 新增纯 `NativeDDCRequestPacketBuilder`，由调用点显式决定校验和是否包含数据地址，不再用 `request.count == 1` 隐式推断。
- 内建 HDMI Get VCP 使用包含 `0x51` 的标准校验和；已实机稳定的 Type-C/DP Get VCP 保留旧 Apple Silicon 兼容帧。Set VCP 一直包含 `0x51`，本轮输出字节不变。
- 删除 DS-018 的 service 复用模型、发现逻辑和测试，恢复每次显式硬件操作根据当前拓扑新建 service。
- 帧测试固定 HDMI Get VCP=`82 01 10 AC`、Type-C/DP Get VCP=`82 01 10 FD`、Set VCP 亮度 100=`84 03 10 00 64 CC`。
- DDC 专项 XCTest 56/56；完整 XCTest 141/141。完整测试仍报告一条既有输入源并发 QoS 警告，测试通过，本任务未修改该调度逻辑。
- Release `build-app.sh`、adhoc 签名、`codesign --verify --deep --strict` 与 ZIP 完整性验证通过。

## DS-019 测试包与实机边界

- 测试包：`macOS/outputs/DisplaySwitcher-DS-019-hdmi-getvcp-checksum-macOS-test.zip`
- SHA-256：`f3f3ef2c9f64b2f6480d692a45228da52190ad5750ace79062836ed581b149c4`
- 大小：656466 bytes。
- 完全退出 BetterDisplay 后，先对小米内建 HDMI 连续读取 20 次，记录成功次数与 attempt；再对 Dell C2DP 连续读取 3 次，必须保持第 1 次严格成功。
- 本轮无需输入源切换；Set VCP 字节和写路径未变。小米仍 0 次成功或 Dell 出现回归时不得合并。

## DS-019 实机验收结果

- 用户完全退出 BetterDisplay 后确认：小米内建 HDMI 连续 20/20 次严格读取成功，Dell C2DP 连续 3/3 次严格读取成功。
- 首张验收截图中两条链路均为 `read-succeeded`、`chip 0x37`、`attempts 1`；HDMI 使用 offset 0，C2DP 使用 offset 0x51，符合各自传输策略。
- 根因确认：内建 HDMI 单字节 Get VCP 请求漏算写入目标地址 `0x51`，显示器此前不接受 `82 01 10 FD`；改为 `82 01 10 AC` 后稳定回复。
- DS-019 满足合并条件；DS-018 的 service 复用仍保持撤回状态，不作为修复的一部分。

## 上一任务：DS-018 IOAVService 生命周期稳定化

## DS-018 原因与决策

- DS-017 已证明内建 HDMI 能偶尔得到严格 DDC/CI 回复，但随后连续 20 次失败；增加完整事务重试只是在随机数据流中提高撞帧概率，不是可靠性根因。
- BetterDisplay 的能力查询是独立的 MCCS `0xF3/0xE3` 分块事务。它能获得能力表不能证明该查询是亮度读取前置，因此本轮不加入“能力预热”或宽松校验。
- 更关键差异是 service 生命周期：BetterDisplay 在全局串行 DDC 队列中长期持有同一 `IOAVService`；DS-015 为防止旧拓扑串台，在每次操作前重验拓扑时也每次重新创建并替换 service。退出重开偶尔恢复及第 8 次才撞到有效帧均与该差异一致，但是否为根因仍以本轮实机结果为准。

## DS-018 实现与自动验证

- 每次显式 DDC 操作仍重新枚举在线 CoreDisplay 与 IORegistry 当前拓扑，不回退到历史品牌、名称、端口或枚举顺序匹配。
- 当前 selector、registry service identity、transport、chip 与在线状态均未变化时，枚举阶段直接沿用现有 `IOAVService`，不再调用 `IOAVServiceCreateWithService`；仅 service 枚举位置变化不会触发替换。
- 热插拔、接口/transport/chip、registry identity、在线状态变化，或现有失败恢复主动失效后，才按当前拓扑创建新 service。
- DDC 请求帧、offset、重试和等待、严格 validator、Set VCP、输入源、USB、网络与协议均未修改。
- DDC 专项 XCTest 55/55；完整 XCTest 140/140。首次完整运行有一项既有输入并发顺序测试波动失败，单项复跑及第二次完整运行通过；本任务未修改该调度逻辑。
- Release `build-app.sh`、adhoc 签名、`codesign --verify --deep --strict` 与 ZIP 完整性验证通过。

## DS-018 测试包与实机边界

- 测试包：`macOS/outputs/DisplaySwitcher-DS-018-persistent-service-macOS-test.zip`
- SHA-256：`31732e52969bd414af6bd522b22648290925304b18f983bdcb9421591895ade2`
- 必须完全退出 BetterDisplay，首次启动测试包后保持应用不退出：先对小米内建 HDMI 连续读取 20 次，记录成功次数与 attempt；再对 Dell C2DP 连续读取 3 次，必须保持严格成功。
- 本轮无需输入源切换；写路径完全未改。任何 C2DP 回归或 HDMI 仍无可靠性改善都不得合并。

## DS-018 实机结果

- 用户完全退出 BetterDisplay 后，对小米内建 HDMI 连续读取 20 次，严格成功 0 次；同一构建中 Dell C2DP 保持严格成功。
- 结论：持久复用 IOAVService 没有任何改善，service 生命周期不是当前 HDMI 读取失败的根因；实现已由 DS-019 撤回，不得合并 DS-018。

## 上一任务：DS-017 内建 HDMI 生产读取事务

## DS-017 原因与决策

- 当前公开 AppleSiliconDDC 源码仍是旧的“双写后单读”实现，但 BetterDisplay 5.0.3 生产二进制已经改成最多 8 次完整的“单写、等待、单读”事务；此前只改写次数的 DS-016 没有复刻这个状态机，不能用于否定该根因。
- 生产二进制中的 `0x50` 是独立的 `ddc2ab` 备用寻址，说明文字明确主要用于部分 LG 输入源控制；普通亮度 Get VCP 继续使用标准 `0x51` 请求寻址，未增加盲探。
- 用户当前的 Dell C2DP 已恢复严格读取，因此本轮只修改内建 HDMI；Type-C/DP 和所有纯写路径保持原样。

## DS-017 实现与自动验证

- 内建 HDMI 最多执行 8 次完整事务：每次单次 WriteI2C，等待 10 ms，再单次 ReadI2C；严格失败后等待 5 ms 再重试，每次使用全新 11 字节零缓冲区。
- 收到首个严格有效回复立即结束；失败继续保留严格 checksum、opcode、command、范围校验，不接受坏回复，不覆盖可信缓存。
- DDC 专项 XCTest 54/54，完整 XCTest 139/139；既有 USB 并发测试有 QoS 提示但通过。
- Release `build-app.sh`、adhoc 签名及 `codesign --verify --deep --strict` 通过。
- 未执行真实 DDC、输入源切换、USB、网络或唤醒；未修改协议或系统权限。

## DS-017 测试包与实机边界

- 测试包：`macOS/outputs/DisplaySwitcher-DS-017-hdmi-production-read-macOS-test.zip`
- SHA-256：`9f11ca8deca75c7d3edb87bee324cb7e0997ecd2a4de54f94f57339d72fd1a3d`
- 大小：661152 bytes。
- 先对 Dell C2DP 连续读取 3 次，必须保持严格成功；再对小米内建 HDMI 连续读取 10 次，记录严格成功次数与数值。最后做一次输入源切换，确认纯写路径无回归。
- 任一已成功路径回归时立即停止，不合并；只有小米获得严格 DDC/CI 回复才确认本根因。

## DS-017 首轮实机结果

- 用户截图确认小米内建 HDMI 的前 3 次完整事务均被严格校验拒绝为非 DDC 数据，第 4 次得到 `strict-valid` 亮度回复，读数为 100；这证明 HDMI service 可读取，但回复通道会混入无关帧，完整事务重试是必要条件。
- 同一构建中的 Dell C2DP 保持第 1 次严格读取成功，读数为 100；本轮没有复现此前全局改单写导致的 Type-C/DP 回归。
- 当前只确认“严格读取可以成功”，尚未获得连续多次点击的成功率统计；在稳定性数据完成前保持分支未合并。

## 上一任务：DS-015 IOAVService 拓扑绑定

## DS-015 原因与决策

- 旧枚举在整棵 IORegistry 上递归遍历，并用一个可变的 `currentFramebuffer` 把随后遇到的 `DCPAVServiceProxy` 归给“最近出现”的 framebuffer；结果依赖遍历顺序，接口变化或同型号多屏时可能选错 service。
- CoreDisplay 当前 framebuffer 与 IOAVService 当前 endpoint 是更强的系统拓扑证据。实现只接受当前在线 `IODisplayLocation`，并按 endpoint 一对一匹配；缺失、重复或歧义时明确不可用，不用名称、品牌、顺序或历史缓存猜测。
- Apple Silicon 当前系统拓扑中，内建 HDMI framebuffer `disp0` 对应 service endpoint `dispextE`；数字 `dispextN` 仅对应同名 service。这是平台节点关系，不是显示器型号规则。

## DS-015 实现

- framebuffer 与 DCPAV service 分别独立枚举，再由纯拓扑匹配器关联，删除“相邻节点”推断。
- CoreDisplay `IODisplayLocation` 必须精确命中当前 framebuffer；匹配后的 service metadata 才参与稳定显示器身份匹配。
- 显示器身份匹配改为双向唯一最佳：同型号等分候选、同一 service 被多个显示器竞争时均安全拒绝。
- 每次设置页显式 DDC 读写前重新发现当前 service；重连或接口变化不会继续使用旧 IOAVService、transport 或读取偏好。
- DDC/CI 请求格式、chip/offset、读取安全策略、Set VCP、输入源切换、USB、网络与协议均未改变。

## DS-015 自动验证

- DDC 专项 XCTest：54/54。
- 完整 XCTest：139/139；一条既有 USB 测试产生 QoS 性能提示，测试通过。
- `./macOS/scripts/build-app.sh` Release 构建、打包及 `codesign --verify --deep --strict macOS/outputs/DisplaySwitcher.app` 通过。
- 自动测试覆盖 M4 `disp0 -> dispextE`、数字 `dispextN`、枚举反序、同型号歧义、重复/未知 endpoint、安全拒绝以及接口变化后的重新绑定。
- 未执行真实 DDC、输入源切换、USB、网络或唤醒，未修改系统权限。

## DS-015 尚需用户实机验证

1. 小米显示器保持内建 HDMI，连续执行多次显式“读取 DDC 参数”，确认绑定到当前 HDMI service；读取协议是否受系统限制仍与 service 绑定分开判断。
2. 两台同型号显示器分别读写一次，确认操作始终落到目标物理显示器，不串台。
3. 热插拔或把同一显示器在 HDMI、USB-C/DP 间切换后刷新，再执行显式读取，确认旧 service 失效且重新绑定。
4. 输入源切换路径不属于本次修改，但应做一次最小回归，确认现有同时切换行为未退化。

## DS-015 修改范围

- `macOS/Sources/DisplaySwitcher/DDCBackend.swift`
- `macOS/Sources/DisplaySwitcher/NativeDDC.swift`
- `macOS/Tests/DisplaySwitcherTests/DDCBackendTests.swift`
- `macOS/DEVELOPMENT_CHECKLIST.md`
- `handoffs/macos.md`

## 上一任务：DS-014 内建 HDMI 原生 DDC 读取收敛

## DS-014 收敛结论

- 实机已经证明：内建 HDMI 的既定 `chip = 0x37` 下，offset 0 与 0x51 的系统调用虽返回成功，但回复均未通过严格 DDC/CI 校验，其中包含 EDID-like 数据；该连接当前只验证 Set VCP 写入可用，读取不可用。
- 同一构建中的 Type-C/DP 严格成功样本证明请求格式、validator 和连续缓冲区并非全局失效；另一个 Type-C/DP 失败样本后续单独诊断，不与内建 HDMI 根因合并。
- 因此停止继续试探 chip、offset、延迟、写周期、回复长度或宽松校验，不把系统调用成功伪装成设备读取成功。

## DS-014 正式实现

- 内建 HDMI Get VCP 只执行一次既定 offset 0 严格事务；失败后不再运行十次诊断循环、不尝试 offset 0x51、不进入 checksum 兼容读取，也不触发 service 重建重试。
- 失败时保留并显示按稳定显示器 ID 保存的上次可信值；没有缓存则不制造数值。
- 普通设置页只显示“当前连接不支持可靠读取”或“当前连接不支持可靠读取，显示上次可信值”，不展示 IOReturn、chip、offset、attempts 或原始回复。
- 保留严格校验、EDID-like 拒绝、显式连续 `withUnsafeBytes`/`withUnsafeMutableBytes` 缓冲区及原始回复不出界面/日志的隐私边界。
- Type-C/DP 读取策略、Set VCP、输入源切换、显示器匹配、网络和 USB 行为均未改变。

## DS-014 最终自动验证

- DDC 专项 XCTest：50/50。
- 完整 XCTest：135/135。首次完整运行仅有一项既有跨显示器并发测试因 resolver 调用顺序波动失败；单项复跑及第二次完整运行均通过，本任务未修改该调度逻辑。
- Debug、Release、`./macOS/scripts/build-app.sh` 与 `codesign --verify --deep --strict macOS/outputs/DisplaySwitcher.app` 均通过。
- 使用本机选定的 Xcode 27 Beta 6；命令仅记录通用的 `$DEVELOPER_DIR` 表达。
- 未执行新的真实 DDC、输入源切换、USB、网络或唤醒；未创建 PR、未触发云端 CI。

## DS-014 后续边界

- 不需要新的内建 HDMI 读取诊断包：本轮已无待验证的新读取变量，继续打包只会重复已确认失败的硬件路径。
- 如需界面确认，可在后续合并候选中验证安全提示与缓存展示；不作为继续试探读取参数的理由。
- 第二个 Type-C/DP 失败样本需要独立任务和独立证据范围。

## DS-014 第二阶段根因证据

- 第一阶段实机中，内建 HDMI 目标的 offset 0 与 0x51 共十次 WriteI2C/ReadI2C 均返回成功，但全部严格 checksum 失败；回复包含与当前显示器 EDID 衍生名称一致的连续窗口。原始字节和真实名称未写入本文件。
- 同一构建中另一条 Type-C/DP 样本可一次严格读取成功，证明 Get VCP 请求格式、严格 validator 和 Swift/C 桥接路径并非全局失效；另一个 Type-C/DP 失败样本继续单列，不与 HDMI 数据源问题混合。
- 当前枚举只证明选中了 `DCPAVServiceProxy`、`Location=External` 且相邻 endpoint 为 `dispextE`；这些证据能确认内建 HDMI 路由和 `chip=0x37` 写入路径，但不能证明私有 ReadI2C 被驱动复用到 DDC/CI 数据源。
- 因此本阶段不新增 chip、offset、延迟、写周期或回复长度探测。若连续缓冲区实验后仍分类为 `non-ddcci/edid-like`，结论是该内建 HDMI 原生路径当前只验证写入，读取不可用并安全显示上次可信值。

## DS-014 第二阶段实现

- `NativeDDCBridge.h` 将 WriteI2C 输入声明为只读指针；Swift 调用统一使用 `withUnsafeBytes`/`withUnsafeMutableBytes`，明确传入连续缓冲区的首地址和实际长度。
- 枚举仅在本机内存中保留当前 service/framebuffer 的原始 EDID（若系统提供）及 EDID 衍生产品名字节，拒绝回复只做连续窗口比对。
- 原始 11 字节回复仍用于严格校验，但不再进入界面诊断；展示只保留 IOReturn、offset、尝试次数、长度、严格结果及 `ddcci/strict-valid`、`non-ddcci/edid-like` 或未分类来源。
- 未改变 Set VCP、输入源切换、显示器匹配、Type-C/DP 读取策略、chip、offset、延迟、写周期和回复长度。

## DS-014 第二阶段诊断构建自动验证（历史）

- DDC 专项 XCTest：45/45。
- 完整 XCTest：130/130；存在一条既有 USB 并发测试 QoS 警告，测试本身通过。
- 纯测试覆盖连续输入/输出缓冲区长度与字节、EDID-like 窗口分类、严格 DDC/CI 优先、未匹配数据隔离及原始回复不出现在用户诊断。
- Debug、Release、`./macOS/scripts/build-app.sh` 和严格 codesign 验证通过。
- 未执行真实 DDC、输入源切换、USB、网络或唤醒；未创建 PR、未触发云端 CI。

## DS-014 第二阶段实机结果（已完成）

1. 用户保持目标显示器直连内建 HDMI，完成诊断读取。
2. offset 0 与 0x51 均未得到严格 DDC/CI 回复；连续缓冲区没有改变结果。
3. 结果已经用于上方正式安全策略，不再安排新的 HDMI 参数探测。

## DS-014 第一阶段原因与决策

- 已确认内建 HDMI 的原生 Set VCP 正常，而 Get VCP 在固定 offset 0 下失败；同一显示器经 Type-C/DP 时可以读取，因此本轮只验证 read offset，不改匹配、chip、延迟、写周期或回复长度。
- 诊断仅适用于当前已唯一匹配、`chip = 0x37`、`builtin-hdmi-converter` 的亮度 `0x10` 读取；明确 MCDP/0xB7、其他 VCP 和 Type-C/DP 保持既有行为。
- offset 0 严格失败后才诊断 offset 0x51。offset 0x51 必须连续两次产生严格有效且 current/max 一致的回复，才能标记为本次诊断成功；不接受移位、坏 checksum、null reply 或弱校验估算。

## DS-014 第一阶段实现

- 新增纯 `NativeDDCHDMIReadDiagnosticRunner`，对 offset 0 与 0x51 执行相同的有界次数和 50 ms 延迟；request-write-failed 不进入回退。
- 每个 attempt 记录 offset、固定延迟、两次写调用的 IOReturn、ReadI2C IOReturn、完整 11 字节回复和严格校验结果；输出只包含 DDC/CI 公共事务字段。
- 诊断成功显示 `read-diagnostic-succeeded`，不把实验策略描述成正式默认；失败保持精确拒绝原因。
- 读取偏好缓存从 selector 单键升级为 selector + 当前 IORegistry service identity + transport，重新发现、service 替换、取消和失效会清理旧偏好。

## DS-014 第一阶段自动验证

- DDC 专项 XCTest：42/42。
- 完整 XCTest：127/127；Type-C/DP、输入源切换、USB、协同、缓存与安全闸门模拟回归通过。
- 自动测试覆盖 HDMI offset 0 → 0x51 有界回退、request-write-failed 不回退、移位/坏 checksum/null reply/语义不一致拒绝、连续两次严格成功，以及 service/transport 绑定缓存失效。
- 未执行真实 DDC、输入源切换、USB、网络或唤醒。

## DS-014 第一阶段实机验证（已完成）

1. 用户已按要求完成内建 HDMI 亮度读取诊断。
2. offset 0 与 0x51 均未得到严格 DDC/CI 回复；原始回复暴露问题已在第二阶段修复。

## 上一任务：DS-011 原生 DDC 单后端清理

## DS-011 原因与决策

- 运行时虽然已只选择原生后端，仓库仍保留完整的外部进程实现、路径检测、历史回退路由、配置字段和设置选择器；这些死路径会让公开能力边界与代码事实不一致。
- DS-011 将路由收敛为一个注入式 `DDCBackend`，正式 App 只注入 `NativeDDCBackend`。原生不可用或读写失败直接返回原生错误，不尝试替代后端。
- VCP/cache 属性改成平台无关名称，但继续生成完全相同的 `LastValue.stable.*` 键，避免清空已有可信缓存。
- schemaVersion 保持 5；旧后端选择字段由 Codable 作为未知字段忽略，后续编码不再保存。
- 根 `README.md` 仍有历史回退描述，但本平台任务禁止修改共享文件；需由协调端在合并阶段统一校准。

## DS-011 实现

- 删除外部 DDC 后端、`Process`/`Pipe` 调用、Homebrew/可执行路径探测、专属错误和显示器列表文本解析。
- `DDCBackendRouter` 改为单后端路由，保留统一枚举、读写、取消、诊断、缓存和安全闸门接口。
- 删除配置模型、启动和重载路径中的后端选择；显示器页不再展示无可选项的“控制后端”说明，仅保留检测/刷新入口，Intel Mac 在原生后端不可用时显示不支持。
- 显示器控制标题与“检测/刷新”、显示器名称与“读取 DDC 参数”分别采用同一行左右布局；读取结果移到下一行全宽展示，控制逻辑和诊断语义不变。
- 本机配置检查弹窗将内部校验枚举替换为可执行的中文说明；只有原生后端确实不可用时才附加后端状态。
- 已启用配置在逐项编辑期间若暂时不完整，会保存当前有效输入并自动停用；不再因整份完整性校验回滚刚输入的映射。
- 测试覆盖原生成功、不可用、读写失败显式返回、旧配置字段不再写回，以及旧可信缓存键继续读取。

## DS-011 自动验证

- 相关 XCTest：54/54（DDC 37 项、配置 17 项）。
- 完整 XCTest：122/122；现有输入源切换、队列、USB、v2 网络和安全闸门模拟回归继续通过。
- Debug、Release、`./macOS/scripts/build-app.sh` 与 `codesign --verify --deep --strict macOS/outputs/DisplaySwitcher.app` 均通过。
- 使用本机选定的 Xcode 27 Beta 6；命令只记录通用的 `$DEVELOPER_DIR` 表达，不记录本机绝对路径。
- 未执行真实 DDC、输入源切换、USB、网络或唤醒，未修改系统权限、签名信任或防火墙。

## DS-011 尚需用户实机验证

1. Apple Silicon 原生显示器枚举与稳定名称保持正确。
2. 设置页显式读取，以及亮度、对比度、音量写入保持现有行为。
3. USB、手动和协同入口的多显示器输入源切换不回归。
4. Intel Mac 只显示原生 DDC 不支持，不执行外部进程。

## DS-011 修改范围

- `macOS/Sources/DisplaySwitcher/DDCBackend.swift`
- `macOS/Sources/DisplaySwitcher/DDCController.swift`
- `macOS/Sources/DisplaySwitcher/DisplayConfigurationStore.swift`
- `macOS/Sources/DisplaySwitcher/SettingsWindowController.swift`
- `macOS/Sources/DisplaySwitcher/main.swift`
- `macOS/Tests/DisplaySwitcherTests/DDCBackendTests.swift`
- `macOS/Tests/DisplaySwitcherTests/DisplayConfigurationStoreTests.swift`
- `macOS/Tests/DisplaySwitcherTests/PeerProtocolV2Tests.swift`
- `macOS/Tests/DisplaySwitcherTests/PublicPresentationModelsTests.swift`
- `macOS/DEVELOPMENT_CHECKLIST.md`
- `handoffs/macos.md`

## 上一任务：DS-010 本地网络权限引导

- 日期：2026-08-30
- 功能：DS-010 / macOS 本地网络权限引导
- 基线：`main@5e382569466139193cab0828865af6c3c91d4c49`
- 分支：`codex/macos-ds-010-local-network-permission-ux`
- 实现提交：本提交，最终完整 SHA 以分支 HEAD 和交付报告为准
- PR / CI：按任务边界不创建 PR、不触发云端 CI

## DS-010 原因与决策

- macOS 的本地网络权限由系统管理，原界面没有入口或保守状态说明，用户无法区分权限、地址、对端、防火墙和认证问题。
- 当前直接 BSD UDP socket 没有可靠公开信号可单独证明本地网络 TCC 被拒绝。超时、零响应、发送失败、认证失败和普通网络错误一律显示一般连接失败。
- “系统明确拒绝”只接受显式系统拒绝证据；本轮不改 UDP 架构，不增加 Bonjour、组播或旁路探测。

## DS-010 实现

- 协同页顶部新增紧凑的“本地网络权限”模块，说明用途、当前状态和“检测并申请权限”入口；不新增标签或 App 内权限开关。
- 入口复用现有协同配置校验、绑定源端口、v2 状态探测、HMAC 和响应验证路径；检测仍为零 USB、DDC、唤醒和输入源切换副作用。
- 状态限制为“未检测”“协同连接正常”“系统明确拒绝”“连接失败，请检查权限、地址和防火墙”。明确拒绝时保留“系统设置 → 隐私与安全性 → 本地网络”文字路径。
- 更新 `NSLocalNetworkUsageDescription`，说明连接检测、协同唤醒和用户配置的显示器切换，不暗示同步原始 USB 或硬件标识。

## DS-010 自动验证

- 相关 `PublicPresentationModelsTests`：11/11，通过四状态、模糊错误不误报、模拟网络入口和零硬件副作用。
- 完整 XCTest：118/118；既有 v2、固定源端口、重放保护、USB 和 DDC 模拟回归继续通过。
- Debug、Release、`./macOS/scripts/build-app.sh` 和严格 codesign 验证通过，保持 ad-hoc 签名。
- 使用本机选定的 Xcode 27 Beta 6；命令仅使用通用的 `$DEVELOPER_DIR` 表达，不记录本机绝对路径。
- 未访问真实局域网，未弹授权框，未执行真实 USB、DDC、唤醒或输入源切换，未修改 TCC 或防火墙。

## DS-010 尚需用户实机验证

1. macOS 15 及以上首次点击“检测并申请权限”是否出现系统本地网络授权框。
2. 分别选择允许、拒绝，并在“系统设置 → 隐私与安全性 → 本地网络”重新允许后的恢复行为。
3. 错误地址、对端未运行、现有防火墙阻断和错误配对码只显示一般连接失败，不显示“系统明确拒绝”。
4. 模块在浅色/深色模式及紧凑窗口中的真实 AppKit 布局。

## DS-010 修改范围

- `macOS/Resources/Info.plist`
- `macOS/Sources/DisplaySwitcher/PublicPresentationModels.swift`
- `macOS/Sources/DisplaySwitcher/SettingsWindowController.swift`
- `macOS/Tests/DisplaySwitcherTests/PublicPresentationModelsTests.swift`
- `macOS/DEVELOPMENT_CHECKLIST.md`
- `handoffs/macos.md`

## 上一任务：DS-009 协同检测诊断

- 日期：2026-08-29
- 功能：DS-009 / macOS 非对称协同检测第一阶段诊断
- 分支：`codex/macos-ds-009-collaboration-diagnostics`
- 堆叠基线：`codex/macos-ds-009-hardware-acceptance@85c975b`
- 本轮实现提交：`21d24a3`
- 前置验收记录：PR #49 保持开放
- 本轮 PR：#50，目标为 `codex/macos-ds-009-hardware-acceptance`，保持开放

## 审计结论

- 从设置页检测到 UI 结果的链路为：`beginPeerCapabilityInspection` → 同一 BSD UDP socket 同步绑定本机监听端口 → `sendto` → `recvfrom` 携带来源地址/端口 → pending eventID 匹配 → v2 endpoint/HMAC/时间验证 → 设置页状态。
- 现有实现没有证据表明 1 秒超时是根因；本轮保持 1 秒不变。
- 已确认的首要问题是可观测性缺失：监听、发送和接收错误只进入系统日志，event/endpoint/HMAC/时间窗等拒绝统一折叠成“无响应”，无法判断非对称故障发生在哪一层。
- 另确认两项协议路径缺口：检测响应此前绕过 nonce 重放分类；超时后的迟到响应会进入普通 v2 路径并可能刷新在线状态。本轮分别改为明确拒绝 `nonce-reuse`/重复响应和 `late-response`。
- 未修改 PROTOCOL、Windows、检测超时、DDC、USB、唤醒或显示器行为；非对称故障的最终根因仍需用户双向诊断日志判定。

## 实现

- `PeerTransport.swift`：监听启动和发送返回结构化成功/错误类别；接收回调携带来源 endpoint；仍由同一个已绑定 socket 收发。
- `PeerProtocolV2.swift`：响应校验返回精确拒绝原因；增加脱敏诊断、event 生命周期、来源端口和 envelope 投影模型。
- `main.swift`：每次检测记录监听、发送、收包、校验、重放、迟到响应和超时；菜单新增“复制协同检测诊断”。
- `PeerTransportTests.swift`、`PeerProtocolV2Tests.swift`：模拟监听绑定失败、同一 socket 发送、正确响应、错误来源端口、event/endpoint/HMAC/时间窗错误、迟到响应、零收包超时和脱敏输出。
- `macOS/DEVELOPMENT_CHECKLIST.md`：记录该诊断阶段的自动验证状态。

## 自动验证

- 相关 XCTest：24/24。
- 完整 XCTest：115/115；全部使用模拟 socket、时间和协议消息。
- Debug 测试构建、Release `build-app.sh` 构建及严格 codesign 验证通过。
- 测试包实际解压后严格验签通过，ZIP 不含 `__MACOSX` 或 AppleDouble 条目。
- 使用本机选定的 Xcode 27 Beta 6；handoff 不记录个人绝对路径。
- 未执行真实 UDP、USB、DDC、唤醒或输入源切换，未修改防火墙。

## 诊断测试包

- `macOS/outputs/DisplaySwitcher-DS-009-collaboration-diagnostic-v2-macOS-test.zip`
- SHA-256：`0e98ea8a83c6f00814d26c50668fd2d0c0e42f889e1224240a20b9038f266298`
- 大小：648709 bytes

## 用户最短验证步骤

1. 两端保持现有配置和防火墙不变，先在 Windows 端对 macOS 点击一次“检测”。
2. 再在 macOS 协同页对同一 Windows 配置点击一次“检测”，等待结果。
3. 从 macOS 菜单选择“复制协同检测诊断”，将文本发回；导出不含 IP 原文、配对码、authTag 或 endpoint 原值。

## 待验与边界

- 根据日志区分：listener 未启动、sendto 失败、完全零收包、来源端口不符、event 不符、endpoint/HMAC/时间窗/重放拒绝或迟到响应。
- 本任务没有继续处理 C2C、DDC 原生读取或其他协同状态机行为。
- 多显示器同时切换已由用户实机确认通过；该结论与本次网络诊断分开记录。

## DS-048 统一版本发布

- 分支 codex/windows-release-2-4-0，基线 3ff778a；用户授权双端正式发布 2.4.0（构建 24）。
- 版本配置、双语 README 和发布说明已更新；发布代码 81dd2be。297 项 XCTest、Debug/Release、严格签名及打包验证通过；CI 34753517785，包内版本 2.4.0（24）。下载包哈希校验通过。
- 发布 PR #105；Release：https://github.com/maizihk/SFlip/releases/tag/v2.4.0。文件含 Mac DMG/ZIP、Windows 安装版/绿色版及 SHA256SUMS.txt。未执行真实硬件流程。

## DS-049 无终端安装路径

- 分支 codex/macos-manual-open，基线 ba1d3d1。用户允许手动放行，明确要求不依赖用户执行 xattr。
- 当前只修改 README.md、README.en.md、macOS/INSTALL.md、macOS/scripts/package-dmg.sh、本平台清单和交接；不改应用代码、版本、签名策略或用户系统安全设置。
- 当前 2.4.0 ZIP 无 AppleDouble 元数据，构建脚本已在开发端清理打包副本。早先“File created by an AppSandbox”与普通未公证提示不同，不能以签名校验代替真实 Gatekeeper 验证。
- 用户反馈旧下载副本无法打开；随后确认 Safari 从 GitHub 重新下载 v2.4.0，有“仍要打开”，点击后正常启动，全程未使用 xattr。原副本执行限制来源仍未取证，不笼统归因于 Chrome，也不保证所有下载渠道相同。
- 无需应用代码或签名策略修改；无终端安装路径已由用户确认。打包说明提交 60c25d7 通过 CI 34758063598：297 项 XCTest、Debug/Release、严格签名及 DMG/ZIP 验证；本次不自动发布或替换 v2.4.0 资产。

## DS-050 Mac 登录启动状态与审批恢复

- 日期：2026-09-14；基线 main@fd6f4fd，分支 codex/macos-login-startup。
- 原因：旧设置将 requiresApproval 也显示开启，但系统尚未允许自动启动；notFound 开启无操作，操作成功后不回读，用户在系统设置批准后返回 App 也不刷新。
- 实现：可注入 LaunchAtLoginServicing 和纯 LaunchAtLoginController；系统 adapter 只在用户开启/关闭/取消申请时 register/unregister。notFound 可以首次注册；已启用、待批准不自动重注册；操作后核对实际状态并诚实报告失败。
- 界面：同一登录启动图标行显示动态详情；待批准开关关闭，提供“打开系统登录项设置”和“取消申请”。系统入口使用 SMAppService.openSystemSettingsLoginItems()，只由按钮点击触发。App 激活只回读登录项投影，不重载用户编辑的其他配置；语言切换更新详情和按钮。
- 修改：macOS/Sources/DisplaySwitcher/PublicPresentationModels.swift、SettingsWindowController.swift、Localization.swift；macOS/Tests/DisplaySwitcherTests/PublicPresentationModelsTests.swift；macOS/DEVELOPMENT_CHECKLIST.md、handoffs/macos.md。模型/测试沿用已有 app/test target 文件，无需新增工程条目。
- 自动验证：新增 10 项模拟 XCTest，覆盖状态、notFound 首次注册、审批等待、重复开启、注册与取消失败、操作未生效、外部审批变更、不支持系统和双语文案。Windows 本机 git diff --check 通过；修复提交 7fbac6b 通过 macOS CI 34824592360：307 项 XCTest（含新增 10 项）、Debug/Release、build-app.sh、严格 codesign、DMG/ZIP 产物检查全部通过。
- 实机待验：首次注册和审批、拒绝后恢复、取消待批准申请、注销后自动启动、应用位置变化及中英文/深浅色布局。本任务未修改真实登录项、系统权限或硬件状态。
- 提交：7fbac6b；PR：https://github.com/maizihk/SFlip/pull/107，尚未合并；测试包为该提交的 CI artifact SFlip-macOS-ARM64（10340450133）。后续仅补充本验证记录。

### DS-050 登录启动开关对齐跟进（2026-09-14）

- 用户确认启动问题已修好，但截图显示开关较其他行左移；继续 PR #107 的 codex/macos-login-startup，基线 44fc74b，包含 origin/main@fd6f4fd。
- 根因：外层 NSStackView 使用 NSView 的 setContentHuggingPriority，没有约束栈自身内容宽度；真实窗口布局时容器拉宽，center gravity 将开关居中。改用 NSStackView.setHuggingPriority(.required, for: .horizontal)，仅此一行代码变更，登录项状态与操作逻辑不变。
- 离屏 NSWindow / AppKit 验证：590 pt 行宽下，旧开关 x=283、宽54；修复后 x=528、右缘582，与既有右侧8 pt边距一致。中文及英文长状态/审批按钮显隐反复切换均保持右缘，无需固定开关宽度或改动视图结构。
- 相关 PublicPresentationModelsTests 44/44 通过（含全部登录启动模拟测试）。真实登录项、网络、USB、DDC、唤醒和系统权限未操作；实际设置窗口外观待用户确认。
- 本次修改文件：macOS/Sources/DisplaySwitcher/SettingsWindowController.swift、macOS/DEVELOPMENT_CHECKLIST.md、handoffs/macos.md。主工作区及其未跟踪 workspace 文件保留，修复在独立 worktree 完成。

- 本次 Debug 测试构建、Release build-app.sh、严格 codesign、DMG/ZIP 打包验证通过；构建产物现名为 SFlip.app，按实际路径验签。布局修复 CI 以 PR #107 最新提交检查为准。

## DS-051 媒体键功能与权限统一开关

- 日期：2026-09-14；基线 codex/macos-login-startup@333b7e5（PR #107 未合并），新分支 codex/macos-permission-switches。此主题独立堆叠在 #107，不修改其启动逻辑，不合并前置 PR。
- 根因：原媒体快捷键只有授权按钮，没有停用入口；音量接管把启用偏好与实际权限分离，未经授权也显示开启。已有事件 tap 提前返回，激活回调不检查运行中监听权限，撤权后状态也可能过时。
- 实现：注入式 MediaKeyPermissionController 保存实际启用状态，pending 仅进程内；显示关闭/等待后才请求权限，请求返回值不作为授权。只读 fresh preflight/AX 检查后启用；取消或撤权清除意愿与偏好，后来授权不自动恢复。关闭不撤销 TCC 权限，App 激活只刷新这两项，不重载其他编辑字段。
- 独立运行：快捷键开启保留原亮度及音量镜像；音量单独开启只处理音量。辅助功能允许主动 tap 观察首次按键，无需先依赖输入监控；消费仍受原快照与安全门控制，未 armed 不吞键，不新增任何硬件探测。开关/权限改变使媒体 runtime generation 和读取队列失效，读取回调再次检查权限与开关。
- UI：两行保持右侧原生开关，普通态一句说明；等待态显示系统设置和取消。运行细节保留 tooltip。垂直操作栈使用 trailing 对齐和开关自身 hugging；不能照搬横向栈的 required 横向 hugging，否则不同宽度按钮被压缩。
- 本机自动验证：新增8项生命周期/路由/迁移/双语测试，相关104项通过；离屏AppKit中英共12场景右缘582/行宽590、开关宽54，待授权英文按钮宽159、中文102，均不压缩或交叠。临时harness不进入Git。
- 环境限制：相关测试完成后，本机Xcode被替换，新版本许可尚未接受；正式build-app.sh在本机无法继续。未代接受许可或修改全局选择；通过现有Command Line Tools完成离屏布局，最终正式构建/签名/打包由分支CI验证。
- 实机待验：输入监控、辅助功能真实授权/拒绝/取消、返回App刷新、系统撤权、只有辅助功能授权时的主动tap及实际设置窗口。未执行真实权限申请、USB、DDC、唤醒、登录项或系统设置变更。
- 修改：macOS/Sources/DisplaySwitcher/AppPreferences.swift、Localization.swift、MediaKeyDDC.swift、SettingsWindowController.swift、main.swift；macOS/Tests/DisplaySwitcherTests/MediaKeyDDCTests.swift；macOS/DEVELOPMENT_CHECKLIST.md、handoffs/macos.md。主工作区未知workspace文件保留。

- DS-051 最终自动验证：代码提交 26d16b334b3a6000791d5e631edfd69e3d6edbac 通过 macOS CI 34829277226，315/315 XCTest、Debug、Release build-app.sh、严格签名、DMG/ZIP 校验和上传全部成功。下载该 run 的 SFlip-macOS-ARM64 artifact，ZIP 解压后严格 codesign 复验通过。PR：https://github.com/maizihk/SFlip/pull/108（依赖 #107）。本行及对应清单状态为后续文档记录，代码与 CI 测试包一致，不把文档提交误作代码验证 SHA。

## DS-052 菜单栏实心切换图标

- 基线main@20ff11f，分支codex/macos-status-icon；包含已合并的登录启动和权限开关修复。
- 最终用户选定加底座的紧凑版：屏幕宽14 pt、高10.8 pt；支架2.4 pt宽、底座7.8×2.2 pt，重心下调。内部为镂空双向箭头，保持18 pt template画布与无障碍描述。
- 绘制在透明层内完成，destinationOut仅镂空图标自身；菜单项其他图标、业务逻辑及Windows均不变。
- 修改文件：macOS/Sources/DisplaySwitcher/DS007SettingsModels.swift、macOS/Tests/DisplaySwitcherTests/DS007Tests.swift、macOS/DEVELOPMENT_CHECKLIST.md、handoffs/macos.md。
- 本机生产函数像素验证通过：屏幕与底座alpha=1、箭头与外侧留白alpha=0。对应XCTest随本次调整更新；当前本机无完整Xcode，最终测试/构建/签名/打包交由CI验证。
- 上一版无底座代码52b7622通过CI 34830914021（316项测试），该包不代表本次有底座调整版；新包必须取本次提交CI产物。
- 未启动应用或执行真实硬件操作；实际菜单栏、壁纸和缩放视觉效果待用户确认。PR：https://github.com/maizihk/SFlip/pull/109。

- 加底座紧凑版最终验证：代码83ffdd8通过macOS CI 34832509023，316/316 XCTest、Debug、Release、严格签名及DMG/ZIP全部通过。下载该run测试包后解压严格codesign复验通过。本条仅补验证记录，测试包与该代码提交一致。

- 用户实测紧凑版比相邻图标小：保持18 pt画布与屏幕/底座比例，以画布中心整体放大1.1倍；屏幕可见宽15.4 pt，图形仍在画布内。更新像素测试检查放大后的屏幕边缘，最终新包按本次代码CI交付。

- 放大版最终验证：代码7ecc329通过macOS CI 34833526531，316/316 XCTest、Debug、Release、严格签名和DMG/ZIP通过；下载CI ZIP解压后严格验签通过。本条仅记录该代码提交的验证结果。

## DS-053 光影应用图标

- 日期：2026-09-14；延续 codex/macos-status-icon / PR #109，开始时 head c63b487，已包含最新 origin/main@20ff11f。用户授权双端图标替换；本子任务只负责 macOS，Windows 独立处理，无协议影响。
- 原应用图标使用白色方底和百分号，和已选定的菜单栏切换图形不一致。按用户认可原稿原样替换为蓝色渐变底板、冷白显示器、双向箭头和柔和投影；1024 px AppIcon.png 为设计源，ICNS 由同源缩放生成，不重复加入独立绘图实现。
- ICNS 生成使用 sips 按 16/32/128/256/512 pt 的 1x 与 2x 输出标准 iconset，再以 iconutil -c icns 转换。原稿 PNG 完全一致；Xcode 工程与 Info.plist 现有 AppIcon 引用已覆盖两种资源，无需改工程。菜单栏代码保持 DS-052 放大版。
- 修改文件：macOS/Resources/AppIcon.png、macOS/Resources/AppIcon.icns、macOS/DEVELOPMENT_CHECKLIST.md、handoffs/macos.md。
- 本机缺完整 Xcode，相关 XCTest 与 build-app.sh 均在工具链检查阶段失败；不把旧构建结果当作本次验证，最终使用本次 CI 的新包完成严格验签与包内资源一致性检查。
- 实机待验：Finder、Dock、关于页和 DMG 的图标观感与系统图标缓存刷新。本任务未启动或安装应用，未改权限、登录项、USB、DDC、网络、版本或发布资产。
- 离线图标校验：ICNS 容器长度有效，系统 iconutil 可解出十个正确尺寸的透明表示；八个现代表示逐像素匹配原 iconset。系统为 16/32 pt 的 1x 生成传统 ic04/ic05，解码存在色彩转换，保留系统标准编码并人工核对小图；1024 px 源图及最大表示完全一致。
- 最终自动验证：资源提交 6ac355eed6e0a9556ca9c8209d5f68f36419f693 通过 macOS CI 34835764890（job 103949099125），316/316 XCTest、Debug/Release、build-app.sh、严格签名、DMG/ZIP 检查与上传成功。下载该 run 的 arm64 ZIP 后严格 codesign 和 ZIP 完整性复验通过，包内 PNG/ICNS 与提交资源逐字节相同；ICNS SHA-256 为 9c9dca7e778fefe2fafcbbd20262fcb22496d547bcf84f3c5bb418a23436d921，ZIP SHA-256 为 28d106c4704901cbf558f2bcb3b0f27acd2da76c11a08c969be4cf96abc18b6f。此后仅补验证文档，实际应用外观仍待用户确认。
