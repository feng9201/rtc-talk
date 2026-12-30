> R1–R8 已接入当前 RK 工作树。主机 47/47 通过，RK 正式 GUI 构建成功。R6 缺失输入、占用与重开已在测试板验证。R8 独立进程销毁超时以 74 退出，嵌入调用不强退。续接由同一运行实例管理，关闭码 4001/4003 停止重试，Auto 回滚有界，稳定 SFU 先重启接收 ICE。真板断线和媒体隔离验收仍待执行。详见 [会话恢复审查](shared-docs/wiki/rk/session-recovery-review.md)。

> 2026-12-09：用户恢复card1采集任务并明确房间听音后续安排。已按S32/48k/双声道参数验证真实信号，miniaudio转换至S16/48k/mono并接WebRTC输入，真实组件停启与两轮Host回收通过；GUI/C ABI只读状态与可选配置落地。未创建音频sender，未入房听音，不能标双向对讲/APM/权限闭环通过。当前优先采集，原连接页等未完成项保留。详见docs/verification/miniaudio-capture-2026-12-09.md。

> 2026-12-08源码提交收敛：未找到暂缓推送的代码阻断记录；用户明确要求推送现有RK代码。此前“未提交/未推送”描述保留为历史，当前提交将纳入正式实现、测试和设计资料，排除构建产物与测试截图。当前分支rtc-talk-rk；最新入口见shared-docs/handoff/rk/handoff.md。

> 2026-11-18 设备页修复已验：用户发现设置窗滑块停0，定位为设备投影误放入可选音频诊断日志分支。已移入正常GUI刷新，补主窗口诊断关闭时的计时器同步回归，RK构建通过。当前/tmp/rtc-device-sync.vfNZuetu，PID17050，rk-client16，原保存配置不变，旧实例退出0；用户确认“没问题”。设备页显示/同步已验，接续状态/诊断页，不恢复音频专项。

> 用户已确认状态／诊断页“没有问题”：本页状态显示与板端脱敏 JSON 导出验收通过。此确认不代表整个 GUI、完整恢复矩阵或生产发布验收完成。


> 2026-11-18 状态/诊断页增量（待用户验收）：正式 GUI 新增视频选流/统计可用性、解码与显示计数、资源回收、重连和构建版本展示；支持异步导出仅含明确数值字段的脱敏 JSON。缺失统计为 null，不冒充零收流/零丢包；新文件0600，不覆盖已有文件。主机5项定向回归、206文件风格检查及RK构建通过。测试板 /tmp/rtc-diagnostics.MNZ5YeMM，PID24699，rk-client16，Auto实际SFU、3成员；保留旧配置，旧实例正常退出0，日志确认共享持续入站/解码/提交，未将其当作物理验收。音频专项及采集继续暂停。详见 docs/verification/diagnostics-2026-11-18.md。


> 2026-11-18 顺序4设备页：房间页已获用户“正常”确认。DeviceSettings正式页面已实现，当前/默认音量分开、单一配置草稿、设备缺失不回退、在房默认设置锁定、保存错误反馈及可见禁用麦克风；Widgets/设备选择/真实配置文件/窗口回归、RK构建及200文件风格检查通过。最新/tmp/rtc-device-settings.C0Q4HuY0，PID15123，rk-client16，原保存配置逐字节保留，旧实例退出0，视频提交正常。本页已交用户待验，通过后继续状态/诊断页，不标顺序4全部完成。见 docs/verification/device-settings-2026-11-18.md。

> 2026-11-18 顺序4房间页：顶部筛选/宫格聚焦、点击选择/双击聚焦、无视频/占位提示已实现，保留共享优先及同UID双源。主机Widgets/场景/窗口回归、RK构建和197文件风格检查通过。最新/tmp/rtc-room-stage.QelGsTQp，PID11997，rk-client16，Auto实际SFU，card0/25%，采集关闭；日志共享解码提交正常。实际筛选/聚焦已交用户待验；本页确认前不推进设备设置/诊断页面。共享恢复速度专项与音频专项继续按用户要求暂停。详见 docs/verification/room-stage-controls-2026-11-18.md。

> 2026-11-18 顺序3：同UID camera+screen选流、独立Tile及稳定view ID已实现，保持两路预算和原共享布局，成员人数不随来源增加。主机场景/GUI/渲染/logging回归及RK构建通过；板端明确same-member双源、两个MID各自显示，用户确认正常、独立关开连续且可恢复。最新/tmp/rtc-dual-keyframe.pyEGFqHx，PID22067，rk-client16，Auto实际三人SFU，card0/25%，采集关闭。共享恢复仍约1.4–1.6秒，主要在完整关键帧前；已加公开API的一次关键帧请求。用户观察Windows也偏慢并要求“就这样”，停止进一步性能排查，不认定Windows/服务端根因，不改服务端。详见 docs/verification/same-member-dual-video-2026-11-18.md。

> 2026-11-18 顺序2/R4增量：有限退避恢复、重新认证、立即重试/取消、稳定30秒重置预算、代际隔离及正式GUI状态已实现。真实WS/WSS回归、Qt及RK构建通过；测试板隔离信令断线两次后均恢复入房和摄像头提交，FD47→51→47、线程34不变，RSS高水位仍待长稳。最终直连版/tmp/rtc-recovery-final.yVnpZloI，PID17168，rk-client16、Auto实际三人SFU、card0/25%、采集关闭，临时转发已撤除，旧实例正常退出0。用户确认共享/摄像头恢复正常，最新日志2路入站增长。P2P/TURN、网络黑洞、设备故障及完整资源矩阵仍未验，不标整个R4完成。详见 docs/verification/session-recovery-2026-11-18.md。

> 2026-11-18 顺序1收尾：最新正式GUI /tmp/rtc-video-latency.3fS6o5x3，PID11020，rk-client16，Auto实际三人SFU，card0/25%，采集关闭。首帧修复均已部署；gate拒绝帧从错误OK改为NO_OUTPUT，真实M146/MPP暂停/恢复回归通过。共享5次本地source-on→Qt-ready 415–722ms，用户确认与Windows速度接近、差为毫秒级；摄像头5次856–938ms。首帧后的刷新/显示不再有此前固定约1秒等待。用户明确跳过Auto切换性能复测，未进rk-perf18；历史6.7秒场景的新版本性能不标通过。详见 docs/verification/video-startup-latency.md 本轮收尾。

> 2026-11-18 开发增量：凭证到期不再强制结束已认证会话，过期凭证仍不能建立新连接；真实回环WS/WSS到期边界、主动关闭与settings回归通过，已提交启动测试板/tmp/rtc-token-lifetime.xfcUxME6。后续日志读取被拒绝且用户要求直接继续开发，未重试，实际入房和跨小时观察未确认。另完成晚到首帧轻量刷新（前3秒40ms，之后未就绪100ms）；场景版本隔离、隐藏/关闭取消、Auto/receive/video scene与真实WS会话回归通过，RK构建及195文件风格检查通过。该刷新尚未部署；不覆盖关键帧前段等待和整段切换性能验收。

