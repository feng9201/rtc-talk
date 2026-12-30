# RK 客户端架构基线 v2

状态更新：2026-11-11。现有SFU/GUI链路已落地，未来职责不因出现在架构图中就视为完成。
已实现会话控制、WS/RPC、配置、C ABI、前端宿主、Qt页面和独立媒体DSO；
真实1080p H.264经M146→MPP→Wayland→Qt呈现，用户已确认共享音视频、成员区和最新布局。
当前接收器仍仅支持SFU，没有P2P协商或模式切换。

后续设计与顺序以[开发计划v2](../plan/development-plan.md)为准：先明确三模式语义，
设计共享MediaHost、单一输出、路由/代际与切换资源所有权，再实现P2P及P2P→SFU。
本图保持分层边界，具体新增类/接口在对应ADR中冻结。

## 边界和分层

参考 Windows 客户端的领域/应用/Engine/API/媒体/UI 分离，保留 RK 自身平台边界：

```text
Qt UI / thin CLI
       ↓ client gateway（命令提交、事件解码、快照）
版本化 Client API（不暴露 SDK、Qt、C++ 分配所有权）
       ↓
Engine 控制执行器
  CommandRouter ─ Operations ─ EventSink/SnapshotStore
  SessionController ─ RoomController ─ AudioController
       ↓ ports
  Signaling/RPC adapter    Media adapter    Settings/Credential provider
                            ↓ 独立媒体 DSO
                    libwebrtc / ADM / APM
                    MPP decoder / Wayland sink
```

Domain 无 JSON/Qt/网络/SDK 依赖；Application 编排强类型业务命令；Engine 管执行、时序、
代际、命令终态和快照。协议 JSON 只在网络 adapter，公共边界 JSON 由 gateway 解析。
CLI 只负责参数/命令输入、事件展示、启动和退出请求，不能复制会话编排。UI 不调用 SDK。

## 生命周期和并发

- 单一控制执行器串行修改会话/房间；跨线程消息有 generation、operation_id、deadline。
- 公开操作先校验/准入，接受后恰好一次终态；拒绝不产生假 operation；关闭取消仍有结果。
- hello/join/publish/subscribe 串行约束由 controller 持有，不靠深层匿名回调互相维系。
- WebRTC network/worker/signaling、解码及 Wayland 各有归属；SDK 调用不阻塞 UI/控制线程。
- SDK 异步结果回到控制执行器再校验代际；数据队列、任务、RPC、日志和视频帧全部有界。
- 错误区分配置、授权、网络、超时、设备、codec、渲染、取消与内部错误；保留阶段和稳定原因码。

## 正常退出、异常与恢复

主动离房、SIGTERM 和 UI 关闭统一进入退出事务：立即关麦 → 停止接受命令 → 有截止时间的
leave/bye → 关闭媒体/transport → 回收 worker → flush 日志。重复调用幂等。
断线先关麦，按服务端 TTL 恢复；凭证错误、被踢、主动退出不自动重新入房。
SDK 内阻塞不可靠时，应用协议有关闭 deadline，发行部署有进程 watchdog 和可追溯故障结果；
不能以 unsafe detach、线程强杀或测试 timeout 冒充 SDK 资源已正确回收。

必须实测：重连/resume/快照、旧回调拒绝、SIGTERM 后成员消失、重复关闭和故障回收。

## 媒体和平台

音频：ADM → APM → 编码前安全 gate → Opus；接收 Opus/NetEq → 音频混合 → ADM。
发送权限同时受用户意图、服务端许可、会话、设备和 floor 约束，撤权立即关 gate。
设备 profile 独立定义输入/输出、声道/采样率、身份及验证状态；未验证采集不自动视为可开麦。
本板已由用户确认 card 1 / 48kHz 双声道 / 0.25 数字幅度对讲播放正常，card 0 有效采集未知。
通用索引、模拟 ADM 和仅返回 RUNNING 的健康检查不能代替板级适配与端到端验收。

视频：WebRTC EncodedImage → 外部 MPP factory → 带池代际的 NativeFrame lease → WebRTC
调度 → latest-frame mailbox → Wayland linux-dmabuf → wl_buffer.release。无视频采集/发送。
按真实 codec、PT、stride/offset/modifier 和预算准入，分辨率切换不能提前释放显示中的旧池。
完整 offer 保留，只拒收不支持的媒体；资源不足/暂停/低fps/断显都有明确状态，不谎报成功。

OpenSSL 与 SDK BoringSSL 继续通过独立 DSO、符号隐藏及链接检查隔离，见 [ADR001](adr/001-isolate-media-tls.md)。
既有 C++ 媒体工厂仅在实验区，不作为将来的公共 ABI。

## 安全和诊断

TokenProvider/SettingsStore 注入，凭证不入参数、配置明文、日志或事件；正式 WSS 验证链和域名。
日志记录 operation、generation、阶段、原因、远端码和耗时，禁止任意异常文本及敏感协议正文。
公开快照应足以重建 UI；运行状态、协商状态、收包、设备运行、解码/出声是不同事实。
构建制品记录工具链、SDK版本、依赖、许可和校验值。组件通过不等于 GA；发布需干净机部署、
升级/回滚、正式鉴权/TURN/TLS、故障和长稳验收。


## 视频场景与呈现桥接增量

