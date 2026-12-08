# P2P协商后端与会话隔离验证

日期：2026-11-11。阶段R2进行中，设计见[ADR017](../adr/017-p2p-negotiation.md)。

## 已实现与未开放

- 共享MediaContext内可准备P2P路径，实际复用WebRtcMediaHost。
- SDK Offerer/Answerer、远端Answer、异步ICE候选、候选结束标记、候选对分类及有界事件队列。
- ReceiveWorker新增CreatePeerOffer/ApplyPeerAnswer/AddPeerCandidate/PollPeerEvents；继承generation、队列容量、Close及实际活跃路径回执。
- 应用P2pSession组件验证角色/对端/ticket，缓存提前ICE，计100条总预算，控制初始/断连后10秒期限，防止迟到Connected越过期限。
- SDP<=65536字节、候选<=2000字节，MID/index可按协议省略其一；非法控制字符拒绝。

P2pSession尚未由TalkSessionPort装配，room.join/room.mediaMode/p2p.*尚未连接到后端。
因此caps.p2p=false、caps.p2p_video=false不变，公开C API严格P2P仍返回UNSUPPORTED，正式GUI的P2P选项仍禁用。
不能把内部PreparePath可创建P2P当作房间已支持P2P。

## 主机验证

构建日志：/tmp/rtc-p2p-host-final-build.log。

ctest --test-dir build/host-net -R '^(p2p_session|media_context|receive_worker|client_api|client_api_exports)$' --output-on-failure

5/5通过，0.04秒。覆盖SDP/候选边界、错误角色/对端、旧连接/旧session/旧SDK ticket、重复SDP、提前候选、配额、历史上限、10秒边界、稳定后选路变化、断连超时、信箱并发/溢出、owner任务路由及公开接口兼容。

ctest --test-dir build/host-net -R '^session_engine$' --output-on-failure

1/1通过，15.87秒。既有WS/WSS、会话/成员/媒体、取消及关闭回归通过。
格式/守卫181文件通过，git diff --check通过。

## RK构建

rtc-talk-ui、rtc_p2p_backend_device_test、rtc_receiver_device_test整体构建成功。
日志：/tmp/rtc-p2p-rk-complete-build.log；接收库隔离检查保持仅两个内部导出、不依赖系统OpenSSL。
未重建或修改私有SDK、MPP或系统库。

## 真板运行

目录：/tmp/rtc-p2p-backend.3EDjd1RV；板192.168.20.86。
测试前检查原正式GUI PID24644已不存在，原exit.code=0；本轮未停止在用GUI，也未自动重启已退出的实例。
未改动原/tmp/rtc-context-gui.774LFk7G中的程序、库和配置。

1. ice-control.log：不启用视频接收的SDP配置，连续两轮角色交换。每轮两端ICE connected，path=host，候选/结束标记共10条，退出0。
2. video-sdp.log：H.264视频SDP配置，连续两轮角色交换，每轮两端connected，path=host，候选/结束标记共18条，退出0。
3. final-video-sdp.log：最终方向过滤版本复跑两轮；Offer包含audio/camera/screen的mid0/1/2及H264，双方Connected状态即时核对成功；recvonly/inactive远端视频不被误选，重复Offer/Answer及旧路径拒绝，退出0。
4. sfu-regression.log：通过原有接收工厂准备/退役P2P及备用SFU，再执行SFU混合Offer；audio recvonly、视频拒绝、双声道、recording=0，退出0。
5. 结束时card0 pcm0p和pcm0c均closed，没有残留播放或采集。

这是两条真正M146 PeerConnection之间的SDP/ICE/DTLS连通，使用一个真实ADM和工厂。
两端均未创建本地音视频源，没有发送实际媒体，因此不是双向听音、Windows互通、H.264编码帧传输、MPP输出或帧接管验收。
Wayland视频配置只用于SDP和空场景所有权/释放；没有用测试图案冒充视频流。

## 下一步

在TalkSessionPort接入assignment、p2p.offer/answer/candidate/state，处理入房前提前通知和旧session回执隔离。
根据session+peer+mid构建本地路由，不冒用SFU producer身份；结合成员camera/screen状态处理来源。
先验证真实Windows offerer/answerer和H.264视频，再实现/验收服务端P2P→SFU切换；通过前不开放能力。
声音问题、麦克风和音频日志专项仍暂停；本轮没有归因或处理用户报告的声音现象。