> 2026-11-17 同源几何更新修复：rk-client16 用户确认 P2P→SFU 全过程正常，日志确认 RK offerer。该轮切换约463ms接管，首个共享解码帧至Qt-ready仍约1.129秒，总约2.436秒。定位到同源真实尺寸更新被当成换源，Hide销毁surface后等待下一帧。现改为同源仅更新几何、复用已附着buffer，并等待独立Wayland同步确认；换源仍Hide，旧revision回调仍拒绝。
> 最新测试板正式GUI：/tmp/rtc-resize.wPTyzIep，PID15539，rk-client16，Auto（当前三人SFU），card0/25%，采集关闭。render_worker、room_video_bridge、193文件风格检查、RK构建通过；真实MPP/Wayland单帧重排、隐藏和全部buffer归还通过。实际摄像头frame-ready→Qt-ready约68ms。共享本轮尚无有效首帧样本，不宣称切换总延迟已修复。包/tmp/rtc-resize.tar.gz，暂存/tmp/rtc-resize-gjnmsc2h。未修改服务端。

> 2026-11-17 本轮更新：用户确认 rk-client15 两人 P2P 共享及第三人加入后 SFU 显示均正常。日志模式接管约459ms，但切换开始至共享 Qt-ready 约6.7秒，首帧延迟仍未解决；期间统计缺失不能解释为网络无包。
> 当前测试板正式 GUI：/tmp/rtc-client16.liMCy13W，PID2274，rk-client16，Auto，card0/25%，采集关闭。18:47:37 RK 独自入房，18:47:48 第二成员加入，p2p.assignment 明确为 offerer，18:47:48.721 P2P 接管完成；已收到共享并解码提交，实际屏幕待用户确认。未修改服务端。角色日志定向 Auto/P2P 测试、193文件风格检查及 RK GUI 构建通过。

# RK 客户端开发交接

更新日期：2026-11-12（Asia/Shanghai）。

**用户已于2026-11-12明确恢复开发，11月11日暂停已解除。下文保留11月11日交接快照；最新进展及下次入口以第12节为准。**

## 1. 项目位置与工作树

- 实际客户端仓库：`/home/huaxiaofeng/project/rtc-talk/rtc-rk/rtc-rk-win`。
- 会话默认目录可能是父目录 `/home/huaxiaofeng/project/rtc-talk`；执行 Git/CMake 时指定实际仓库目录。
- 当前分支：`rtc-rk-win`；HEAD：`f30d685`。
- 远端：`https://github.com/feng9201/rtc-talk`，当前在其客户端分支开发，不修改服务端或 Windows 源工程。
- 创建交接前工作树已有 151 条修改/未跟踪记录，大量正式实现尚未提交。交付状态以磁盘文件为准，不能仅按 HEAD 判断代码。
- 本次未执行提交、推送、reset 或清理。继续时保留全部现有修改，不重新复制旧工程或创建重复实现。

## 2. 必须保留的开发要求

首先读根目录 [AGENTS.md](AGENTS.md) 和 [cpp-style-guide.md](cpp-style-guide.md)。

1. 目标是生产级完整 RK 客户端：架构、目录、API、UI、完整实现、测试与部署说明一致；不是 Demo 包装。
2. 纯净客户端工程，不混入 server、Node、Windows 工程或旧 RK 工作区。其他工程只读参考。
3. 调用链：GUI/CLI → 应用接口 → Engine/会话控制 → ports/adapters；不能在 main/GUI 堆协商、房间或恢复流程。
4. 遇到私有库接口、版本、依赖、编译或运行问题，先向用户说明库/版本/准确错误/确认事实，等待反馈；不反复试错或自行绕过。
5. 无害构建和测试已获用户授权，不重复提出会话层许可问题；工具沙箱有独立权限流程，按工具规则处理。
6. RK 不采集摄像头、不发送视频；以后可发送音频，必须接收并显示远端视频。
7. 麦克风尚未确认有效，持续关闭，控件保留可见并禁用。不得重新开始录音排查或宣称双向对讲通过。
8. **声音问题及音频日志专项暂停。** 用户最新反馈：“标记正常，声音可能异常先不用处理可能是硬件问题”。不能据此判定一定是硬件问题，也不能记为声音通过。
9. `--audio-diagnostics` 为显式开关，默认关闭；现有正式部署未传此参数。不要自动恢复该专项。
10. 正式 GUI 对齐 Windows 源码及 [HTML 标准](docs/ui-design/index.html)，全屏、鼠标/键盘、鼠标操作虚拟键盘；屏幕不支持触屏，不做触屏适配。
11. 共享布局已验收：大共享画面、下方横向缩略条，各画面左上角紧凑姓名，不能恢复底部铺满姓名/UID。
12. 认证同时保留 `/dev/token` 和手动 Token；不虚构生产登录/刷新端点，不把 Token 写入配置。
13. 正式功能直接在正式 GUI 开发；Demo 仅必要主流程探测，保持 `experiments/` 独立。正式单元/集成/硬件测试保留在 `tests/`，不等于 Demo 扩展。
14. 不让用户重复验收全屏、简单点击等基础项；用户验证集中于真实媒体、业务状态、恢复和资源回收。区分设计、代码完成、软件验证、真板验证和用户验收。
15. 板端部署只能使用独立 `/tmp` 目录，不覆盖 `/data/nvrgui`、系统库或修改服务/混音器。

## 3. 阅读顺序与主计划

1. [当前状态](docs/status.md)。
2. [唯一主计划 v2](plan/development-plan.md)：R0→R1→R2→R3→R4→R5→R7；有效麦克风确认后推进 R6，完整生产交付不能跳过 R6。
3. [ADR015：模式合同与共享宿主](docs/adr/015-media-modes-and-shared-host.md)。
4. [ADR016：媒体上下文与显示权](docs/adr/016-media-context-and-scene-ownership.md)。
5. [ADR017：P2P 协商与会话隔离](docs/adr/017-p2p-negotiation.md)。
6. [最新 P2P 后端证据](docs/verification/p2p-backend.md)。

`plan/history/`、`docs/history/` 为历史，不作为当前任务。旧文档中的“未接入”描述应结合后续增量和当前状态读取，不能重复已完成工作。

## 4. 当前完成状态

### 已有正式产品与真实验收

- SFU Opus 接收、H.264 RTP 接收 → 自有 decoder factory → RK MPP → NV12 DMA-BUF → Wayland 底层 → Qt 透明区域。
- 正式 GUI 连接/房间页、Windows 风格成员卡片、成员/角色/麦克风/视频/共享/音量状态、音量及静音、虚拟键盘。
- 此前用户确认正常下行声音、1080p 共享、成员区及新共享布局。
- 最新媒体上下文版正式 GUI，用户确认**有画面、SFU 标记正常**；最新声音暂缓，不继承旧版本的听音验收。
- 视频层在最底层，Qt 对应区域必须透明；撤场/切换时先恢复不透明占位。

