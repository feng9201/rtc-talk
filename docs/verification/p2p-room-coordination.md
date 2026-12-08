# P2P房间信令协调验证

日期：2026-11-12。设计：[ADR018](../adr/018-p2p-room-coordination.md)。R2进行中，不是完整P2P用户验收。

## 本轮实现

- 新增私有Engine组件P2pCoordinator，装配P2pSession和ReceiveWorker；TalkSessionPort只承担RPC/成员状态/生命周期适配。
- 内部strict P2P流程接入room.join、room.mediaMode(P2P)、p2p.offer/answer/candidate/state/close。
- 入房响应前的通知有界缓存，分配后校验session/peer/role；候选在远端描述成功后提交。
- 每次最多一项P2P owner任务；候选事件分批转发、50ms信箱轮询、容量背压保留输入。
- 同时核对generation、ticket、job、kind、path；真实active_path成功回执后才发布connected并释放初始空SFU路径。
- 单人strict流程可以等待第二人，实际模式Unknown，不接收SFU媒体；服务端要求SFU时返回冲突，统一关闭。
- 追加错误常量RTC_CLIENT_ERROR_MEDIA_MODE_CONFLICT=16，旧错误编号/结构/20个C导出不变。

公开C API仍拒绝P2P配置，GUI选项仍禁用，自动模式继续SFU能力声明；内部Engine只在显式strict P2P且提供接收profile和工厂注入时进入新流程。
这使新代码可以完整回环验证，而不提前把未完成实流验收的能力发布给现有GUI。

## 软件最终结果

构建日志：/tmp/rtc-p2p-room-host-final-build.log。

ctest --test-dir build/host-net -R '^(p2p_coordinator|session_engine|client_api|client_api_exports)$' --output-on-failure

4/4通过，20.66秒。其中：
- p2p_coordinator：真实有界媒体owner任务，主/被叫、入房前candidate/offer、错误代回执和重复回执、背压、SDK错误注入、事件溢出、10秒超时、非法candidate/SDP/对端、自指分配及停止。
- session_engine：新增真实回环WebSocket四条流程——被叫早到通知、主叫、单人等待后收到分配、SFU要求导致严格模式冲突；验证模式快照、单路径选择、初始路径释放、离房/关闭。
- 原有会话WS/WSS、SFU、成员、命令取消和信号退出回归通过。
- client_api和client_api_exports：公开P2P门禁保持，版本化边界不增加导出。

格式/守卫185文件通过；git diff --check通过。

## RK构建

命令：cmake --build build/rk3576-net --target rtc-talk-ui -j 3。
日志：/tmp/rtc-p2p-room-rk-build.log。完整构建成功。

本轮没有部署、没有连接板端、没有启动播放/采集；未改变现有正式部署。板端状态只保留11月11日快照，不能视为当前实时状态。

## 必须保留的限制

本轮的SDK由可控接收后端替身承接；真实WebSocket不等于真实P2P媒体。11月11日真实M146 SDP/ICE证据仍有效，但没有与本轮信令协调器合并为完整Windows实流验证。

初始视频路由目前来自Begin时的成员状态快照。首次协商后再开启共享/摄像头的路由更新尚未实现；尤其RK先入房、Windows随后加入并再开启共享的主叫场景，不能提前宣称画面可用。
开放公开入口前须：
1. 分离视频m-line接收协商与当前可见源，支持预发布槽位后续启用。
2. 在成员camera/screen变化后更新P2P路由；Qt先恢复不透明、空场景回执后再更新SDK sink，不重用旧路由/帧版本。
3. 配套开放C API/GUI能力，验证两种Windows角色的真实单源H.264。
4. 保留麦克风/声音问题及音频诊断暂停，不把旧版本听音结果覆盖到新P2P。
5. R3仍须实现真正的P2P→SFU准备、媒体就绪应答与退役；当前严格拒绝不是自动切换实现。


## 2026-11-12 R2-B 接收槽位分离增量

- RemoteTrack新增默认true的active字段，区分接收槽位和当前可见源。SFU既有路由默认行为不变。
- P2P分配允许视频时总是保留camera/screen两个路由定义，初始成员状态决定active；不允许视频时仍不创建视频路由。
- SDK生成P2P Answer时按合法H.264槽位确定接收意图，不再用当前可见源决定是否关闭槽位；显示选择仍检查active、远端发送方向、codec和现有显示预算。
- 主叫/被叫 × camera开关 × screen开关的8组初始状态通过协调器测试；测试使用可控媒体后端，不代表真实SDK媒体通过。
- RK正式GUI完整构建通过，日志`/tmp/rtc-p2p-slots-rk-build.log`。本轮未部署/播放。
- 尚未完成：成员变化后的路由更新、Qt遮挡/空场景回执与更新串行化。公开P2P入口仍关闭。
- 接收槽位不改变远端SDP的发送权限：远端最初inactive/recvonly时，后续开始发送是否需要重新协商仍须按实际SDP处理，不能用成员状态通知替代SDP协商。


## R2-B动态显示路由实现（2026-11-12）

成员通知已进入协调器；新增内部UpdatePeerTracks任务，经有界ReceiveWorker/MediaContext调用SDK路径，不增加公开C函数。已选中路径必须先收到GUI空场景确认；连续变化合并最新版本，旧回执保持遮挡，超时走统一失败关闭。已确认空场景可直接刷新，避免关闭所有源后再开启时等待不存在的孔洞。远端SDP缓存只用于已协商权限检查，拒绝路由身份变化。

定向4/4通过：receive_worker、media_context、room_video_bridge、p2p_coordinator。包括两种角色及初始开关矩阵、更新前空场景屏障、更新途中再变更、空场景等待超时、错误路径/媒体generation/数量拒绝、实际Qt像素透明度与旧回执隔离。SDK由可控后端替身承接；Qt为主机offscreen。

最终5项定向测试通过：上述4项（0.35秒）及session_engine（22.52秒）。后者在真实本机WebSocket上覆盖新增两角色视频状态流：先提交非空场景、成员关闭两源、必须等空场景回执才更新、重新启用共享可沿已确认空场景恢复路由；含原WS/WSS/SFU及strict冲突回归。媒体后端仍为替身，不能当成Windows视频实流。

最终构建日志：`/tmp/rtc-p2p-routes-final-host-build.log`、`/tmp/rtc-p2p-routes-final-rk-build.log`；RK正式GUI构建成功，185个自有代码文件风格检查及git diff --check通过。本轮未连接板端，未播放、未采集；公开P2P入口保持关闭，不新增Windows实际视频或源启停验收结论。下一步开放入口并做真实Windows双角色视频验证；远端inactive/recvonly转发送的重新协商不在本轮实现内。
