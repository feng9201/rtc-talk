# 视频首次显示计时与优化（2026-11-17）

## 范围

正式GUI、auto/仅SFU的接收视频。保留现有日志、单设备播放和媒体模式策略；不调整SDK/ICE超时，不修改服务端。Qt允许显示不等于面板物理显示完成。

## 已测基线

阶段日志通过log-cpp异步队列写入client.log，统一steady_clock微秒；event=video.stage，state为source-on/source-off/frame-ready/presented/qt-ready。pc为MID，generation为媒体代际，sequence为该层场景版本（渲染内部版本与前端公共版本不同），operation为显示view；不能直接跨层按sequence相等匹配，应按MID/代际、时间及场景更新顺序分析。每场景/来源只记录首个阶段，不逐帧记录；不记录UID、SDP、凭证或媒体数据。

测试板基线 `/tmp/rtc-startup-trace.y9RKvjz9`，MID2：

| 阶段 | monotonic_us | 与首个frame-ready的间隔 |
|---|---:|---:|
| 解码帧进入渲染 | 603473870086 | 0 |
| Wayland提交确认 | 603473879860 | 9.774ms |
| 尺寸更新后场景的新帧 | 603474777383 | 907.297ms |
| 新场景Wayland确认 | 603474784450 | 914.364ms |
| Qt允许显示 | 603475650560 | 1780.474ms |

因此基线本地从已有解码帧到Qt放开约1.78秒，Wayland首帧确认只约10ms。尺寸依赖一秒GetStats/健康快照，场景确认又依赖下一次一秒快照，存在两次可避免等待。

本次source-on早于frame-ready约84秒，没有远端实际开始发帧时间，不能把该段判为RK启动延迟或归因网络/发送端。source-on表示本地应用订阅/可见性已完成，不表示对方此刻开始编码。

## 优化实现

- NativeVideoSink从已接受的实际MPP帧缓存宽高，用单个64位原子同时保存，避免混合两次尺寸；按MID+producer匹配回接收路由，防止交换槽位后串用尺寸。
- ReceiveWorker新增内部kVideoSnapshot/InspectVideo，只读video_status缓存，不调用SDK GetStats或声卡/ICE查询；沿用有界队列、代际与关闭屏障。公开C ABI不变。
- 正式会话非空场景受理后启动最多3秒的首次显示读取窗口，40ms间隔；当前场景/尺寸/提交全部就绪后关闭窗口。完整健康/统计查询优先并保持一秒间隔，不对稳定播放持续高频GetStats。
- 视频缓存回执只更新video部分，不覆盖音频/ICE健康；模式切换失效期间丢弃旧显示缓存，关闭时取消快速窗口。

## 验证状态

已通过receive_worker（轻量查询不触发完整snapshot、代际拒绝）、video_scene（旧版本/无尺寸/未commit/closed均非ready）、auto_coordinator（含新增选路后close与resume在途close）、room_video_bridge回归；RK正式GUI构建通过。

当前优化尚待同阶段板端计时及实际开关源验证；不得用软件回归代替速度验收。完整核心/长稳矩阵和麦克风仍未完成。


## 优化版部署检查点

定向receive_worker/video_scene/auto_coordinator/room_video_bridge及完整真实WebSocket session_engine回归通过，RK构建和193文件风格检查通过。已部署 `/tmp/rtc-first-frame-fast.4llIw1eo`，维持rk-client14、仅SFU、card0/25%、采集关闭；旧计时基线程序精确SIGTERM退出，日志保留。包 `/tmp/rtc-first-frame-fast.tar.gz`，暂存 `/tmp/rtc-first-frame-fast-9d5rvo4q`。等待新阶段计时及用户实际开关源确认，尚未把构建通过作为性能验收。


## 2026-11-17 16:54 优化后真实样本与用户反馈

测试板 `/tmp/rtc-first-frame-fast.4llIw1eo` PID15561，rk-client14、仅SFU、card0/25%、采集关闭。MID2共享源五次关开，使用同进程monotonic_us：

| 来源启用→frame-ready | frame-ready→Wayland确认 | frame-ready→Qt-ready | 来源启用→Qt-ready |
|---:|---:|---:|---:|
|325.553ms|9.205ms|64.850ms|390.403ms|
|287.094ms|7.005ms|77.464ms|364.558ms|
|306.434ms|6.803ms|67.497ms|373.931ms|
|266.006ms|7.327ms|55.799ms|321.805ms|
|262.708ms|10.228ms|51.014ms|313.722ms|

基线已有解码帧→Qt允许显示1780.474ms，优化后该段51–77ms；本地来源可见性完成→Qt-ready314–390ms。来源启用不是远端点击时刻，Qt-ready也不等于面板物理完成，因此不声称端到端绝对延迟或Windows精确对比。

