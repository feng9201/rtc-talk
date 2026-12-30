> 2026-11-17 最新产品要求：RK只提供auto和仅SFU。自动模式内部P2P能力和实际P2P状态保留；下方旧的严格P2P实施记录不再代表可选产品功能。ABI枚举值2保留为历史保留值，不重新编号。

最新接口状态以文末2026-11-17增量为准；此前日期段中的20导出/auto仅SFU为历史状态。

# 客户端 API 与协议契约

状态：已实现会话控制 C ABI v1、共享库和原生应用入口；完整媒体/成员事件 API 尚待实现。
R1 已新增内部强类型会话契约与 SessionController（`include/rtc_client/application/`），不暴露 JSON/SDK；它是控制内核，不是公开 C ABI 或完整 Engine。关闭事务复用 ID 时 Submission.reused 为 true，不产生第二份终态。
当前另有 C++ SessionEngine 门面：Create 注入端点配置和 TokenProvider，Submit 返回受理 shared_future，TakeResults 读取操作终态，snapshot 读取快照，SafetyMute 立即关闭安全 gate。受理成功不等于操作完成；未消费结果继续占用容量，重复 Shutdown 共享受理结果。析构应在非控制线程执行。
TokenProvider 仅返回配置端点对应的缓存凭证，不进行阻塞 I/O；正式身份获取和自动刷新尚待集成。配置接收后端时声明 Opus 接收能力，不创建音视频发送轨。
非秘密配置已提供 DecodeSettings/LoadSettings/SaveSettings；凭证已有 TokenCache 的 Replace/Clear/有效期接口。配置持久化与凭证分离，不持久化 token；原生入口和统一退出已装配，当前显式开发认证按用户指定接 /dev/token，正式身份/刷新尚待实现。详见[配置说明](settings.md)和[应用说明](application.md)。
协议参考 [talk.v1](protocol/talk-v1.md)，不携带服务端源码或新增客户端 REST 服务。

## 远端端点

| 端点 | 契约 |
|---|---|
| WSS /talk/v1/ws | Bearer JWT，子协议 talk.v1.json，链/域名验证默认开启 |
| GET /healthz | 现有服务健康检查，不作为客户端登录 |
| GET /dev/token | 用户指定的开发认证；原生入口须显式 --development-auth，HTTP 另需 --allow-insecure-development；不等同正式身份流程 |
| 外部身份服务 | 通过 TokenProvider 注入，实际端点待部署方确认，不编造 login/refresh API |

会话方法 hello/ping/bye/refreshIce；房间 join/leave；音频 media.setMute；媒体
sfu.publish/sfu.restartIce 及服务端 sfu.offer。后续 floor/host/call 按真实协议实现。
收到 forceMute/revoked/kicked 立即安全静音；join 不默认附带修改策略。

## 产品进程内契约

### 已实现的 C ABI v1

头文件 include/rtc_client/client_api.h，目标 rtc_client_api，Linux 共享库 librtc_client_api.so.1；仅导出二十个 rtc_client_v1_* 函数，符号版本 RTC_CLIENT_1。接口使用固定宽度整数和不透明句柄，按目标架构编译，不是跨架构的序列化格式。

| 函数 | 实际行为 |
|---|---|
| abi_version | 返回 1 |
| create | 接收严格非秘密配置 JSON，装配缓存和 Engine；输出句柄必须初始为 NULL |
| create_development | 显式开发创建；allow_plaintext 仅接受 0/1，1 才允许 WS；不禁用 WSS 证书验证，不改变普通 create 或结构布局 |
| replace_token / clear_token | 注入有效期 TTL（1–86400000 ms）或清除缓存；不执行正式登录和远端撤销 |
| submit | Connect/Join/Leave/Disconnect/Shutdown；返回 request_id，只代表进入 API 队列 |
| poll_submission | PENDING 或受理结果；operation_id=0 是拒绝，不产生终态；普通 receipt 读取一次后失效 |
| poll_result | EMPTY 或消费一个终态；error 与 cleanup_error 分别保留 |
| snapshot | 复制会话状态、版本/代际、确认房间、活动操作和错误，无指向库内存的指针 |
| audio_snapshot | 复制接收 enabled、实际 resources_closed、代际、应答数、错误、轨数、SDK 声道与连接/播放/录音状态；缓存状态不代表用户听音结果 |
| audio_statistics | 独立新增结构，复制当前代际/sample_id、音频入站条目数、有效位、包/字节/有符号丢包数、最大抖动秒数；不改原有 ABI 结构 |
| set_output_gain | finite double 0–1，只在已入房且接收后端可用时执行；返回 API request_id，再消费现有受理/终态（command=5），OK 不代表已经生效 |
| safety_mute | 立即关闭安全 gate，不声称尚未接入的媒体已验收 |
| destroy | 兜底 Shutdown 并加入线程，置空句柄；应先消费并检查退出终态 |