### 模式与共享资源已进入代码

- 配置 `media_mode=auto|sfu|p2p`，旧配置缺省 auto；读写保留偏好。
- 仅 SFU 创建房间策略及入房实际模式校验；当前不接受缺失/非法/不支持的入房模式。
- 新增只读模式 C API，偏好与实际模式分开；非已确认 Joined 时实际模式为 Unknown，不代表媒体 Ready。
- 公开 C ABI 共 20 个版本化导出，旧结构布局保持兼容。
- `WebRtcMediaHost` 独占 ADM、SDK 网络/worker/signaling 线程、工厂、渲染器与共享解码预算。
- `MediaContext` 最多两条路径，工厂闭包共享一个宿主；旧路径排空失败或新路径部分激活失败保持静音并保留待清理路径。
- 音频单路径门控、主增益；显示权互斥、全局递增渲染版本；只有当前显示权持有者能提交场景。
- `ReceiveWorker` 有界任务队列、generation/Close 屏障及真实 `active_path` 回执。

### R2 最新完成：P2P 后端与隔离组件

- SDK 创建 Offer、Answerer 应答、Offerer 应用 Answer、异步添加候选、候选结束标记、ICE 选路分类。
- 复用宿主，audio/camera/screen m-line 顺序及 mid0/1/2；不创建本地媒体源。
- P2P 视频只选择远端 sendonly/sendrecv m-line，recvonly/inactive 的共享占位不会遮掉有效摄像头源。
- `PeerEventQueue` 最多 128 事件，溢出锁存故障，不静默丢信令。
- `P2pSession` 校验 generation/serial/session/peer、角色与 SDP 顺序；提前 ICE 缓存、候选总额 100、初次及断连后 10 秒期限、迟到回调和 session 重放拒绝。
- 与服务端一致的 P2P 边界：SDP ≤65536 字节，candidate ≤2000 字节，MID ≤32；不要套用 SFU 的 128KiB SDP 上限。

**尚未完成房间内 P2P：** `P2pSession` 未由 `TalkSessionPort` 装配，`room.join`/`p2p.*` 未与新后端连接；`room.mediaMode` 和 P2P→SFU 未实现。
因此 `caps.p2p=false`、`caps.p2p_video=false` 保持不变，公开严格 P2P 配置仍返回 `RTC_CLIENT_UNSUPPORTED`，GUI P2P 选项仍禁用。
内部 PreparePath 能创建 P2P，不等于产品已支持 P2P 房间。

## 5. 下一次明确从这里继续

目标：接入真实房间 P2P 信令，之后做 RK↔Windows 两种角色的真实媒体验证，不重新开发后端或扩展 Demo。

1. 在 Engine 层装配 P2P 协调流程，复用 `P2pSession` 和 `ReceiveWorker`；不要把新流程全部堆入 `TalkSessionPort`。
2. 处理 `room.join`/`room.mediaMode` 下发的 `{peer,role,session,p2p_video}`；正确区分偏好、协商阶段、实际模式和媒体可用。
3. 接通 `p2p.offer`、`p2p.answer`、`p2p.candidate`、`p2p.state`、`p2p.close`。
4. 处理**早于入房响应到达的通知**，有界缓存并在分配确认后校验 session/peer/role；不能直接丢失或不加约束暂存。
5. SDK 完成事件同时匹配连接 generation、媒体 generation、P2pTicket、path 和 job。RPC、连接、媒体 generation 不是同一个编号，不要互相替代。
6. 按次序提交异步任务并排出候选，不能一次向容量 4 的默认队列塞 100 个任务，也不能阻塞 GUI/控制线程。
7. 收到远端描述成功回执后再应用提前候选；空候选的 `mline_index=-1` 表示省略，发给服务端时不要序列化为非法负数。
8. 结合连接状态及已知 host/srflx/relay 分类报告 connected；不能用 ICE connected 替代音视频到达。
9. 按 session+peer+mid/source 构建本地路由，不伪造 SFU consumer/producer 身份。结合成员的 camera/screen 状态，处理共享启停，不能只依靠 SDP 中存在视频 m-line。
10. 先补正式流程回环测试和取消/旧 session/超时验证，再做真实 Windows 两种角色及单源 H.264 接收；资源与 C++ ABI 必须同版本整体打包。
11. 按 R3 接入服务端 `room.mediaMode` 请求、make-before-break、真实就绪后应答及旧 P2P 退役，再验收第三人加入和失败切 SFU；此前不要提前开放自动 P2P 能力。
12. 声音/麦克风按用户暂停决定继续保留未验收；不可自作主张恢复排查。

### 主要代码入口

| 文件 | 职责 |
|---|---|
| `libs/engine/talk_session_port.{h,cpp}` | 协议端口，目前仍仅 SFU 入房/offer；未来 P2P 协调装配点 |
| `include/rtc_client/application/p2p_session.h`、`libs/application/p2p_session.cpp` | 角色、ticket、早到候选、期限和状态 |
| `include/rtc_client/media/peer_negotiation.h`、`libs/media/peer_negotiation.cpp` | SDP/ICE 值、校验、回调队列 |
| `include/rtc_client/media/receive_worker.h`、`libs/media/receive_worker.cpp` | 有界异步任务和回执 |
| `include/rtc_client/media/media_context.h`、`libs/media/media_context.cpp` | 准备/选中/退役路径与指定路径协商 |
| `libs/media/webrtc_receiver.cpp` | M146 SFU/P2P 路径、SDP/ICE、统计与视频 sink |
| `libs/media/webrtc_media_host.{h,cpp}` | 共享设备/线程/工厂/预算、门控和显示权 |
| `include/rtc_client/application/media_mode.h` | 偏好、实际模式和能力；当前公开 P2P 门禁 |
| `libs/ui/qt_host.cpp`、`room_presence.cpp`、`room_video_bridge.cpp` | 正式 GUI、模式显示及 Qt/视频场景桥 |
| `tests/unit/p2p_session_test.cpp`、`media_context_test.cpp` | 隔离/边界/故障/任务测试 |
| `tests/integration/p2p_backend_device_test.cpp` | 真 M146 两路径 SDP/ICE；无本地媒体源 |

## 6. 协议与外部只读参考

- 服务端：`/home/huaxiaofeng/project/rtc-talk/rtc-server/rtc-talk`。
- 实际 P2P 校验和模式逻辑：`server/src/call/room-mode.ts`、`mode-policy.ts`；协议：`plan/talk-protocol.md` 第7节。
- Windows：`/home/huaxiaofeng/project/rtc-talk/rtc-win/rtc-talk`；GUI、模式偏好、P2P 消息流程可以只读参考。
- sbdc：`/home/huaxiaofeng/project/3576/sbdc`；视频只重点参考 `src/render/wayland` 下用户指定项目及 README，**不要再看无关 muxDecoder**。
- 原虚拟键盘参考：`/home/wdz/projects/hxf/3576-new/nvrgui/src/Application.cpp` 的 notify 和 Keyboard/Keyboard.cpp。