用户反馈“现在看快了很多”，构成本次仅SFU共享改善的实际观感确认。后续日志RTP/MPP/Wayland持续增长、显示status0、无解码故障。此样本只有一路共享源，不能自动覆盖摄像头、auto/P2P、网络异常和长稳性能矩阵。


## 摄像头动态开关与前段计时（2026-11-17 17:15）

用户确认“显示正常，摄像头反复开能恢复，但摄像头画面出现的速度有时候比windows端慢”。该确认覆盖反复恢复，不扩展为成员退出/重入或性能完全达标。

优化版MID4两次已有样本：本地source-on→frame-ready约861/818ms，frame-ready→Qt-ready约91/44ms；显示无解码故障，另一共享持续收流。新增真实有界队列回归覆盖在途更新期间连续翻转三次状态，最后两次完成回执后最终camera/screen严格等于最后一次操作；无全局暂停、owner仍为SFU，该回归通过。

为细分输入前/解码/显示阶段，新版本添加route-bound（MID与瞬时RTP来源映射）、decode-input/decode-output，按source_id和rtp_timestamp对应；frame-ready记录RTP时间戳。输入/输出只采样IDR且单解码器每秒最多一组，解码线程用固定8槽记录，无诊断动态容器。日志异步，不修改编码/SDK/网络参数或请求服务端变更。source_id只是诊断用瞬时传输来源，不用于身份/权限；不返回到公开C API。解码器不拥有应用generation，输入/输出stage为0，须用对应route-bound映射，不猜MID。

新部署 `/tmp/rtc-camera-stages.d6vBJTDN` PID18905，rk-client14、仅SFU、card0/25%、采集关闭。包 `/tmp/rtc-camera-stages.tar.gz`，暂存 `/tmp/rtc-camera-stages-ormcjk2h`。logging/auto（含快速合并）/render_worker/Qt桥回归PASS，RK构建、style193/diff PASS。新增诊断曾误用M146公开ContentInfo字段，已按本机pc/session_description.h的mid()修正，未改SDK。

对应摄像头关键帧样本：

| 阶段 | monotonic_us | 增量 |
|---|---:|---:|
| 本地来源启用 |605420263146|0|
| 完整IDR进入解码队列 |605421082550|819.404ms|
| MPP产出对应RTP时间戳帧 |605421084890|2.340ms|
| 解码帧到渲染 |605421085162|0.272ms|
| Wayland确认 |605421091866|6.704ms|
| Qt允许显示 |605421151922|60.056ms|

另一初次接收样本input→output12.309ms，常态后续IDR样本约2–5ms。较长间隔在完整IDR进入decoder前，但该测量不能区分发送端、SFU、网络重组或SDK解码前调度，也不等于SDK/硬件故障。已只读对照Windows RemoteTrackRegistry（按协商轨道维持sink）与VideoGrid（不可渲染时清缓存）；没有据此贸然保留所有RK解码器或改预算。摄像头偶发慢继续未解决。

下一实流项为auto双角色/多人转换矩阵。已请求用户一台Windows以auto进入全新rk-auto15并共享，第二台暂不进入；用户准备好前不移动当前测试板会话。

## 2026-11-17 同源几何更新无需等下一视频帧

原RenderWorker用SameView（含rect）判断是否Hide，真实尺寸首次到达后的比例调整会销毁同源surface。WaylandRenderPort又清空frame_generation，导致静态共享必须等待下一帧才重新提交。这是客户端已确认的额外等待机制，不代表所有关键帧等待均由它引起。

修复保留SameSource的surface；几何改变仍调用SetView。WaylandRenderPort保留实际decoder generation，Presenter提交子surface的新viewport和根surface位置，使用新的epoch及有界同步回执确认几何。已附着的buffer继续由compositor持有；无需增加DMA帧缓存或额外MPP池。真正换源、删除、关闭仍Hide并等待release，旧epoch及旧revision回调不能恢复旧画面。

- 主机回归：仅提交一帧后改变矩形、不Hide且不再次Submit即可完成；换producer仍Hide且未有新帧时不ready。GUI透明区域既有回归通过。
- 真板：rtc_wayland_presenter_device_test只导入一帧，修改矩形后等待新确认，submitted仍为1、inflight仍为1；Hide归还该buffer；重建和最终关闭全部归还。退出码0。
- 正式GUI部署至 /tmp/rtc-resize.wPTyzIep，实际摄像头frame-ready 616062483290us、presented 616062492702us、Qt-ready 616062551588us（68.298ms）。该样本不等于P2P→SFU切换复测。
- 仍待处理：切换前段完整IDR等待、3秒快速查询窗口过期后的状态刷新，以及完整切换首帧性能。不开新房间重复同一功能验收；下一次切换需有具体性能修复目标。

## 2026-11-18 晚到首帧的受控刷新

