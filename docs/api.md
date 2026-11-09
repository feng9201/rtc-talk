# 客户端 API 与协议契约

状态：产品应用 API 尚待实现；现有协议 codec/RPC 是可复用组件，不是该 API 的实现。
协议参考 [talk.v1](protocol/talk-v1.md)，不携带服务端源码或新增客户端 REST 服务。

## 远端端点

| 端点 | 契约 |
|---|---|
| WSS /talk/v1/ws | Bearer JWT，子协议 talk.v1.json，链/域名验证默认开启 |
| GET /healthz | 现有服务健康检查，不作为客户端登录 |
| GET /dev/token | 只允许实验工具显式调用，不进入生产身份流程 |
| 外部身份服务 | 通过 TokenProvider 注入，实际端点待部署方确认，不编造 login/refresh API |

会话方法 hello/ping/bye/refreshIce；房间 join/leave；音频 media.setMute；媒体
sfu.publish/sfu.restartIce 及服务端 sfu.offer。后续 floor/host/call 按真实协议实现。
收到 forceMute/revoked/kicked 立即安全静音；join 不默认附带修改策略。

## 产品进程内契约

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
最终头文件和契约测试与实现一起交付，本文不是可链接的 SDK。
