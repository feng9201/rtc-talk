# ADR 017：P2P协商后端与会话隔离

日期：2026-11-11。阶段：R2进行中；后端及角色/隔离组件已实现，房间协议编排未接入。

## 协议与资源约束

以实际server/src/call/room-mode.ts为准：session/peer各64字符，SDP上限65536，candidate上限2000，session中候选转发总额100；与SFU的128KiB SDP边界分开。
服务端指定offerer/answerer；客户端不自行竞选角色。所有应用事件绑定连接generation、协商serial和session；远端消息还必须匹配peer。
旧session/旧连接回调、错误对端、错误角色、重复SDP在SDK前拒绝。服务端当前没有P2P重新协商事务，失败/重复的协商对象不重用，需退役后新建路径。

当前仍不启用caps.p2p/p2p_video、严格P2P配置或GUI选项，保持既有SFU行为。后端可创建P2P路径不等于产品支持该模式。

## 实际目录

- media/peer_negotiation.h/.cpp：SDK无关候选/事件、64KiB/2000字节校验和128条有界回调信箱。
- application/p2p_session.h/.cpp：纯控制线程角色/阶段、session ticket、提前候选缓存、候选总预算、初始/断连后10秒期限。
- media/webrtc_receiver.cpp：同宿主P2P路径，创建本地Offer、应用远端Answer、异步添加候选及回调值复制；SFU继续使用原Answer流程。
- media/media_context.cpp：指定路径的协商接口委托，不改变活跃/显示路径。
- media/receive_worker.cpp：CreatePeerOffer、ApplyPeerAnswer、AddPeerCandidate、PollPeerEvents任务进入既有有界队列，复用generation/关闭屏障。

PeerEventQueue不捕获Receiver或Engine指针；SDK线程只投递值对象。信箱溢出/非法候选导致故障锁存，不能静默丢信令；Take不清除故障。
SDP、candidate地址与凭证不写日志。候选路径只保留host/srflx/relay分类；local/remote任一为relay均报告relay，不能因本端host而误判直连。

## 后端协商合同

Offerer在初次Offer前按顺序创建audio/camera/screen三条transceiver；mid预计0/1/2。RK不创建本地音视频源，音频recvonly，视频在获准且有视频配置时recvonly，否则inactive。
Answerer先SetRemoteDescription，再按可接受路由设置接收方向，创建/提交Answer。沿用已实现的H.264 MPP decoder factory，不修改私有SDK构建参数。
Offerer仅在本地Offer之后接受一次Answer；重复创建Offer/重复Answer或角色不符拒绝。单次SDP/ICE操作至多等待5秒；等待对象不含Receiver指针，SDK迟到回调不会访问已销毁路径。
ICE候选必须在远端描述成功后应用；应用层先缓存提前到达的候选，不盲目送入SDK。空候选为结束标记，不把空字符串送给candidate解析器。
SDK选路分类与连接事件可能先后到达，必须同时具备connected和已知path再报告可用；ICE connected不代表RTP或媒体可播放。

## 控制状态

Offerer：MakingOffer → AwaitAnswer → ApplyingRemote → Connecting → Connected。
Answerer：AwaitOffer → ApplyingRemote → Connecting → Connected。
任意非终态可Failed/Closed；断连后进入Connecting并重新计10秒。到期不能被迟到Connected覆盖。
稳定连接后的候选对切换可更新path（尤其relay）；相同path重复事件无需重复发布。
协商serial单调递增，连接内保留最多64个session防重放；超过上限需明确失败并由上层重建连接，不无限存历史。

## 后续房间接入（尚未实现）

TalkSessionPort需将room.join/room.mediaMode中的assignment交给会话组件，按角色提交指定路径任务，并通过p2p.offer/answer/candidate/state转发；不能在GUI/main中解析协议。
任务回执须同时匹配generation、job、path、P2pTicket；定时排出本地事件和提前候选，不能用GetStats轮询替代信令事件队列。
远端UID与source/mid映射为本地稳定路由身份；不伪造SFU producerId。视频路径准备仍受192MiB/3池限制。
连接就绪后先按ADR016接管；Qt恢复不透明及新场景回执必须参与。room.mediaMode的服务端应答和P2P→SFU属于R3，不能现在假应答成功。

## 验证门槛

主机验证字节边界、错误角色/对端/旧ticket、提前ICE、候选超额、回调信箱并发/溢出、重复SDP及超时。
RK测试用真实M146两条路径交换SDP/候选、等待双端connected及路径分类；两个端点均不发送媒体，不证明真实Windows互通、物理声音或MPP帧显示。
完成房间接入后再验收Windows双方角色、真实H.264视频、断线及切SFU；通过前能力保持false。