原快速刷新只持续3秒，完整IDR晚到时会退回1秒完整统计周期，额外延迟显示尺寸和commit状态传播。新增控制线程内VideoScenePoll：场景受理后前3秒40ms间隔，之后未ready则100ms间隔，只读InspectVideo缓存；队列拒绝也按同一间隔限频。当前场景全部ready后停止，空场景及CloseMedia重置；Observe通过当前scene revision判断，旧场景回执不能取消新场景的查询。未延长媒体/RPC超时，未修改GetStats、SDK、MPP或服务端。

100ms是查询调度间隔，不是端到端显示保证：控制任务、完整健康查询及显示确认仍可能排队。完整统计保持1秒优先级，不因轻量刷新饥饿。未收到关键帧的等待根因仍未确认，不能把本修改宣称为解决全部切换延迟。

独立时钟测试覆盖超过3秒仍查询、100ms限频、旧scene回执、不完整commit、就绪停止、隐藏及关闭取消。RK正式GUI已构建；当前测试板仍是凭证修复包/tmp/rtc-token-lifetime.xfcUxME6，本刷新修改尚未部署，不复用上一版物理画面验收。

软件验证结果：video_scene_poll、auto_coordinator、video_scene、receive_worker和真实WS session_engine均PASS；RK GUI构建、195文件风格与diff检查通过。尚无本刷新版本的板端首帧时序，不能给出实际提速结论。

## 2026-11-18 本轮首帧性能收尾

用户指定优先完成顺序1（首帧/切换性能）。已将同源几何复用、晚到首帧缓存刷新及解码gate返回值修复一起部署到正式GUI。测试板/tmp/rtc-video-latency.3fS6o5x3，PID11020，rk-client16，Auto（实际SFU三人），card0/25%，采集关闭。包/tmp/rtc-video-latency.tar.gz，暂存/tmp/rtc-video-latency-5w5pqp41；原运行目录保留。

### 修复与证据

- 同源真实尺寸更新保留surface和已附着buffer，几何提交后等待独立Wayland同步，不需要下一帧才重显。该修复已有真实单帧resize/归还测试。
- 场景3秒后仍未ready时，每100ms尝试InspectVideo缓存查询，不退回仅1秒完整统计。场景ready/隐藏/关闭停止，旧revision回执不能取消新场景。video_scene_poll、Auto、receive worker、scene及真实WS会话回归通过。
- 自有MPP VideoDecoder在gate拒绝帧时原来返回OK，M146 VideoReceiveStream2::HandleEncodedFrameOnDecodeQueue会据此清除keyframe_required。现返回WEBRTC_VIDEO_CODEC_NO_OUTPUT，与实际未排队、未输出一致；新增decode-blocked/resumed阶段，不改SDK。真实M146/MPP设备测试：Pause期间返回NO_OUTPUT、无输出/无MPP池，Resume后真实IDR解码正常，Release后帧租约仍有效。退出码0。
- Gate契约错误已确认；其对历史6.7秒切换等待的贡献尚无新切换样本，不认定为全部延迟的根因。

### 实流样本（板端日志原始时间）

source-on是RK提交本地来源启用状态，不是Windows点击；Qt-ready是允许透明显示，不等于物理面板完成。

| 场景 | source-on→Qt-ready(ms) | frame-ready→Qt-ready(ms) |
|---|---:|---:|
| 摄像头09:41:43.763 | 855.523 | 63.801 |
| 摄像头09:41:46.498 | 871.998 | 65.190 |
| 摄像头09:41:50.031 | 938.308 | 64.527 |
| 摄像头09:41:55.348 | 920.877 | 95.780 |
| 摄像头09:42:10.521 | 897.500 | 44.277 |
| 共享09:43:16.654 | 415.355 | 65.570 |
| 共享09:43:19.409 | 460.017 | 78.463 |
| 共享09:43:22.097 | 722.034 | 361.339 |
| 共享09:43:25.777 | 442.540 | 82.860 |
| 共享09:43:29.063 | 455.604 | 93.676 |

共享722ms样本中frame-ready→presented约297ms，presented→Qt-ready约64ms，未把该显示确认等待隐藏或全部归因Qt。摄像头主要等待仍在完整IDR进入解码前，尚不能归因发送端、SFU、网络或SDK某一端。样本数量不足以宣称统计意义上的P95/P99，也没有同步采集Windows日志计算严格端到端差值。

用户确认共享恢复“速度差不多了，差也是毫秒级别”。据此记录正式GUI共享恢复体验通过。随后用户明确“跳过这个测试”，取消新房间rk-perf18的Auto切换性能复测；未移动RK到新房间，未要求再次配合。历史P2P→SFU功能通过仍保留，新版切换首帧耗时未复测，不标无缝切换或全性能矩阵通过。

本轮开发/已授权SFU采样完成，Auto性能验证按用户要求跳过；生产长稳、音频专项及其余里程碑均不在本轮完成范围。未修改服务端或SDK。