服务端 `policy=p2p` 不是严格禁止 SFU：人数、能力、非 free 发言模式和 stickySfu 仍可能选 SFU。客户端严格 P2P 按 ADR015 约定不能暗中降级。
`room.join.policy` 只用于新房间创建，不能假设能覆盖现有房间。服务端默认不自动 SFU→P2P 回切。

## 7. 工具链与构建

- WebRTC M146：`/home/wdz/projects/hxf/webrtc_m146/src`，产物 `out/rk3576_release`。
- RK SDK：`/opt/rockchip/rk3576/host`；Qt qmake：该目录 `bin/qmake`，目标 Qt 5.15.11。
- vcpkg：`/home/wdz/projects/cuiqiusong/vcpkg`。huaxiaofeng 与 wdz 是同一开发机不同账号，现有权限及环境已能正常使用，不重新推断缺凭据。
- 构建目录：`build/host-net`、`build/rk3576-net`，已有完整缓存；不要随意删除重配依赖。
- SDK 隔离 DSO 使用 C++20/no-RTTI，其余主工程 C++17；接收库无系统 OpenSSL 依赖，仅工厂/枚举两个内部导出。
- log-cpp 使用本仓库 `third_party/log-cpp` 的受控头文件/二进制，不直接把完整源码提交；不引用其他业务工程的 build 产物。
- 环境没有 rg，使用 grep/find；不要因缺 rg 卡住。

恢复开发后按变化做定向检查，已有结果无新变化时不要重复全量构建：

```sh
cmake --build build/host-net --target rtc_p2p_session_test rtc_media_context_test rtc_receive_worker_test rtc_client_api_test rtc_session_engine_test -j 3
ctest --test-dir build/host-net -R '^(p2p_session|media_context|receive_worker|client_api|client_api_exports)$' --output-on-failure
ctest --test-dir build/host-net -R '^session_engine$' --output-on-failure
cmake --build build/rk3576-net --target rtc-talk-ui rtc_p2p_backend_device_test rtc_receiver_device_test -j 3
python3 scripts/check-style.py
git diff --check
```

新加 CMake target 时先运行相应构建目录的 CMake 配置，否则旧 Makefile 可能提示目标不存在。回环 WS/WSS 测试需允许本地套接字，沙箱可能返回 Operation not permitted，应走工具权限流程，不误判私有库故障。

## 8. 最近验证证据

### 软件与交叉编译

- 主机 5/5 定向测试通过，0.04秒；session_engine 单项通过，15.87秒。
- RK 正式 GUI、P2P backend device test、receiver device test 整体构建成功。
- 格式/守卫检查 181 文件通过；git diff --check 通过。
- 日志：`/tmp/rtc-p2p-host-final-build.log`、`/tmp/rtc-p2p-rk-complete-build.log`。

### RK 实际运行

- 测试目录：`/tmp/rtc-p2p-backend.3EDjd1RV`。
- `ice-control.log`：两轮角色交换，双端 connected，host 路径，每轮10条候选/结束标记。
- `video-sdp.log`、`final-video-sdp.log`：H.264 Offer 含 mid0/1/2，双端 connected，host 路径，每轮18条候选/结束标记；最终版也验证方向过滤、选中状态和旧路径拒绝。
- `sfu-regression.log`：原 SFU 混合 Offer 的 audio recvonly、视频拒绝、双声道、recording=0 通过。
- 全部测试退出0，结束时 card0 播放/采集 PCM 均 closed。
- **这些是真 SDK SDP/ICE/DTLS 证据，没有实际 RTP 媒体源，不是 Windows 互通、声音、MPP 视频输出或无缝切换验收。**

完整记录见 [P2P后端验证](docs/verification/p2p-backend.md)、[上下文验证](docs/verification/media-context.md)、[共享宿主验证](docs/verification/shared-media-host.md)。

## 9. 板端与部署快照（不是实时状态）

- 板：`192.168.20.86`，SSH 用户 `root`；密码使用本会话既有授权信息，不写入仓库。若新会话未继承凭据，向用户取得。
- SSH known_hosts：`/tmp/rtc-rk-check.gSbIr6C3/known_hosts`；连接必须加超时，避免无限等待。
- 最新已部署正式 GUI：`/tmp/rtc-context-gui.774LFk7G`；房间 `rk-client`、用户 rk3576、显示 RK 终端、card0/25%、采集关闭。
- 原 PID24644 在最近检查时已不存在、exit.code=0；没有自动重启。本交接不启动 GUI；下次操作前重新确认进程和声卡状态，不能直接复用旧 PID。
- 更早验收基线：`/tmp/rtc-sharing-review.vRxN34NS`，仍保留。
- 共享宿主/上下文资源测试：`/tmp/rtc-shared-host.AfmMcISm`、子目录 `context-v2`。
- `/tmp` 目录重启可能消失；不能假设持久存在。测试产物不能覆盖正式部署或系统文件。
- 声卡使用完整身份，不猜索引：`rockchip-es8311, dailink-multicodecs ES8311 HiFi-0-Default Audio Device`；旧 es8311-1/card1 曾可用，但用户后来把扬声器改到 card0。
- Wayland `/run/wayland-0`；Qt 使用独立 runtime 的 symlink；字体 `/usr/share/fonts/source-han-sans-cn/SourceHanSansCN-Normal.otf`；字典 `/system/font/dict/dict_pinyin.dat`。
- 不重复 weston-screenshooter（已报告未授权），不绕过权限。

**正式部署不是最新 P2P 后端源码产物。** 新后端只放在独立测试目录。内部 C++ 虚表已有增量，不能将新接收 DSO 单独替换进旧 GUI 包；下次部署必须使用同一源码整体构建并核对校验和。

## 10. 不得遗漏的后续缺口

- P2P 房间信令、Windows 两种角色实流、TURN/srflx/relay 实际环境和 P2P→SFU 切换均未验收。
- 旧 PID30559 以及旧共享版本退出5的原因未查明，transport.closed(1000)不足以归因；新版本某次退出0不证明该问题修复。
- 当前最多两路不同成员视频，同 UID camera+screen 仍优先 screen，不能同时显示；有效720p源尚未验收。
- 解码输入上限1080p，单MPP池80MiB、总192MiB、最多3池；不能新旧四路一起解码或直接提高预算。
- RenderWorker 析构等待真实销毁，不等于完整有界退出保证。切换须保留 Wayland buffer release/MPP pool 租约，不能超时强行释放显示中的 DMA-BUF。
- GUI 恢复/完整设置/权限/呼叫、凭证生命周期、打包升级回滚、长稳和生产准入仍在主计划中，不能因只做媒体而遗忘。
- 完整双向语音、物理麦克风、APM/AEC 仍需用户确认有效输入后推进。

## 11. 恢复时的第一组动作

