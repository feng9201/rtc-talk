# RK 客户端架构基线 v2

状态：重建后的设计约束。实际落地以 [状态](status.md) 为准，不能把下述目标类当成已有实现。

## 边界和分层

参考 Windows 客户端的领域/应用/Engine/API/媒体/UI 分离，保留 RK 自身平台边界：

```text
Qt UI / thin CLI
       ↓ client gateway（命令提交、事件解码、快照）
版本化 Client API（不暴露 SDK、Qt、C++ 分配所有权）
       ↓
Engine 控制执行器
  CommandRouter ─ Operations ─ EventSink/SnapshotStore
  SessionController ─ RoomController ─ AudioController
       ↓ ports
  Signaling/RPC adapter    Media adapter    Settings/Credential provider
                            ↓ 独立媒体 DSO
                    libwebrtc / ADM / APM
                    MPP decoder / Wayland sink
```

Domain 无 JSON/Qt/网络/SDK 依赖；Application 编排强类型业务命令；Engine 管执行、时序、
代际、命令终态和快照。协议 JSON 只在网络 adapter，公共边界 JSON 由 gateway 解析。
CLI 只负责参数/命令输入、事件展示、启动和退出请求，不能复制会话编排。UI 不调用 SDK。

## 生命周期和并发

- 单一控制执行器串行修改会话/房间；跨线程消息有 generation、operation_id、deadline。
- 公开操作先校验/准入，接受后恰好一次终态；拒绝不产生假 operation；关闭取消仍有结果。
- hello/join/publish/subscribe 串行约束由 controller 持有，不靠深层匿名回调互相维系。
- WebRTC network/worker/signaling、解码及 Wayland 各有归属；SDK 调用不阻塞 UI/控制线程。
- SDK 异步结果回到控制执行器再校验代际；数据队列、任务、RPC、日志和视频帧全部有界。
- 错误区分配置、授权、网络、超时、设备、codec、渲染、取消与内部错误；保留阶段和稳定原因码。

## 正常退出、异常与恢复

主动离房、SIGTERM 和 UI 关闭统一进入退出事务：立即关麦 → 停止接受命令 → 有截止时间的
leave/bye → 关闭媒体/transport → 回收 worker → flush 日志。重复调用幂等。
断线先关麦，按服务端 TTL 恢复；凭证错误、被踢、主动退出不自动重新入房。
SDK 内阻塞不可靠时，应用协议有关闭 deadline，发行部署有进程 watchdog 和可追溯故障结果；
不能以 unsafe detach、线程强杀或测试 timeout 冒充 SDK 资源已正确回收。

必须实测：重连/resume/快照、旧回调拒绝、SIGTERM 后成员消失、重复关闭和故障回收。

## 媒体和平台

音频：ADM → APM → 编码前安全 gate → Opus；接收 Opus/NetEq → 音频混合 → ADM。
发送权限同时受用户意图、服务端许可、会话、设备和 floor 约束，撤权立即关 gate。
设备 profile 独立定义输入/输出、声道/采样率、身份及验证状态；未验证采集不自动视为可开麦。
本板已由用户确认 card 1 / 48kHz 双声道 / 0.25 数字幅度对讲播放正常，card 0 有效采集未知。
通用索引、模拟 ADM 和仅返回 RUNNING 的健康检查不能代替板级适配与端到端验收。

视频：WebRTC EncodedImage → 外部 MPP factory → 带池代际的 NativeFrame lease → WebRTC
调度 → latest-frame mailbox → Wayland linux-dmabuf → wl_buffer.release。无视频采集/发送。
按真实 codec、PT、stride/offset/modifier 和预算准入，分辨率切换不能提前释放显示中的旧池。
完整 offer 保留，只拒收不支持的媒体；资源不足/暂停/低fps/断显都有明确状态，不谎报成功。

OpenSSL 与 SDK BoringSSL 继续通过独立 DSO、符号隐藏及链接检查隔离，见 [ADR001](adr/001-isolate-media-tls.md)。
既有 C++ 媒体工厂仅在实验区，不作为将来的公共 ABI。

## 安全和诊断

TokenProvider/SettingsStore 注入，凭证不入参数、配置明文、日志或事件；正式 WSS 验证链和域名。
日志记录 operation、generation、阶段、原因、远端码和耗时，禁止任意异常文本及敏感协议正文。
公开快照应足以重建 UI；运行状态、协商状态、收包、设备运行、解码/出声是不同事实。
构建制品记录工具链、SDK版本、依赖、许可和校验值。组件通过不等于 GA；发布需干净机部署、
升级/回滚、正式鉴权/TURN/TLS、故障和长稳验收。