输入/输出结构均初始化 struct_size 和 abi_version，接受更大结构但仅读写 v1 前缀；未知版本/过小结构返回 ABI_MISMATCH。reserved 必须为零。字符串显式给字节数、调用时复制、拒绝嵌入 NUL；Join room/display 各最多 64 字节。非 Join 命令不允许携带房间字段；Connect 固定使用配置端点。

同步 API 状态和操作错误是两套枚举：API OK 不等于操作完成。普通受理缓存最多 command_capacity；重复 Shutdown 共享独立保留 request_id，其 receipt 可重复读取。Disconnect 可能复用既有关闭事务，reused=1 时引用原操作，不产生第二份终态。

结果缓存最多 result_capacity+1，仅耗尽时搬运下一批；缓存未消费完时普通 submit 返回 CAPACITY，Shutdown 不受影响。须持续消费受理和终态结果。poll_submission/poll_result 是消费接口，不要把它们当作可随意重复调用的状态谓词。

各函数可并发调用，Destroy 必须与其他调用互斥。所有传入地址须指向有效调用者内存，API 不能验证任意悬空指针。没有用户回调，不在实时音频线程调用。分配和依赖异常返回固定 INTERNAL，不输出秘密诊断。设计见 [ADR005](adr/005-client-c-api.md)。

### 运行时数字增益

运行时数字增益是新增专用函数，不扩大 rtc_client_command_v1：不要把 kind=5 直接交给旧 submit 结构。它复用原有 receipt/result 容量、取消、代际及 Shutdown 保留槽。非法数值立即拒绝并令 request_id=0；状态拒绝通过 poll_submission 返回 operation_id=0；已受理操作通过 poll_result 返回一次终态。SDK owner/signaling 线程处理成功后才完成操作，运行中不会重新入房、打开采集或写硬件混音器。后续 OnTrack 使用最新已执行增益，新入房重新取配置，默认不持久化调音结果。

### 接收诊断统计

audio_statistics 是单独的新增查询，不扩展 audio_snapshot 原有结构。输出初始化 struct_size/abi_version，支持更大结构的前缀写入；不返回 SDK 对象、SSRC、地址、SDP 或凭证。只读取 Engine 缓存，不在调用线程发起 GetStats。

| 字段 | 语义 |
|---|---|
| generation / sample_id | 当前媒体代际及该后端成功统计报告序号；sample_id=0 表示暂无成功报告，重复读取同一序号不算新采样 |
| streams | 本次报告中被识别为 audio 的入站 RTP 条目数，不是全部成员数 |
| available | 位 1=packets、2=bytes、4=lost、8=max_jitter_seconds；位清除时存储值为 0，应显示“不可用” |
| packets / bytes | 当前报告各音频入站条目的求和；条目消失或 SSRC 更换可使合计下降，不承诺会话累计单调递增 |
| lost | 有符号丢包报告求和，允许负数；不直接推导为百分比 |
| max_jitter_seconds | 多条音频入站流的最大 jitter，单位秒；不代表扬声器卡顿时长 |

每项指标须在所有音频条目中均存在且可安全求和才标有效；非法/负值抖动、溢出、无音频条目或超出 256 条聚合上限时不伪造有效值。丢包允许负值。SDK 查询在媒体线程执行，回调只交付不可变报告，等待最多 750ms；超时进入已有健康检查策略。底层代理/OS 调用不可中断的限制仍存在，控制侧总期限和实际释放标记仍有效。