用户明确继续后：确认分支与工作树 → 阅读本文件和 ADR017 → 查看 TalkSessionPort/Worker/P2pSession 当前接口 → 设计并实现房间信令协调器 → 定向软件验证 → 配套板端/Windows 真流验证。

不要重新做已通过的 GUI 布局、Demo、vcpkg、SDK 可用性排查；也不要把本次 P2P 后端连通结果写成产品已支持 P2P。

## 12. 2026-11-12恢复后的增量（优先阅读）

- 新增[ADR018](docs/adr/018-p2p-room-coordination.md)、[协调验证](docs/verification/p2p-room-coordination.md)。
- `libs/engine/p2p_coordinator.{h,cpp}`已实现，TalkSessionPort已装配room.join/p2p.*以及P2P room.mediaMode，含早到通知、单任务调度、背压、隔离、选路后接管及初始SFU路径释放。
- 内部strict P2P允许单人在房间等待，实际Unknown且不接收SFU；要求SFU时返回冲突并统一关闭。
- 追加错误常量`RTC_CLIENT_ERROR_MEDIA_MODE_CONFLICT=16`，保持旧结构/编号及20个C导出。
- 软件最终4/4通过（20.66秒），包括新增两角色真实WS、单人等待、SFU冲突和既有WS/WSS/SFU回归；RK正式GUI构建成功。
- 日志：`/tmp/rtc-p2p-room-host-final-build.log`、`/tmp/rtc-p2p-room-rk-build.log`。
- **公开C API/GUI的P2P能力仍关闭**。内部Engine只在strict且提供接收profile/工厂时可以进入测试路径；本轮没有部署、板端连接或媒体测试。
- 下次先补R2-B：Begin时路由快照不足以处理首次协商后才开启摄像头/共享，须区分预发布接收槽位与当前可见源，增加成员状态变化后的路由更新，以及Qt不透明/空场景回执，再开放正式GUI做Windows两种角色真流验收。
- 不重新开发P2P后端或房间协调器，也不把4/4回环当成Windows/P2P媒体验收；R3的SFU接管仍未实现。
- 声音、麦克风及音频诊断继续暂停。11月11日板端进程/PCM状态仍仅历史快照，未在本轮重新确认。

### R2-B接收槽位分离增量（2026-11-12）

已增加RemoteTrack.active；P2P始终保留获准的camera/screen槽位，SDK Answer接收意图与显示选择分开。两角色及全部初始开关组合通过协调器测试，RK正式GUI构建通过。详见协调验证文档。**R2-B尚未完成**：需继续成员更新、Qt不透明/空场景确认、媒体线程路由刷新和对应测试；公开P2P入口不变，未部署板端，不新增实流结论。远端inactive/recvonly权限仍受SDP约束，不允许以成员通知绕过。

### R2-B动态路由增量（2026-11-12，覆盖上一条未完成状态）

- 已接通成员通知、desired/applied版本、任务提交版本与旧回执隔离；预选路径可直接刷新，已选路径先恢复Qt遮挡并等空场景完成。已确认空场景可直接继续；在途非空场景不能冒充空场景。等待与任务超时走失败关闭。
- UpdatePeerTracks经Worker/Context到SDK，缓存已成功应用远端SDP，仅允许改变原路由active，身份不变；旧sink/场景排空后刷新选择和逻辑版本。端口先更新快照再向GUI开放新场景；新呈现ACK前不透明。
- 最终5项通过：receive_worker/media_context/room_video_bridge/p2p_coordinator（0.35秒）、session_engine（22.52秒，沙箱外本机WS）；含两角色真实WS源状态与空场景控制链。媒体是替身，Qt offscreen，不是Windows/板端实流。RK正式GUI构建成功，风格185文件与diff检查通过。
- 日志：`/tmp/rtc-p2p-routes-final-host-build.log`、`/tmp/rtc-p2p-routes-final-rk-build.log`。无板端连接/部署/播放/采集，公开P2P仍关闭。
- 下一步R2-C：按构建能力开放严格P2P的C API/Frontend/正式GUI；auto仍SFU，R3未实现。随后R2-D验证真实Windows两角色、已协商sendrecv槽位源启停、MPP/Wayland显示和退出回收。远端inactive/recvonly转发送的重新协商尚不支持；同UID双源仍属R5。声音/麦克风检查仍暂停。

### R2-C正式入口增量（2026-11-12，当前优先）

- 已按单一P2pReceiveAvailable()开放API/Frontend/正式GUI严格P2P。只有带WebRTC接收后端构建返回true，配置须有播放profile；auto仍SFU，冲突16明确失败，不自动回退。
- 修复创建后首次能力getter错误返回false的初始化竞态：板端初测退出134，修正后C API契约PASS。公开C结构/20个导出不变。
- 主机GUI/API/exports3/3、WS session_engine22.64秒通过；getter修正后API/exports2/2再次通过，RK正式GUI/API测试构建成功。详见docs/verification/p2p-public-entry.md。
- 新部署/tmp/rtc-p2p-gui.VOhWhtM8；rk-p2p、rk3576-p2p、仅P2P、card0/25%、采集关闭。旧正式包保留。修正包解包/API PASS后提交了start.sh，但后续日志读取请求被用户拒绝，没有实际进程/入房/视频证据，不能声称运行成功。
- **用户最新反馈：未看到Windows进入房间，自己先排查。跨端联调暂停，不继续重启/入房测试，等待用户反馈后再做R2-D。** 音频/麦克风专项仍暂停。代码入口开放不等于实流验收。
- 最新包本地主目录/tmp/rtc-p2p-public-hbk8go68，修正归档/tmp/rtc-p2p-public-fixed.tar.gz。构建日志/tmp/rtc-p2p-public-rk-final-build.log、/tmp/rtc-p2p-public-host-capability-build.log。不混用旧GUI和新内部C++媒体DSO。

### 2026-11-16恢复：P2P入房失败（当前优先，未修复）

用户要求rk-client12，Windows已验证两Windows能P2P。RK正式GUI实际room.join返回SFU、peers=1、无p2p分配，触发严格模式冲突16后离房；不是MPP/ICE失败。实例/tmp/rtc-p2p-rkclient12.zcckim7z（失败后GUI可能仍在，重启先按gui.pid与/proc路径核对并SIGTERM，不能直接覆盖在用DSO）。此前rk-client11实例退出5。

已只读对照Windows：Windows接受初始SFU并继续留房/接后续room.mediaMode；与RK先前制定的严格合同不同，不能把放宽成SFU算作P2P修复。服务端两人/双方caps/free/非sticky才能P2P，sticky机制存在但本次具体命中条件尚未证实，不归咎服务端或Windows。

TalkSessionPort新增安全字段日志join.mode、join.invalid、session.failed，后续hello.capability/join.policy已构建但未部署；新日志名称少于两个点（自有logger拒绝多点label）。未改SDK/私有库。构建/tmp/rtc-p2p-windows-compare-rk.log。等用户确认房间仅一Windows再部署能力/房间策略诊断并复现，当前异步问题尚待答复。声音/采集仍暂停，P2P实流未验收。

