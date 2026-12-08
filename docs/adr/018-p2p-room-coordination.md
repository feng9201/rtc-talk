# ADR 018：P2P房间信令协调

日期：2026-11-12。阶段R2进行中，协调器及动态路由已实现/回环验证；带接收后端的构建已开放严格P2P入口，Windows实流待验收。

## 分层

TalkSessionPort负责RPC/成员权威状态与错误收尾；独立P2pCoordinator负责房间P2P任务编排，复用P2pSession和ReceiveWorker，不把SDK或JSON解析放入GUI。
协调器保存连接generation、媒体generation、P2pTicket、任务ID及路径ID；任意旧回执不能推进新协商。
每次最多一项P2P SDK任务在途，按50ms周期取事件，分批转发候选；不用GetStats代替信令事件。

## 初次入房及模式合同

- 默认auto继续仅声明SFU能力，R3未完成前不自动进入P2P。
- 内部strict P2P流程可以在无其他成员时等待，控制房间入房成功不等于启动SFU。此时实际媒体模式Unknown，不接受sfu.offer。
- 有远端成员时，strict P2P遇到SFU选择明确失败；运行中服务端要求SFU也应明确失败退出，不能假回成功。
- 上述单人等待细化ADR015的严格P2P：禁止实际SFU媒体，不必拒绝等待第二人的控制房间。
- 公开C API/Frontend/GUI统一读取P2pReceiveAvailable()，其值来自application组件编译时的接收后端能力；不在不同消费方头文件中各自判断宏。无后端仍不支持；有后端且配置有效profile时允许严格P2P。auto仍SFU。代码入口开放不表示生产P2P验收通过。

## 协商顺序

1. 复用已初始化媒体上下文，准备静音P2P路径。
2. 服务端指定offerer：创建Offer并转发；answerer：先应用Offer再创建Answer。
3. 入房响应之前的通知最多暂存一个SDP及100个候选，分配确认后再验证session/peer/role；不无限保存旧消息。
4. 本地事件有界取出、转发；提前远端ICE只有描述应用成功后才逐个提交。
5. 同时观察connected与已知候选对，再选中P2P路径；初次切换的旧SFU路径从未接收媒体，无旧视频孔洞。
6. 验证真实active_path回执，转发connected，退役初始空SFU路径，恢复正常媒体检查。
7. 后续断连/超时/队列溢出/SDK失败进入明确终态，交给端口统一关闭；离房先停止协商及迟到事件，再走媒体关闭屏障。

room.mediaMode的同分配P2P请求可幂等受理；不同重叠分配拒绝并清理，不复用处于未知状态的SDK路径。
R3的SFU接管与真正就绪应答尚未实现，不能用ICE connected冒充媒体接管完成。

## 视频边界

按session+peer+mid建立本地命名空间路由，mid1为camera、mid2为screen，不冒充SFU服务端分配的producer/consumer。
路由区分两类状态：获准预协商的camera/screen接收槽位，以及由成员camera/screen决定的active显示状态。关闭源不删除槽位，不把当前显示列表作为P2P Answer的接收权限。

成员加入/离开/更新由TalkSessionPort更新权威成员表，再交协调器计算最新路由。协调器维护desired/applied路由版本，每个媒体任务携带提交时的版本；新通知合并到最新状态，旧回执不能解除遮挡。未选中的准备路径可直接更新；已选中路径先向GUI发布无可见源快照，恢复不透明Qt占位，仅接受空场景，收到排空回执后才提交UpdatePeerTracks。已确认的空场景或从未提交画面的状态可直接继续，不能等待不存在的孔洞回执。在途非空场景必须先完成，再由GUI遮挡并提交空场景。遮挡等待和媒体任务均有超时，失败交统一关闭处理。

媒体线程更新仅允许改变初次协商路由的active字段；MID、UID、producer、consumer、source和数量均不能改变。SDK复用缓存的已成功应用远端SDP检查发送方向和H.264支持，不重复SetRemoteDescription，不把成员通知当作新的SDP权限。移除旧sink、排空拥有的Wayland场景后，重置当前显示源/帧统计/逻辑场景版本；宿主内部渲染版本继续单调递增。刷新后的快照先替换端口缓存，才允许GUI提交新场景；新场景得到呈现确认前保持不透明。

Windows当前P2P源码会预建camera/screen的sendrecv轨道，后续源开关可沿用这些权限。任意远端初始inactive/recvonly的槽位仍不可显示；改变发送方向需要单独的SDP重新协商，当前不声称支持该流程。同UID双源同时显示的完整能力仍属R5。
本阶段不得把单源静态共享测试算成完整双源/源切换通过。

## 检查

独立协调器测试覆盖两角色、早到通知、错误对端/旧session、候选先后、队列背压、回执隔离、断连/超时和关闭。
真实回环WS测试验证端口装配、只有strict内部路径声明P2P、单人等待、拒绝SFU冲突、公开门禁仍关闭、原SFU回归。

## 当前证据与内部入口

见[验证记录](../verification/p2p-room-coordination.md)。内部Engine允许在strict偏好并注入有效profile/接收工厂时演练新流程；公开入口按构建能力开放，未扩大为真实媒体或生产验收通过。
追加MediaModeConflict/RTC_CLIENT_ERROR_MEDIA_MODE_CONFLICT=16表示严格模式冲突，不重排旧错误或结构，不新增C函数。
