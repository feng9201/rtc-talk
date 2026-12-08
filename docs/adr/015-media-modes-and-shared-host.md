# ADR 015：媒体模式合同与共享媒体宿主

日期：2026-11-11。状态：合同及目标架构确定；模式配置/入房守卫、只读模式快照API和正式GUI入口已实现；SDK资源宿主及音频路径门控已实现并完成无声板端资源测试；会话层并存接管、P2P及切换尚未实现。

## 模式语义与当前行为

配置 schema_version=1 新增可选 media_mode：auto（兼容旧配置默认值）、sfu、p2p。
应用层使用 MediaPreference，不让 GUI 拼协议字段。偏好不代表实际路径或媒体可播放。

| 偏好 | 最终产品合同 | 当前实现 |
|---|---|---|
| auto | 接受服务端选择，P2P失败可受控转SFU | 仍声明 caps.p2p=false、p2p_video=false；只接受SFU入房结果 |
| sfu | 仅SFU；不允许悄悄运行P2P | 创建房间时传 policy.media_mode=sfu；既有房间策略不一定改变，返回P2P则入房失败 |
| p2p | 严格仅P2P；不暗中降级SFU | 配置可读写；C API创建返回 RTC_CLIENT_UNSUPPORTED，不启动连接或设备 |

未知、空值、非字符串配置拒绝；程序构造非法枚举拒绝。现阶段入房响应缺失、非字符串、未知或P2P模式均为协议错误，不能进入Joined。
未来P2P已实现时，服务端返回合法但不符合本地严格偏好的模式，应使用明确的mode_conflict终态，退出房间并回收资源。
当前协议错误沿用会话控制器既有失败清理流程，不伪造服务端已执行room.leave的证据。

服务端源码对照（只读，未修改）：
- server/src/call/mode-policy.ts：stickySfu、sfu策略、非free发言模式优先SFU；只有正好两人且双方具备P2P能力时选P2P。policy=p2p仍可能SFU。
- server/src/call/room-mode.ts：服务端分配session/peer/offerer或answerer，通过room.mediaMode请求转SFU，等接管确认后p2p.close。
- plan/talk-protocol.md：p2p.offer/answer/candidate及p2p.state使用session隔离；默认不自主SFU→P2P。
- Windows domain/types.h及网关：auto/sfu/p2p偏好值与服务端一致。本客户端不把服务器的“P2P偏好”误标严格保证。

## 目标分层与目录（落地状态见文末增量）

UI → frontend → C ABI/gateway → SessionEngine → ModeCoordinator → P2P/SFU适配器 → MediaHost。

- application/media_mode.h：已实现启动偏好；后续增加实际模式、切换阶段、目标与原因的独立类型。
- application/mode_coordinator.*：目标状态及有界事务，不持有Qt或SDK对象。
- media/media_host.*：唯一设备、共享线程/工厂、主音量、路径门控、全局解码预算。
- media/p2p_session.*、media/sfu_session.*：独立协商上下文；不自行打开第二套声卡。
- engine/talk_session_port.*：协议转换、session/generation校验及切换请求回复。
- UI只读取应用快照与提交命令，不直接触碰PeerConnection、MPP、Wayland对象。

## 设备与帧所有权

MediaHost独占ADM/ALSA输出与网络/worker/signaling线程。每个路径有自己的PeerConnection、协商序列和路由，但复用宿主；不能直接再创建一套当前WebRtcReceiver来模拟并存。
用户主音量与路径门控分离；提交接管后只有一条路径可听。静音、音量改变、离房必须同时作用于切换中的所有上下文。
采集继续关闭；有效设备明确前不因P2P开发打开麦克风。

MPP池/帧租约归独立资源拥有者，路径退出先停新输入，撤掉UI显示场景，等待实际Wayland release/渲染排空，再销毁池。
不能用超时直接释放仍在显示的DMA-BUF；超时上报关闭失败并保留必要所有者直至进程受控退出。
Qt透明区域必须先恢复不透明再替换路由，异步旧代回执不得重新打洞。

现有硬限制保持：单池80MiB，总192MiB，最多3池，最多两路有效输入，上限1080p。
旧新两路共4个解码池不可同时预热；按源分阶段接管：保留旧显示帧，停旧源解码并排空，预算允许后预热新源，再迁移第二源。
冻结旧帧可能占用旧池，必须计入预算；若释放不足则先撤帧排空并明确短暂视频等待，不能承诺无缝或提高预算掩盖问题。
该策略需要真板测量，尚不构成切换验收。