关闭时清除统计，下一代从新 sample_id 开始。统计值不证明用户听到声音，也不能独立判定硬件正常。实际设备错误继续读取 audio_snapshot.error。

### 前端宿主与窗口边界

FrontendSession 是非稳定 C++ 应用接口，负责 GUI 所需的单后台线程、配置读取、显式开发认证及 SessionRuntime 生命周期。StartRequest 仅含配置路径、UID/房间/显示名、显式开发策略和可选入房前数字音量，不含 token。Start 仅表示有界受理，重复启动拒绝；Stop/Close 有保留路径，不等待普通提交队列。

snapshot 返回当前前端 generation、身份/会话阶段、启动错误、会话/音频/诊断快照及已选输出身份/配置音量；凭证从不进入快照。Runtime 析构返回才报告 Finished；closed 表示运行时已释放、宿主线程正在结束。Qt 读取快照并等待关闭，不在 GUI 线程调用阻塞认证或媒体 SDK。销毁 FrontendSession 是互斥的生命周期操作，创建时注入的 DevelopmentIdentity 必须活得更久且不能并发 Fetch。

当前仅支持用户指定的开发身份适配。GUI 的实际复选框或显式启动参数启用 /dev/token；HTTP/WS 仍需独立明文授权。普通界面不自动连接；自动勾选/点击只在独立实验示例。FrontendSession::SetOutputGain 有界受理一个请求，快照的 gain_pending/gain_error/applied_gain 反映处理结果，界面仅成功后更新已应用值。成员/权限与完整恢复尚未纳入此接口，不暗示已实现。

### 后续扩展契约（尚未实现）

公开版本化 C 边界：create/version/submit/safety_mute/snapshot/destroy；接口实现必须有 ABI、
struct_size、异常和内存所有权检查。UI 与 CLI 不直接提交远端 JSON。

内部强类型命令包括 Connect、Disconnect、JoinRoom、LeaveRoom、SetMuted、SetGain、
SelectAudioProfile、RequestFloor、SelectVideoStream。各自参数可校验，不能万能透传。
提交返回 Rejected(Error) 或 Accepted(OperationId)；每个 accepted 操作恰好一个终态，
包括超时、取消、断网和关闭。配置/TLS/授权/设备/codec/渲染错误分别编码，可附 remote_code。

事件包括 SessionStateChanged、RoomSnapshot、PeerChanged、AudioStateChanged、
VideoStreamStateChanged、OperationCompleted、HealthChanged；携带 generation/sequence。
快照含连接、房间/成员/策略、设备与验证、用户意图/服务器许可/实际静音、媒体健康状态。
Token、SDP、ICE 密钥和原始 SDK 指针不能进入公共状态或日志。

线程契约：入口做校验后投递控制执行器；事件禁止在实时音频线程发；回调内不阻塞/销毁句柄。
destroy 返回后没有事件；所有 accepted 命令已完成或取消。帧用独立 release lease，不经 JSON。
上述扩展不是当前会话 ABI 的既有能力；媒体、UI 与完整产品包尚未交付。现有 v1 头文件、共享库及契约测试已实现，不以空接口提前暴露媒体命令。


### 播放设备枚举

`rtc_client_v1_list_output_devices(rtc_client_output_devices_v1*)` 不依赖会话句柄，仅在配置后台线程、未运行会话时调用。结构须初始化 struct_size 和 abi_version；最多 256 条，每条 identity/name 各最多 256 字节且 NUL 结尾。返回 count 和 unavailable_entries。输出自包含，无跨库所有权。容量或后端错误不返回截断列表，失败时不改变输出。无接收后端的构建返回新增的 RTC_CLIENT_UNSUPPORTED=9，旧状态数值不变。

该接口只初始化 ADM 并枚举播放名称/标识，不调用 InitRecording、StartRecording 或开始播放。原始结果可能含 default、空标识或重复标识；正式 GUI 排除 default、空标识、不保持 UTF-8 精确往返的标识以及所有重复标识，不以名称/索引猜测替代。枚举不代表设备已通过实际听音或热插拔验收。