RoomVideoBridge 只读取权威轨道快照、成员 tile 几何并调用 FrontendSession。
输入经 FrontendSession → SessionRuntime → 两个新增 C ABI → Engine 最新场景邮箱 →
TalkSessionPort → ReceiveWorker → AudioReceiver::SetVideoScene；呈现回执反向通过
缓存快照投影。SetVideoScene 与 cheap video_status 不触发音频设备查询/GetStats。
变更场景和正常退出先恢复 Qt 占位；队列受理、媒体应用、合成器提交是三个独立状态。
SDK factory/track sink 注册尚待接入，当前后端明确不支持场景控制，不伪造视频 enabled。

## 共享宿主当前实现（2026-11-11）

SDK资源已从WebRtcReceiver拆入私有WebRtcMediaHost：一个ADM、一套SDK线程和工厂、共享视频预算与渲染器。
SFU路径通过宿主初始化、控制主音量和回收；两路径门控先关闭全部路径再放行一条，支持为后续P2P预热保留静音路径。
当前应用仍只有一条SFU装配链；不能通过复制接收器创建第二套设备。共享应用上下文、P2P适配、scene接管和有界异常关闭尚待完成。
详见[ADR015](adr/015-media-modes-and-shared-host.md)与[板端资源验证](verification/shared-media-host.md)。

共享装配已由MediaContext落地：初始SFU及备用SFU来自捕获同一宿主的路径工厂；SDK显示权和渲染版本统一管理。
内部任务回执给出实际active_path，失败交接保持静音并先排空残留。服务端模式事务、P2P及Qt跨路径接管尚未完成。
[ADR016](adr/016-media-context-and-scene-ownership.md)为当前上下文与所有权合同。

R2的P2P路径复用同一SDK宿主，Offer/Answer/ICE通过ReceiveWorker执行，SDK回调只入有界值队列；P2pSession按generation/serial/session/peer隔离事件。
当前尚未装配房间p2p.*信令，所以能力和公开P2P配置保持关闭。详见[ADR017](adr/017-p2p-negotiation.md)与[实测证据](verification/p2p-backend.md)。

2026-11-12新增独立Engine层P2pCoordinator，将房间assignment/p2p通知转为有界媒体任务并核对回执；公开P2P门禁继续关闭。
内部strict流程已通过回环。首次协商后启用媒体的路由更新仍须在正式GUI开放前补齐，参见[ADR018](adr/018-p2p-room-coordination.md)。


2026-11-17 auto：libs/engine/auto_coordinator.{h,cpp}负责服务端驱动的有界切换、延迟SFU应答、失败回滚；p2p_coordinator支持外部提交选路。MediaContext/ReceiveWorker提供指定路径快照和暂停解码任务。保留同一SFU PC/DTLS，唯一Host/工厂/ADM不变；video_decode_gate按远端SSRC路由活动解码并排空旧上下文，备用路径不重复占用MPP池。API/UI只消费实际模式和事务快照，不处理SDP。现有服务器源码未改，不调用新增服务器接口。详见ADR019及auto验证记录。

## 会话恢复所有权（ADR020）

会话端口按服务端时钟映射发言权期限，发布剩余恢复时间。FrontendSession 管理跨认证、连接、握手的总预算。独立 GUI 与 CLI 在最终句柄销毁时启用 ReleaseGuard，详见 [ADR020](adr/020-session-recovery.md)。可选输入故障只关闭上行门控，保留接收器，诊断与 GUI 独立显示采集错误。

FrontendSession拥有一次用户工作流和有限恢复预算；SessionRuntime 在同一次用户操作内按顺序复用可恢复句柄，清理失败或传输尚未关闭时禁止重连。TalkSessionPort 在内存维护会话标识和入房确认状态，断线时关闭上行门控。稳定媒体可以保留，切换中或失效的媒体在重建前等待旧 worker 释放。RecoveryPolicy仅处理错误分类、退避/稳定期预算，不调用网络或SDK。GUI订阅FrontendSnapshot并提交带前端代际的scene/增益，不能驱动协议重放；权威成员与实际媒体模式取自恢复快照或新入房结果，设备/canvas/模式偏好及最后实际增益来自冻结配置。旧 C ABI 入口保持原行为，续接使用显式创建入口。

## 来源身份与渲染身份（ADR021）

逻辑来源键为UID+source，传输绑定为MID+producer_id+UID，成员行键仍为UID。两路选择策略在SDK独立接收合同中，SDK适配只筛合法codec/方向并执行绑定；GUI为同成员camera和screen创建独立窗口，Render view ID不等于route下标。此三层身份分别处理，避免暂停、替换producer、route排序变化时串画面。既有MPP/DMA预算不变，新sink可使用公开VideoTrackSource接口请求一次关键帧，不把GUI几何刷新当成视频源重启。

## 2026-12-09：显式本地采集

新增独立AudioCapture（libs/audio），使用受控miniaudio进行原生ALSA S32采集/归一化；CaptureDevice只替换WebRTC的输入分支，播放仍由原ADM负责。Host在首个Peer完成SDK回调注册后启动唯一输入，停止先撤销门控和等待回调，再释放factory/设备。采集状态经Engine缓存→新增C ABI→Frontend→GUI投影，不由GUI操作SDK。音频发布、本地sender及房间听音仍未完成；见ADR022和采集验证。
