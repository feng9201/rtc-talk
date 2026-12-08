# ADR 019：以Windows auto为基准的RK模式编排

日期：2026-11-16。状态：源码对照及实施设计；auto完整切换尚未实现，不开放自动P2P能力，不将设计计作实流通过。用户最新要求优先auto，覆盖此前优先严格P2P的实施顺序。

## 已核对的实际实现

参考仓库只读，未复制Windows工程或改服务端：

| Windows文件与函数 | 当前真实行为 | RK应沿用的协议行为 |
|---|---|---|
| libs/engine/src/session_controller.cpp，ConnectAndJoin处理 | auto/sfu/p2p进入创建策略；hello始终声明p2p和p2p_video；join同时传talk_mode，返回SFU亦MarkJoined | auto具备完整切换后声明P2P；单人SFU响应正常入房，不以等待第二人为错误 |
| 同文件room.join回调 | 先解析实际media_mode，未提供时另有兼容回退 | RK继续严格校验必需字段，合法SFU/P2P均接受；不把本地偏好冒充实际模式 |
| libs/engine/src/media_orchestrator.cpp，HandleMediaModeRequest | 收到P2P分配，启动对应角色，成功受理后响应；SFU请求暂存并准备媒体 | 服务端主导目标选择，RK不按本地人数自行猜测模式；P2P应答表示协商受理，非视频已显示 |
| HandleMediaEvent(audio.connection) | P2P connected时暂停SFU，failed/closed恢复SFU并上报p2p.state | 保留可回退路径；错误不能直接走严格模式的整会话退出逻辑 |
| ApplySfuOfferRequest/PublishSfu/TryCompleteSfuSwitch | SFU发布/订阅均完成才关闭P2P并应答切换 | RK无发布路径，不能等待不存在的发布任务；仅接收准备、实际选路与显示屏障完成才应答 |
| ScheduleSfuSwitchTimeout/FailPendingSfuSwitch | 5秒切换期限；超时失败应答，保留当前P2P，不假报成功 | 有界事务与失败回复；RPC/媒体任务/排空期限统一，不超过服务端请求期限 |
| CloseP2p/p2p.close | 清理P2P并恢复SFU | 清理旧session/候选/帧；迟到close只作用于对应旧路径，不能关闭新路径 |

Windows的SFU发布与订阅成功是协议/路径准备证据，不等于人眼/实际听音验收。RK也必须分开记录协议就绪和实际媒体证据。

## 与RK现状的明确差距

1. auto当前caps.p2p=false，既无两人自动P2P，也无P2P回SFU编排。
2. P2pCoordinator只处理初次P2P；成功后会退役初始SFU，这仅适用于从未有媒体的空路径，不能直接用于auto中正在显示的SFU。
3. TalkSessionPort的SFU offer直接Answer当前路径；auto中必须Answer指定的SFU准备路径，不能把SFU SDP应用到P2P。
4. 严格P2P遇SFU响应错误16退出；不能复用此错误处理作为auto回退。
5. Qt已具备源变化遮挡/空场景回执，但尚未连接跨路径接管。新旧MPP池预算不得超过192MiB/3池。
6. 当前公开模式API仅偏好/实际；无切换目标、阶段或失败回退状态，需要兼容增量而非重排旧C结构。

## 落地职责

- application/媒体切换事务：generation+revision+目标路径+旧路径+请求标识；Preparing/AwaitingReady/AwaitingBlank/Committing/Retiring/Failed。就绪、失败、取消、超时均有终态。
- engine：协议适配、RPC延迟应答、SFU offer定向路由、P2P协调器事件交接。不能在GUI/main堆切换逻辑。
- media：复用唯一Host/ADM；PreparePath、AnswerPath、指定路径Inspect、SelectPath、RetirePath在同一有界owner队列完成。路径检查与选路回执必须携带路径ID，不能用当前路径快照证明备用路径已就绪。
- UI：读取实际/目标/阶段；切换时先Qt不透明，确认空场景后排空旧Wayland租约；新路由与新呈现回执匹配才打洞。麦克风保持可见禁用，采集/音频专项仍暂停。

## 顺序与失败行为

### 入房与SFU转P2P

合法SFU响应即入房并运行接收；第二人引发P2P分配后准备静音P2P路径。旧SFU仍拥有声音和画面；新P2P连通不等于已显示，不能提前退役旧SFU。进入显示接管屏障后按预算停旧解码/排空，SelectPath成功再发布实际P2P。旧SFU是否保留PeerConnection与其解码器资源释放必须分别处理，不能为保留回退超预算。