### 2026-11-16最新方向：优先auto（覆盖严格P2P排查等待）

用户要求直接开发auto且必须参考Windows，不闭门造车。已完整对照session_controller的hello/join及media_orchestrator的模式请求、P2P失败、SFU就绪延迟ACK/5秒超时/关闭，记录ADR019。Windows接受初始SFU；单人SFU→第二人P2P是正常生命周期。RK不能仅打开auto caps：现有初次P2P协调器会退役旧SFU，SFU offer也仍针对当前路径，均须改为有事务的并存/定向路由。

主计划追加A1–A5：路径就绪与事务→SFU转P2P→P2P回SFU/失败回退→公开阶段API/GUI→正式实流。当前只是设计及Windows源码对照完成，尚未启用auto P2P、未修改服务端、未宣称切换完成；不要继续要求用户只测严格P2P。声音/麦克风专项仍暂停。

### Windows auto对照后的首项代码（2026-11-16）

已实现指定准备路径SnapshotPath/InspectPath/kPathSnapshot，MediaContext调用目标路径自身snapshot，Worker携带目标path和实际active_path。主机media_context/receive_worker 2/2通过（0.07秒），证明检查path2不改变path1的owner/声音，错误ID/generation拒绝。风格186文件/diff通过。RK rtc_audio_receive构建通过，日志/tmp/rtc-auto-path-inspect-rk-build.log。

后续继续ADR019 A1的事务/就绪定义和A2/A3装配，不能仅开auto caps；未部署新的内部virtual ABI，旧板端包不混用。Windows对照已完成，勿再次从零研究模式语义。


### 2026-11-17 最新交接：真实 auto 与双视频修复

此段优先于前面“尚未实现/未部署”的历史。auto 与第21项独立C API media_transition 已实现；共享 SFU PC、解码 SSRC gate、指定路径检查、空场景/排空/切路/恢复事务均已接入正式 GUI。

用户已确认 P2P 共享、第三人转 SFU 不退出且共享正常。原卡死根因是 Wayland Hide 保留子 surface，最后 buffer 不 release，修复见 libs/video/wayland_presenter.cpp（按实际位置查找），板端真实 buffer 生命周期测试通过。

本轮用户指出1229摄像头未显示：服务端offer带每人camera+screen，即便关闭仍保持sendonly消费者。RK每人优先screen挤掉camera。AutoCoordinator按MembersSnapshot开关标注RemoteTrack.active，SFU协商保留接收槽并允许UpdatePeerTracks局部可见性更新；成员变更走同样空场景/暂停/刷新/恢复。另补收尾期间新sfu.offer的继续处理与回归（不能把它当本次唯一原因）。

当前运行测试板 `/tmp/rtc-camera-visibility.YOjDt8yy`，GUI PID14391（重操作前核对gui.pid及/proc/pid/exe），rk-client14，rk3576-auto，auto，card0/25%，采集关闭。主机包 `/tmp/rtc-camera-visibility.tar.gz`，暂存 `/tmp/rtc-camera-offer-aewg4wiz`；旧GUI已精确SIGTERM退出。10:24日志2条入站视频、2解码器持续工作，用户已确认共享+摄像头正常显示。该确认不自动覆盖后续动态源反复切换、完整auto矩阵、声音和麦克风。

私有库问题必须先询问用户。禁止修改测试服务器及服务端源码，需要修改则写需求文档。server/src及server/test diff目前为空。音频专项继续暂停。当前能力及限制已写 docs/status.md、docs/verification/auto-mode.md，继续补完整生产验收，勿宣称整个生产应用完成。


### 2026-11-17 10:48动态开关回归修复，待实测反馈

用户指出1229摄像头关闭时01088共享也关闭，重新开摄像头5s、共享7s。旧包每次auto.begin后5秒超时code9：ReceiveWorker::UpdatePeerTracks只允许最多2条，SFU实际6条被拒；控制器复用全局切换且没即时处理拒绝。已修64条上限、立即处理入队拒绝，稳定SFU直接更新不触发全局空场景/暂停/解码销毁。SDK更新保留原sink，NativeVideoSink按不可变producer身份在锁内Rebind版本/几何；RenderWorker不Hide未变化view，Qt不覆盖未变化窗口并保留原尺寸。

软件auto(6条)、render_worker(删除/恢复第二view不隐藏第一view)、room_video_bridge PASS。主机/RK编译成功、style191通过。新实例 `/tmp/rtc-isolated-source.ebeEONZ6` PID18614，rk-client14、auto、card0/25%、采集关闭。旧实例已按路径校验SIGTERM退出。包 `/tmp/rtc-isolated-source.tar.gz`，暂存 `/tmp/rtc-isolated-source-cpcy9ikl`。用户已收到开关复测问题，等物理结果；不要写动态回归已通过。auto.sources日志含count/operation/elapsed_ms；同时观察是否还有auto.begin/code9、sink/decoder重建、显示首帧延迟。服务端未修改。


### 2026-11-17 10:58 共享恢复故障：slot代际归属修复

用户反馈上版摄像头2–3s但共享关闭重开导致全部画面消失。日志auto.sources只10–20ms、RTP与MPP仍增长，显示worker closed、status2(kInvalid)。根因自有WaylandPresenter::Hide仍保留旧decoder generation，而slot会被另一来源复用；独立来源generation不能跨源比较。实际测试先用旧代码复现generation2→Hide→generation1失败（/tmp/rtc-slot-before.025FjlZ1），再在Hide清generation、保留epoch隔离旧回调。修复板端test PASS（/tmp/rtc-slot-fixed.UcgtsfKH），含实际import/commit/release/预算归零，visible时较小generation仍拒绝。

当前正式GUI `/tmp/rtc-slot-client.dXVdqlwT` PID20225，房间/身份/auto/card0/25%/采集关闭不变。主机包 `/tmp/rtc-slot-client.tar.gz`，暂存 `/tmp/rtc-slot-client-lhvxjajm`，board checksums.json同批DSO校验。10:58两路正常解码呈现，场景12、显示status0；已向用户发起保持摄像头、共享关开两次的复测，等反馈，不宣称真实动态矩阵已通过。摄像头2–3s仍是待分析性能项。勿改服务端。


### 2026-11-17 11:12 成员退出共享闪断：已真实确认修复

用户先确认slot代际修复后共享关开恢复，仍比Windows慢。又指出摄像头成员退出导致共享关再开。旧日志对应consumer删减offer触发auto.begin；GUI UpdateRoomPresence名单变化全删VideoViewport。已修稳定SFU的sfu.offer走原位AnswerPath，无全局blank/pause/owner切换；SDK保留共同source sink/尺寸，单owner在途更新后再处理P2P；GUI按UID只删离开者/新增加入者，共享者不变只更新缩略条，保留hero窗口/位置/透明状态。