## 视频场景控制（v1 增量）

新增 rtc_client_v1_set_video_scene 与 rtc_client_v1_video_snapshot，旧结构布局不变。
scene 使用固定容量 4 的几何及轨道身份，输入文字复制后才返回。每个 MID/producer/id
必须唯一，身份 1..256 字节且无控制字符，坐标非负，正宽高且边界不超过 16384；
实际 canvas 范围仍由显示适配器检查。generation 必须来自当前 video_snapshot，
revision 在该代际内单调增长。count=0 明确隐藏。

这是最新期望场景邮箱，不创建 OperationId；OK 仅代表接收，不代表呈现成功。
尚未投递的中间版本允许被覆盖；PENDING 表示未接收，应基于当前快照重试；
无后端能力返回 UNSUPPORTED。关闭/离房丢弃未执行场景，不能在关闭后继续投递。
frontend、Engine 各最多一个最新期望，媒体任务沿用 ReceiveWorker 有界队列，
关闭保留通道不受场景更新占满影响。

快照 requested_revision 是媒体任务已接收的版本，completed_revision 是媒体任务
返回的版本，scene_revision 是适配器实际应用版本。scene_error 使用 ReceiveError
数值 0..6，单独报告，不覆盖音频错误。presenter_status：0 正常、1 待完成、2 参数、
3 容量、4 平台不支持、5 连接、6 导入、7 超时、8 已关闭。selected=0 不得推断存在
有效轨道；selected=1 提供权威 MID/producer/UID 及 source（1 camera、2 screen）。
当前 GUI 桥接一个选中轨道；四路邮箱上限不等于已完成四路视频准入。

GUI 先恢复不透明占位再提交场景、离房或关闭；仅在当前成员/producer、场景版本、
完成版本、无错误和视图 commit 回执全部匹配后开启透明。commit 只表示合成器处理
了提交，不能作为实际屏幕可见证据。

2026-11-11：RK 构建在 RTC_WITH_MPP_H264 和 RTC_WITH_WAYLAND_VIDEO 开启、且
配置 video_receive 时已使用 MPP H.264 工厂及真实 track sink。未启用视频的构建或
会话仍明确返回 UNSUPPORTED。1080p 共享已经用户真板确认；720p 摄像头尚未验收。


## 成员详情与视频配置增量（2026-11-11）

新增 member_details（rtc_client_v1_member_details），旧 members 结构和函数不变。
详情一次复制身份、主持人/成员、麦克风静音、发言、摄像头、共享和音量状态。
known/flags 位分别对应 MUTED=1、SPEAKING=2、CAMERA=4、SCREEN=8、HOST=16、LEVEL=32；
未知字段不当作 false/0。音量来自显式 room.subscribeLevels 和 room.audioLevels，
2 秒无更新后失效，不让旧音量持续显示发言。talk_mode 为 0未知/1free/2ptt/3moderated；
floor_known/has_floor 为只读发言权事实，不新增权限操作或启用采集。

video_receive 配置为 {"width":1920,"height":1080,"socket":"/run/wayland-0"}；
这是显示 canvas 而非码流尺寸。当前接受最多两名成员的 H.264，优先屏幕共享；
每成员一个可见源，屏幕优先于该成员摄像头。输入上限仍为1920×1080。
显示/解码池按实际 MPP allocation_bytes 收费：单池上限80 MiB，总192 MiB，
最多三个池（两路活动加一个退役池）；不能以可见像素估算实际分配。
video_snapshot 的 routes 提供两条权威身份及最后确认的源尺寸；尺寸用于等比显示。
收包、完整帧、解码入口、MPP 输出、sink 投递、Wayland 提交分别提供诊断，
statistics_available/inbound_available=0 表示不可用，不是零测量。

## 媒体偏好配置增量（2026-11-11）

创建参数的settings_json对外支持`media_mode: "auto" | "sfu"`，不修改现有C ABI结构。旧配置中的`"p2p"`在读取时按auto迁移，保存时输出auto；未知值仍返回`RTC_CLIENT_CONFIGURATION`。强制P2P不再作为产品配置入口。