## 状态与事务

稳定态 Idle / SfuActive / P2pActive；过渡态 Preparing / AwaitingMedia / Committing / Retiring / Failed。
事务键包含连接generation、room generation、p2p session、switch revision；只接受当前事务事件。

1. 服务端请求或初次入房启动事务，验证偏好、角色和能力。
2. 旧路径保留；新路径静音准备SDP/ICE和受预算约束的视频。
3. 新路径满足协议接管条件后，控制线程提交音频门控和显示路由。
4. 正确回复room.mediaMode；按协议收尾旧session，排空并释放资源。
5. 准备失败：自动模式保留仍健康的旧路径并报告失败；严格模式明确失败。旧路径已失效则不能假报仍可用。
6. 离房/断线/关闭取消事务及待处理请求；关闭中不得重开设备，迟到候选、答案、帧回执丢弃。

每步有独立期限；P2P连接按协议10秒超时；切换不能通过sleep等待或阻塞GUI线程。
只在服务端要求时迁移，第三人入房按服务端P2P→SFU流程，不自行发起反向切换。

## API与GUI后续增量

当前通过原有settings_json新增偏好，原有C结构布局、命令编号和导出不变。
已新增独立版本化模式快照：偏好、实际、generation、revision及能力。目标、阶段、原因随切换Coordinator后续增加；Unknown必须可表示，不从Joined推断媒体Ready。
在线切换命令待Coordinator实现后再开放，必须有受理ID与成功/失败/取消终态；不能先提供空实现。
连接页选择偏好，未实现P2P入口禁用并说明；房间页显示服务端确认的实际模式与切换状态。

## 验证与出口

本轮只验证配置兼容/拒绝/持久化、C API不支持返回、真实回环WS的SFU政策及不支持模式拒绝。
之后依次验证共享宿主单次设备打开、门控、旧session隔离、关闭/预算单测，再真板验证两种P2P角色及第三人切换。
板上已验收SFU版本不因本轮主机测试而记为已部署新版；音频日志专项继续暂停。

## 2026-11-11：宿主首轮落地

实际文件：
- libs/media/webrtc_media_host.h/.cpp：私有M146宿主，持有ADM、三线程、工厂、全局视频预算、渲染器和解码诊断。
- libs/media/webrtc_output_inventory.h：共享设备枚举，仍不启动采集/播放。
- include/rtc_client/media/audio_path_gate.h：无SDK的两路径准入、单活跃路径、主音量及不复用ID。
- libs/media/webrtc_receiver.cpp：保留SFU SDP、track与统计职责，设备初始化/终止、工厂和音量委托宿主。

Attach默认把当前和未来音轨设为零；Select在同一个SDK信令执行器先静音全部路径，再打开唯一选中路径。
主音量修改对所有已附加路径生效，未来OnTrack使用同一门控值。Detach先静音并Close Peer，再删除其观察器回调。
每条路径持有宿主直到自身Peer/回调解除；最后一个持有者销毁时，工厂→渲染排空→设备→线程按顺序释放。
当前RenderWorker析构会等待真实销毁，不把它冒充有界关闭保证；超时与进程退出策略仍属R4。

当前MakeWebRtcReceiver仍装配一条SFU路径和一个宿主，不能创建第二个独立MakeWebRtcReceiver来做P2P切换。
后续应用媒体上下文必须把同一个宿主交给P2P/SFU路径；路径工厂、切换Coordinator和渲染场景接管尚待接入。
两条有视频路径同时调用现有scene接口仍不被支持；场景revision、路由和预算分阶段接管须完成后才能启用。

证据见[共享宿主验证](../verification/shared-media-host.md)。资源测试不发送SDP/RTP，不证明真实双路径媒体或无缝切换。

## 后续落地：上下文与显示权

[ADR016](016-media-context-and-scene-ownership.md)取代上节“应用媒体上下文/路径工厂/场景接管尚未接入”的状态描述。
当前接收工厂已返回共享MediaContext，SFU路径工厂及显示权/全局渲染版本已接入；P2P适配和服务端切换、Qt跨路径接管与实流验收仍未完成。
