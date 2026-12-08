# ADR014：H.264 → MPP → 底层 Wayland，Qt 局部透明

日期：2026-11-10，更新2026-11-11。状态：真实房间1080p共享已贯通并经用户确认，
正式成员区已确认；共享主画面/缩略条与左上角紧凑姓名按最新要求调整。720p仍待有效源验收。
以下早期增量中“尚未接通”的描述为历史记录，以本段及最新验证记录为准。

## 已确认输入与参考

用户明确采用 H.264 接收与 Rockchip MPP 解码；RK 不采集或发送视频。读取用户 sbdc 的 src/codec/rkmpp_codec、render、wayland（包括 wayland/README.md、render/wayland_render.md、codec/wiki.md），未使用 muxDecoder。

当前 M146 参数 rtc_use_h264=false 表示未启用内置 OpenH264/FFmpeg 路径，不等于缺失 H.264 RTP。实际 libwebrtc.a 中已检查到 RtpPacketizerH264 和 VideoRtpDepacketizerH264::Parse。现有应用只注册 VP8 且主动拒绝视频；不得据参数臆断需要重编 SDK。

## 接入顺序与边界

1. WebRTC 负责 RTP 序号、丢包/重传、H.264 STAP/FU 解包及编码帧重组。
2. 自定义 VideoDecoderFactory 注册受限的 H.264 格式；接收到完整访问单元后经 InspectH264AccessUnit 做 Annex-B 边界检查，再投给 MPP。检查器不自行处理 RTP，不承诺完整 SPS/切片语义验证，不把 AVCC/FU-A 原始载荷直接送 MPP。
3. MppH264Decoder 在媒体所属线程非阻塞投包/取帧。当前强制 NV12、拒绝带偏移/FBC/未支持格式，记录可见尺寸、真实 stride、行分配高度与 allocation_bytes；所有布局经过既有 DecodedFrame 校验。
4. MppFrame 在媒体线程归还；用于显示的 MppBuffer 额外持有引用，连同 Pool 和 VideoBudget 预留一起由外部帧租约保留。解码上下文结束不释放在途显示帧的存储。只在媒体/显示线程消费和归还帧，不把 SDK 缓冲区所有权塞进 Qt 控件。
5. 独立 Wayland 视频层置底，Qt 主窗口在上。VideoViewport 不绘制像素视频；只有渲染端确认实际可显示后，才切换 kPresenting，在最终 Qt backing store 中用 CompositionMode_Source 清出 alpha=0 区域。仅设置透明画刷并使用 SourceOver 不会清除父级已画背景。
6. Qt 窗口在首次 show 前请求 alpha；窗口先画不透明外壳，视频控件最后局部清空。顶部、成员侧栏和控制栏继续不透明。未出帧、错误和停止必须恢复占位，不因“已协商”就露出底层。
7. UI 输出全局矩形与祖先裁剪矩形；显示线程换算到底层 Wayland 窗口原点。部分裁剪须正确设置源区域，或暂时隐藏，不得把全帧压缩进裁剪交集而造成错位/串画。

## 生命周期

sbdc 源码的实际路径包括：播放器 closeInternal 停源并等待解码线程；render::clearRenderFrame 停投递线程并清队列；Qt 隐藏时 reset WaylandWidget；Wayland 析构移除 widget 并销毁在途 proxy/释放 frameHolder。该实现并非一个对外暴露的 compositor release 排空 API，不能把清本地队列或销毁 proxy 当成服务器已完成读取的通用证明。

本工程须先关闭新帧入口、恢复 Qt 占位、停止旧解码池继续写入，再撤下显示提交并处理在途租约；正常显示期间直到 wl_buffer.release 才归还 buffer。旧池在途帧与新分辨率池分代管理。当前预算不足时拒绝换池，不跳过计费或清掉仍被引用的旧池。超时/连接丢失与最后资源释放需独立状态，不报告假清理成功。

## 当前限制

- MPP 适配器当前独立编译为 rtc_mpp_h264（RTC_WITH_MPP_H264=ON）；尚未装入 WebRTC decoder factory，也未改变视频拒绝行为。
- 上限 1920×1080、30 fps 的预算声明、16 个池 buffer、单池最多 64 MiB；尚无实际输入帧率节流、完整自适应分辨率切换或多路准入集成，不能据此声称完整限流已完成。
- 还需 WebRTC 自定义解码器、线程/队列、真实视频 UID/MID 对应、版本化帧租约边界、Wayland 呈现与释放回执及 GUI 首帧/无流/故障状态接线。
- 未宣称端到端零拷贝、音画同步、真实房间视频或合成显示已验收。

## 增量：M146 decoder factory

已实现 rtc_mpp_webrtc 和原生帧安全提取接口，并通过当前 M146 工厂 API 在真板调用 MPP、收到原生视频回调。输入仍为合成访问单元；工厂尚未选入正式 PeerConnection。详见 [设备记录](../verification/mpp-webrtc-factory.md)。后续在拥有真实呈现/释放通路后再开放视频 transceiver，保留已验收音频路径。