回归新增SFU消费快照6→5→6更新不全局暂停/失效；Qt加入/退出成员时hero指针/几何/strip对象不变。auto_coordinator/room_page/room_video_bridge PASS，RK正式GUI构建成功，style191/diff PASS。新测试板 `/tmp/rtc-member-leave.tEjCR2Lj` PID22555，主机包 `/tmp/rtc-member-leave.tar.gz`、暂存 `/tmp/rtc-member-leave-xgw43xpv`；原slot-client GUI精确SIGTERM退出。房间rk-client14、auto、card0/25%、采集关闭。11:11实时多轮reoffer均operation0，未触发auto.begin，显示status0。

用户对“保持01088共享，让摄像头成员退出后再加入，是否连续”回复“都是正常的”，因此本场景实测通过。不要扩大为所有动态/模式/故障矩阵通过；摄像头2–3s首次显示延迟仍待阶段计时优化。声音/麦克风专项暂停，服务端禁止修改（源代码/test未改）。

本轮补充回归：receive_worker PASS；本机真实WebSocket会话 session_engine PASS，覆盖既有auto切换控制链。软件通过不扩展上述用户验收范围。


### 2026-11-17 核心审查第1批（新修复未部署）

用户要求继续按顺序，已先做核心链路审查再推进首帧性能。详见docs/verification/core-audit-2026-11-17.md。只读重对照Windows ApplySfuOfferRequest及服务端negotiateOnce，冻结成员/订阅/模式事件边界。

新增真实容量2队列拥塞测试，旧代码失败退出134：稳定SFU本地source更新Submit空立即fatal Capacity。已加冻结受理期限的有界重试；短暂拥塞恢复不退房/不排空，持续拥塞到期结束，成员通知不延长期限。另将AutoCoordinator的回执kind/path匹配移到消费job之前，错误回执忽略后合法回执可继续。auto_coordinator PASS，RK正式GUI构建PASS；测试板仍是已验收member-leave包，未部署本批代码，不声称板端验证。

审查发现下一阻断：仅SFU仍走TalkSessionPort旧offer_全局遮挡/空场景流程，auto才用新的原位协商，未统一。下一步先修仅SFU与auto行为一致性且不开放仅SFU的P2P，再处理首帧性能；不能把上一轮auto的实际验收扩大到仅SFU。


同批继续修正仅SFU分支：qualified共享后端(options.automatic_media)对auto和仅SFU共用协调器，Arm显式传MediaPreference；仅SFU的hello P2P能力false，拒绝P2P入房/模式请求并忽略P2P通知。单位回归仅SFU重复订阅无全局暂停、P2P请求返回488通过。新增真实WS session_engine集成测试检查caps与创建策略/三次reoffer/退房关闭；构建/执行结果后补。此批仍未部署测试板，不扩大旧auto实流验收。


### 2026-11-17 13:10 核心审查修复已部署仅SFU，等发送源

本批全部软件检查：auto_coordinator/receive_worker/render_worker PASS，新增仅SFU真实WS session_engine PASS；RK GUI/191风格/diff PASS。稳定来源更新短暂背压有界重试、回执kind/path消费防线、仅SFU复用原位订阅且禁止P2P均已实现。

新测试板 `/tmp/rtc-audit-sfu.QsaPQ0zx` PID9703，房间rk-client14、rk3576-auto，**配置media_mode=sfu**（不再是auto），card0/25%、采集关闭。主机包 `/tmp/rtc-audit-sfu.tar.gz`、暂存 `/tmp/rtc-audit-sfu-kcrgwa0p`，新内部组件同批；旧member-leave GUI受控结束。hello P2P=false，入房sfu、peers2、房间既有policy=auto不变，6consumer offer已处理无全局auto.begin。但是视频RTP/decoder=0，尚无实流证据，已异步问用户01088是否持续共享/重新开启，再测摄像头成员退出加入的连续性，等待回复。不得声称本批硬件验收通过，勿先归因SDK或改服务端。详见docs/verification/core-audit-2026-11-17.md。


### 2026-11-17 13:13 仅SFU共享恢复后的证据

用户反馈“共享已经恢复了”。只读测试板 `/tmp/rtc-audit-sfu.QsaPQ0zx`：13:13:13–14视频包5890→5908、接收帧1029→1038、解码输出1028→1037、Wayland提交980→989，显示status0、解码故障0；场景revision3成功，GUI PID9703。共享源恢复后实际媒体链路已有证据，不再停留在RTP为0的状态。

本段没有成员退出/重新加入的新记录或用户连续性确认，不把恢复发送源的答复扩大为仅SFU成员退出连续性验收。首帧2–3秒延迟与其余核心/故障矩阵仍待处理，音频专项暂停。


### 2026-11-17 核心审查第2批：取消与在途路径（未部署）

补6种真实owner队列交错：SFU answer在途时暂存P2P被后续SFU请求/close取消、在途Stop迟到回执、P2P PreparePath在途被SFU/close取消、成功创建回执迟到。旧代码前两类各复现失败退出134。Auto新增CancelDeferredPeer；取消路径先消费在途P2P任务再Stop/Retire，避免丢path ID；P2P成功创建的迟到回执先保存path供回收，kind/path错误回执不消费job。P2P已选中而切换未收尾的close改为延后SFU意图，不覆盖正在完成的步骤。

auto_coordinator及p2p_coordinator PASS、RK GUI构建PASS、style/diff待本轮末补结果；真实WS session_engine补跑中。没有部署本批新代码，测试板仍 `/tmp/rtc-audit-sfu.QsaPQ0zx` PID9703，rk-client14、仅SFU、card0/25%、采集关闭。第1批共享源已恢复并有RTP/MPP/Wayland增长证据；仅SFU成员退入连续性仍无新用户确认。第2批软件合同不算物理/完整故障验收。详见docs/verification/core-audit-2026-11-17.md。


第2批最终检查：auto_coordinator（六种新交错）、p2p_coordinator（补回执kind/path隔离）、真实WebSocket session_engine均PASS；RK正式GUI构建、191文件风格和diff检查通过。创建回执迟到测试实际等待超过既定1秒期限后消费，不用时间倒退模拟。第2批未部署，板端仍为第1批仅SFU实流版本。下一项先补P2P已选路但收尾未完成时close的独立回归及控制/退出矩阵，再推进首帧计时；不标整个核心审查完成。


### 2026-11-17 产品范围变更：仅保留auto与仅SFU

用户明确RK不需要强制P2P选项。正式GUI删除第三项；公开配置/API仅输出auto或sfu偏好，旧p2p配置读取按auto处理，显式保存时写回auto。ABI历史枚举值保留，不重新编号。自动模式内部P2P协商、实际P2P状态及P2P/SFU切换继续保留。原严格P2P产品任务从后续交付范围撤除，历史组件测试不等于产品入口。