仅SFU入房携带房间创建策略且验证实际响应；服务端返回缺失/非法/当前不支持模式时入房操作为`RTC_CLIENT_ERROR_PROTOCOL`，不会进入Joined。
新增`rtc_client_v1_media_mode(client, output)`及独立`rtc_client_media_mode_v1`结构：
- 标准struct_size/abi_version校验；空指针INVALID_ARGUMENT，版本/大小不匹配ABI_MISMATCH，失败不改输出。
- revision/generation来自同一控制线程发布快照，preference为AUTO/SFU；actual为UNKNOWN/SFU/P2P。
- 只有已验证入房响应且会话Joined时actual有效；其他阶段UNKNOWN。不是RTP、解码、播放就绪证明。
- sfu_supported=1；p2p_supported由同一构建能力函数决定：带WebRTC接收后端为1，其余为0。创建后首次读取即有效，不依赖异步状态发布；能力不表示媒体已就绪或生产验收通过。

现有C结构、命令编号保持不变，导出新增一个版本化函数。尚无在线模式切换命令；待共享宿主及Coordinator实现后扩展。

内部ReceiveWorker新增准备/指定路径协商/接管/释放任务及active_path回执，不新增公开C命令，公开导出仍为20个。
这些内部任务不是服务端room.mediaMode的完成证明；公开在线切换命令待模式协调器实现后开放。

R2内部任务补充：CreatePeerOffer、ApplyPeerAnswer、AddPeerCandidate、PollPeerEvents；SDP和ICE采用独立有界值类型，不跨边界传SDK对象。
这些是内部后端/控制线程接口，不新增公开C导出。房间协议已装配，带接收后端的构建可通过既有配置入口启用严格P2P；Windows实流仍未验收，参见[ADR018](adr/018-p2p-room-coordination.md)。

## 2026-11-12：严格模式冲突与内部协调

追加`RTC_CLIENT_ERROR_MEDIA_MODE_CONFLICT=16`，保留原有0–15编号、结构及20个导出。
用于严格P2P流程收到SFU要求的明确终态；不降级到SFU。公开入口按构建能力开放，单人在房间可等待对端，此时实际模式Unknown。
详见[ADR018](adr/018-p2p-room-coordination.md)，不得用内部Engine测试路径绕过正式GUI的能力状态向用户宣传P2P已验收。


2026-11-12公开入口增量：auto仍只声明SFU，不因p2p_supported=1自动选择P2P；仅P2P才声明P2P能力。在线P2P→SFU切换尚未实现。C结构、命令和20个导出保持不变。前端在认证前拒绝无能力或缺少播放profile的P2P配置。


## 2026-11-17：auto事务及阶段快照

带WebRTC接收后端且配置audio_receive的auto会声明P2P能力，接受初始SFU和P2P分配；后续服务端room.mediaMode驱动切换，第三人或P2P失败走SFU准备/回退。无接收后端的主机构建继续只声明SFU。严格sfu/p2p合同不因此被隐式改写。

新增rtc_client_v1_media_transition及独立rtc_client_media_transition_v1：struct_size/abi_version、事务revision、generation、target(原MODE枚举)、phase、error(原错误枚举)、automatic_supported。旧C结构/命令/20函数兼容，导出合计21个。空指针INVALID_ARGUMENT，布局不匹配ABI_MISMATCH；失败不改调用方输出。

phase：0稳定，1等待Qt遮挡/空场景，2暂停解码，3保留的准备值（当前保留SFU连接，不新建替代SFU），4协商/等offer，5指定目标状态检查，6选路，7退役旧P2P，8恢复活动解码，9失败回滚。事务revision隔离旧回执；实际模式仍由media_mode快照提供，切换目标不冒充当前播放路径。空接收器协议可用不代表RTP/MPP/实际听看通过。

只使用现有sfu.restartIce {pc:"recv"}刷新保留的SFU订阅；不存在对sfu.resetRecv的调用。服务端需求另列文档，不作为现有协议描述。