## 增量：底层呈现器

新增 WaylandPresenter，已通过真实板端 NV12 导入、commit sync 和 wl_buffer.release。又以当前 M146 工厂输出串过同一呈现器；这些均是合成数据组件集成验证，真实网络与 Qt 显示尚未接通。逐视图 epoch/generation/geometry 回执用于后续开启透明区域，不能以全局帧数替代具体 tile 的 ready。平台能力与限制见 [呈现层记录](../verification/wayland-video-layer.md)。

## 增量：SFU 轨道身份边界

真实服务端 `room-media.ts` 的 `RecvOffer` 提供完整 consumers 快照及 closed MID，
MID 会复用。Engine 在接收 offer 时校验并构造 SDK 无关的 RemoteTrack：MID、
consumer/producer ID、UID、音视频类型和 mic/camera/screen 来源。最多 64 条，
标识最多 256 字节；拒绝重复身份、控制字符、类型/来源不匹配及 active/closed 冲突。
解析失败不把部分映射送入媒体线程。允许旧音频 offer 缺省元数据，结果为空；
后续视频接收必须有明确映射，禁止根据成员列表顺序猜测来源。

映射随同一个有界 Answer job 传递，保留 generation、取消和真正析构屏障。
AudioReceiver 新增 AnswerWithTracks 内部扩展点，现有音频适配继续使用 Answer。
这一步只接通身份契约；正式 SDK 接收器尚未启用视频，不能把此改动当作视频接收完成。
下一步是 SDK 视频 sink、渲染线程及 GUI 几何/逐视图回执的端到端接线。

## 增量：原生帧出口与显示 owner

新增 RenderWorker/RenderPort 和 Wayland 生产适配。显示线程负责创建、轮询、
关闭和析构 WaylandPresenter；解码回调只投递 retained MPP frame，不能操作 surface。
最多四个视图，每视图一个 latest-frame 邮箱，覆盖旧帧立即归还其租约；合成器持有
帧继续由呈现器的独立上限约束。场景更换清空邮箱和 ready，revision 单调增长，
帧必须匹配固定的 revision/MID/producer/UID/id。旧 sink 不得重新标注新 revision。

NativeVideoSink 仅接受本工程工厂的原生帧及零旋转，不走 ToI420/CPU 缩放；
通过 weak renderer 生命周期和有界投递返回计数。注册者仍必须在销毁 sink 前
调用 SDK RemoveSink 完成回调屏障。正式 PeerConnection 尚未注册这个 sink。

会话 generation 与解码池 generation 是两个域：Wayland 适配先存场景几何，
首帧到达后用真实解码池 generation 配置 surface，不要求两个 generation 相等。
对外 ready 必须匹配当前场景 revision；合成器处理 commit 回执不等于物理显示验收。

调用方必须先恢复 Qt 占位，再变更场景/请求关闭；先停止 sink 和解码器生产，
再关闭显示宿主。Close 为保留控制通道，即使邮箱满仍接受；closed 仅在实际 port
析构返回后发布。排空超时作为失败保留，不改写成成功。本轮这些调用顺序在
独立组件链中验证，正式会话/GUI 的对应编排仍须接入。

## 增量：正式 GUI 场景控制边界

已接通正式页面→应用→C ABI→Engine→媒体 worker 的场景控制及反向快照，
新增的 C ABI 保持既有结构布局不变。场景邮箱有界，队列受理、媒体应用和呈现
回执分开；GUI 只为当前 producer 和场景版本的提交回执清 alpha。变更和正常
退出先恢复占位。新媒体代际重置旧场景请求，不让旧 revision 阻塞重入房。

这一步接到 AudioReceiver 扩展点；实际 M146 后端未实现视频控制，仍明确 disabled。
下一步必须完成实际工厂选择、consumer→transceiver 的 sink 注册/移除以及源切换
时的 GUI 占位确认和旧池帧释放顺序，避免旧显示租约阻碍新解码池准入。未完成这些
编排前不能仅因为接口已接线就放开真实视频。证据见 ../verification/gui-video-control.md。


## 真房间与正式共享布局（2026-11-11）

实际 factory、MID/producer/UID 对应、NativeVideoSink、媒体 owner、显示 owner 和
GUI 场景/回执已接通。多路解码保持最大两路活动，单池80 MiB、全局192 MiB与三个池
上限；显示线程在单个导入在途时轮转提交，避免固定顺序使第二路饥饿。

共享时改为大主画面和下方横向缩略条，本机缩略图排后。只重排控件，不重建有效
viewport；布局变更先恢复占位，重新提交几何并确认后清alpha。源尺寸用于保持宽高比。
姓名仅在左上角紧凑覆盖，长名称省略并保留tooltip，取消底部姓名和UID整条。
成员音量/状态只更新卡片，成员增删才调整成员集合；不能让2Hz音量事件重建视频窗口。