### P2P转SFU

缓存服务端SFU请求，保留P2P；准备静音SFU，后续sfu.offer只交该SFU路径。RK接收协商完成并检查目标路径状态后进入显示屏障，选路成功再回复服务端。随后匹配p2p.close/本地退役，重复和迟到事件幂等处理。目标失败回复错误，保留仍健康旧路径；两者失效则明确失败，不伪造播放。

### P2P准备失败

上报failed，等待服务端SFU决定，允许继续健康SFU。不得把P2P失败统一升级成整个控制房间失败；严格p2p偏好属于另一合同，先保留不扩大到auto。

## 服务端边界

现有server/src/call/room-mode.ts已经实现单人SFU、两人P2P、SFU切换等待应答；因此“初始SFU”本身不是需要消除的错误。先与Windows对齐协议，不为了迁就RK强行让单人房间返回无分配的P2P。

用户允许必要的服务端修改，但修改须有具体协议/运行证据：候选项为只接收客户端的SFU就绪应答及退房后sticky策略。当前未修改服务端、未改运行配置/部署；不能未经验证重置现网房间或将本次故障归于服务端。

## 实施与验收出口

A1：指定路径快照/就绪和事务组件；目标与当前隔离、队列背压、超时/取消/旧回执测试。
A2：SFU到P2P，保留旧路径、Qt屏障与资源预算，真实控制回环。
A3：P2P失败/第三人到SFU，延迟ACK、定向offer、回滚/旧session释放和重复通知测试。
A4：更新公开阶段快照、正式GUI状态及auto能力声明，只有A1–A3通过才启用。
A5：正式GUI真实房间，RK先入/Windows先入、第二人加入、共享启停、第三人加入/离开、失败回退、离房/退出；确认RTP→MPP→Wayland与实际画面。音频专项继续按用户指令暂停，不能记录为音频通过。

本ADR是Windows对照后的开发依据，不是以上步骤的完成记录。


## 本轮落地增量

A1首项已实现：AudioReceiver::SnapshotPath、MediaContext指定路径快照及ReceiveWorker::InspectPath/kPathSnapshot，沿用同一有界队列、generation、关闭屏障和路径ID，不增加C导出。真实SDK工厂返回的MediaContext会查询目标MediaPath自身snapshot；不会SelectPath或改变当前门控。

media_context/receive_worker两项主机测试通过：目标path=2的快照与active_path=1明确区分，原声音/显示owner仍为1；错误路径、零ID和过期generation拒绝。该证据仅为软件契约，不是备用路径真实媒体就绪，也没有实现完整切换事务。auto能力声明仍未开放，未部署新内部C++ ABI到板端。

RK接收DSO构建通过，日志/tmp/rtc-auto-path-inspect-rk-build.log；不是完整GUI重建/板端部署或auto实流验收。


## 2026-11-17约束修订：只改客户端，服务端仅提需求

用户明确禁止直接修改服务端，本轮服务端源码/测试差异已撤回，未部署。服务端建议另见rtc-server/rtc-talk/plan/rk-auto-mode-server-requirements.md。

auto保留同一个SFU PeerConnection/DTLS/MID，不调用sfu.resetRecv，不要求新增服务接口。切回使用既有sfu.restartIce {pc:"recv"}请求刷新当前消费者offer。SFU→P2P时保留SFU路径但暂停其解码器，回SFU只退役P2P。

单一媒体宿主/工厂/ADM保持不变。M146 EncodedImage.PacketInfos提供SSRC，自有VideoDecodeGate将远端SDP声明的SSRC绑定到路径；同一SSRC跨路径冲突拒绝，不猜来源。全局暂停等待所有MPP worker释放解码上下文、Qt/Wayland排空后切换active路径；恢复后仅活动路径能重新申请MPP池，备用SFU仍收网络但不重新分配解码池。独立解码器测试无路径宿主时保留原工厂用法；宿主模式缺失来源且不能唯一定位时拒绝解码，不串流。

仅接收且无当前订阅时，刷新成功后异步等待offer合并窗口，再按指定路径空快照确认接收器可用。该状态不表示收到RTP/解码输出；后续offer仍走正常事务。此处更强的订阅/offer版本信息已作为服务端需求提出，未伪装现有响应有empty字段。

已修正能力声明为Windows一致的对象codec数组。auto公开阶段快照新增独立C结构/查询，旧结构不变；正式GUI显示实际模式与切换目标/回退状态。