## 前端会话恢复契约（2026-11-18）

新增可选 C ABI `rtc_client_v1_create_recoverable(options, allow_plaintext, output)`，明文开关与原开发构造入口一致。原构造函数默认关闭会话续接，不改变既有结构体。可恢复句柄仅供同一身份和目标房间使用。网络或超时失败且传输已关闭、清理无错误时，更新凭证后在原句柄上依次提交 CONNECT 和 JOIN。JOIN 在匹配原房间时消费服务端快照，不重复发送 room.join。放弃恢复时关闭并销毁句柄。

`session.hello` 可携带 `resume.session_id`。收到 `resumed=true` 时核对会话 ID、UID 和 `room.room.room_id`（从响应 data 起算）。已确认入房后快照缺房或错房返回 FORBIDDEN。首次入房未确认且缺房时继续请求。服务端返回 `resumed=false` 则按新会话重新入房。关闭码 4001 和 4003 分别返回 UNAUTHORIZED 和 FORBIDDEN，两者均停止自动重连。稳定 SFU 接收路径通过 `sfu.restartIce` 请求重启，参数为 `{"pc":"recv"}`。RPC 成功不代表媒体已恢复。

`rtc_client_v1_recovery_remaining_ms(client, &remaining)` 查询当前续接剩余毫秒数，输出为 int64_t。-1 表示无活动时限，0 表示已耗尽。查询不会延长时限。自动重试由 FrontendSession 调度，直接使用 C API 的调用方自行执行停止和销毁。

采集快照 error 独立于接收错误。0 正常，1 参数无效，2 设备或回调不可用，3 格式不匹配，4 转换失败。关闭后错误保留，运行状态和计数可用性清除。发言权 has_floor 表示有效授权，不等同于实际发送状态。

内部C++ FrontendSession新增RetryNow()，只在kRecovering受理，不增加重试预算；Stop()/Close()取消等待，禁止新待发尝试。StartRequest.automatic_recovery默认true，可供受控调用者关闭；GUI默认启用。

FrontendSnapshot追加recovery_attempt、retry_in_ms、recovery_error、recovery_exhausted、credential_required及kRecovering阶段；枚举既有值保持不变。非running状态不能用历史成员/视频快照表示在线。SetVideoScene(scene, expected_frontend_generation)与SetOutputGain(gain, expected_frontend_generation)拒绝跨恢复代际的旧UI命令；媒体generation独立，不混用这两个计数域。新连接后仍从服务端获得权威成员和实际媒体模式，不推测P2P/SFU。

## 同成员双视频源

C ABI不变；video routes的uid可以相同，source、MID及producer_id区分camera/screen。成员计数不按route_count增加；UI的view.id稳定于逻辑来源，不从route数组下标推断。控制/媒体适配层仍核验MID、producer_id、UID与当前权威元数据一致。新增video.selection诊断只记录count及same-member/distinct-members拓扑，不记录UID。新接收sink的一次关键帧请求使用现有SDK/RTCP机制，不新增服务端端点。

## 2026-12-09：本地采集快照（新增，不修改原结构）

`rtc_client_v1_capture_snapshot(client, rtc_client_capture_snapshot_v1*)`只读Engine缓存，无设备IO。初始化struct_size和abi_version，支持更大尾部；旧接口不变。generation对应媒体代际，configured/recording/resources_closed为实际资源状态；硬件格式为已核对的48kHz/2ch/32bit，归一化为48kHz/1ch/16bit。blocks/samples/nonzero_samples/peak为本地PCM指标，只有counters_available非0才有效，不是RTP或听音证据。error为0正常、1参数、2设备、3格式、4转换。当前transmit_enabled始终0：未创建sender，不通过此API开麦。

## 本人状态恢复（S14）

入房应答和恢复快照可携带与 peers 同结构的 self。RK 校验本人 UID 和 audio.muted。服务端静音时关闭本地采集门控，未静音也不能替代本地开麦授权。兼容未提供 self 的旧服务端，保留默认闭麦。主机成员测试与服务端回环分别通过，尚未双端实机验证。