本轮相关GUI/配置/API回归和RK构建正在验证；测试板尚未部署本轮改动。上轮并发/取消审查修复仍在本地，后续并入同批部署。音频专项暂停，服务端不修改。


### 2026-11-17 两种模式范围调整已落地

正式GUI只显示自动/仅SFU；旧p2p配置读取迁移为auto，保存输出auto，直接写入已移除的偏好被配置校验拒绝。C API历史枚举2保留为ABI保留值，公开快照不再输出强制P2P偏好；实际媒体模式仍可为P2P，自动协商不受删除选项影响。

settings、client_api、room_page、qt_window四项回归PASS，RK正式GUI构建、style191和diff通过。测试板新部署 `/tmp/rtc-two-modes.iQnPs62y` PID10663（操作前核验gui.pid/路径），rk-client14、仅SFU、card0/25%、采集关闭；旧audit-sfu GUI受控退出。16:24已正常入房，日志实际收视频包327、接收帧85、MPP输出82、Wayland提交79、显示status0/无解码故障。本次简单控件无需用户重复验收；这些媒体日志不扩大为完整新动态/故障场景验收。

主机包 `/tmp/rtc-two-modes.tar.gz`、暂存 `/tmp/rtc-two-modes-yebrune8`。同批包含前轮并发取消审查修复，已部署不等于P2P故障真机矩阵通过。强制P2P产品任务移出后续范围；继续auto内部切换/退出审查、首帧延迟及生产交付。服务端未修改。


### 2026-11-17 首帧计时与首次显示缓存刷新（优化尚待板测）

已补选路后close、resume任务在途close两个回归，均能回到SFU且只剩原SFU path、关闭后live0；无需新生产状态修复。新增log-cpp video.stage单调微秒阶段，RenderWorker仅首次frame-ready/presented，Qt桥仅首次qt-ready，控制侧来源on/off；SDK渲染模块在网络构建中共用日志DSO，无逐帧日志和媒体/凭证输出。

已部署计时基线 `/tmp/rtc-startup-trace.y9RKvjz9` PID13368，同房间仅SFU/card0/25%/采集关闭，包 `/tmp/rtc-startup-trace.tar.gz`，暂存 `/tmp/rtc-startup-trace-ei6uelx1`。实际MID2帧到渲染603473870086us，Wayland确认+9.774ms，Qt允许显示+1780.474ms，中间约907ms发生尺寸场景更新，证实本地两次1秒快照等待。首次source-on与帧相隔84秒，缺远端开源时间，不能当RK延迟。

随后本地优化：NativeSink原子缓存实际帧尺寸，按MID+producer对应路由；Worker内部InspectVideo仅读缓存，不做GetStats；非空场景最多3秒/40ms首次显示窗口，就绪后关闭，完整统计仍1秒优先；视频回执不覆盖音频健康，模式失效丢旧视频缓存，Close清窗口。receive_worker/video_scene/auto/Qt桥回归PASS、RK构建PASS；真实WS回归补跑中。优化版尚未部署，稍后同阶段板测与用户源开关验证。详见docs/verification/video-startup-latency.md。


### 2026-11-17 首帧优化版已部署，等实际计时/用户开关

补选路完成后的close、恢复job在途close两个控制回归PASS，回SFU并退役旧路径。首帧计时基线已证实frame-ready→Qt-ready1780.474ms，Wayland仅9.774ms。本轮实际帧尺寸缓存+轻量video snapshot+有界40ms/最多3秒首次显示窗口已实现，正常GetStats仍1秒；视频回执不覆盖音频健康，当前scene版本/尺寸/commit全就绪才结束窗口。定向worker/scene/auto/Qt桥、真实WS session_engine PASS，RK构建/style193/diff PASS。

测试板新 `/tmp/rtc-first-frame-fast.4llIw1eo`，rk-client14、仅SFU、card0/25%、采集关闭。旧 `/tmp/rtc-startup-trace.y9RKvjz9`已精确SIGTERM退出。包 `/tmp/rtc-first-frame-fast.tar.gz`，暂存 `/tmp/rtc-first-frame-fast-9d5rvo4q`。本轮已部署，但新性能/实际画面尚待计时与用户源开关确认，勿标整体性能验收通过。


### 2026-11-17 16:54 首帧优化已真实确认改善

当前测试板 `/tmp/rtc-first-frame-fast.4llIw1eo` PID15561，rk-client14、仅SFU/card0/25%/采集关闭，主机包 `/tmp/rtc-first-frame-fast.tar.gz`、暂存 `/tmp/rtc-first-frame-fast-9d5rvo4q`。旧计时基线保留。

MID2共享五次源关开已实际记录：frame-ready→Qt-ready分别64.850/77.464/67.497/55.799/51.014ms，旧基线1780.474ms；来源本地可见性完成→Qt-ready314–390ms；Wayland确认6.8–10.2ms。用户明确说“现在看快了很多”。此轮仅SFU共享性能改善有用户确认，摄像头/auto/P2P/完整网络与长稳矩阵不能自动标通过。原音频专项继续暂停。

下一步回到完整动态来源/auto角色与异常恢复矩阵；如继续优化摄像头也须先采实际阶段计时。核心审查并非全工程已审完，生产发布/上行/同UID双源等仍未完成。详见docs/verification/video-startup-latency.md。


### 2026-11-17 17:15 摄像头恢复确认、关键帧计时，等待auto15准备

用户确认摄像头反复开能恢复、画面正常，偶尔仍比Windows慢；没有确认本轮成员退出/重入。快速连续状态翻转的真实队列合并回归已补，最后状态生效/无全局暂停/owner不变PASS。

当前板端 `/tmp/rtc-camera-stages.d6vBJTDN` PID18905，rk-client14、仅SFU、card0/25%、采集关闭；旧first-frame-fast已受控退出。包 `/tmp/rtc-camera-stages.tar.gz`，暂存 `/tmp/rtc-camera-stages-ormcjk2h`。新增route-bound、限频IDR decode-input/output，source_id/rtp_timestamp关联frame-ready；logging/auto/render/Qt桥/RK构建/style193/diff PASS。编译时自己误用了公开M146 content.name，已依据pc/session_description.h改mid()，无SDK变更。

实际camera MID4样本：sourceOn605420263146→IDRinput605421082550（819.404ms）→MPPout605421084890（2.340ms）→Render605421085162（0.272ms）→Wayland605421091866（6.704ms）→Qt605421151922（60.056ms）。较长等候在完整IDR进入解码器之前，不能直接归因发送端/SFU/网络/SDK；摄像头偶发慢仍未解决。对照Windows轨道sink持续绑定与UI清帧流程，未盲目把RK全部sink/MPP常驻以牺牲资源预算。

已向用户异步提问：一台Windows选auto进新rk-auto15并开H264共享，第二台先不进，准备好后RK再移动。当前先保持rk-client14会话，等待Windows准备；后续验证P2P→三人SFU，不能因为仅SFU软件/共享验收就跳过auto实流矩阵。音频专项仍暂停，不修改服务端。
