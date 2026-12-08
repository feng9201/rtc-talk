# ADR003：真实会话适配与单线程 Engine

状态：会话控制部分已实现并经主机/RK 开发服务验证；R1 尚未完成。不得把控制面联网测试称为音频产品验收。

- SessionEngine 独占一个 Asio 控制线程，SessionController、WS/RPC、心跳和截止时间都在该线程执行。外部只提交强类型命令、读取快照/终态结果，不操作 Asio 或 JSON。
- Submit 返回 shared_future<Submission>，受理结果与操作终态分开。命令入口队列有界、唤醒合并；Shutdown 走保留通道并立即关麦，重复提交共享同一受理结果。
- 结果在 Engine 缓存中未消费时仍计入准入容量，不能把控制器结果搬到另一个无限队列。公开对象中没有 Token/SDP/ICE。
- TokenProvider 只提供针对已配置端点的内存缓存凭证，接口不得进行阻塞 I/O；正式身份获取由部署方注入，不编造登录接口或在产品里使用 dev/token。连接命令不能把凭证转发到配置之外的端点。
- TalkSessionPort 复用已验证的 WsTransport/RpcPeer。hello 只声明实际能力；当前控制面不声明媒体能力，入房不修改房间策略、不发送媒体，也不实现假的 offer/answer。
- 端口结果总是回投控制队列，避免同步结果抢在受理保留槽之前发布。所有取消、消息、心跳带连接/动作代际，关闭清空旧 RPC。
- 连接阶段 hello 已发出但被取消时，close 阶段仍尽可能先发 bye，避免只有 WS close 却保留服务端会话。逻辑关闭受整个截止时间约束；失败有明确结果，不能把超时当作干净回收。
- 外部只能在非控制线程销毁 Engine；析构请求 Shutdown、停止/加入控制线程后销毁 transport。TokenProvider 不得阻塞或在回调内销毁 Engine。底层 DNS/第三方内部清理的硬超时仍需要生产 watchdog，不能用 detach 或线程强杀掩盖。

验证顺序：本机实际 WS/WSS 服务的完整协议、权限/畸形应答/断线/取消/心跳/关闭 → sanitizer/交叉构建 → 可用开发服务的隔离房间验证。单元测试替身和回环服务器均不替代真机双向听音。

本轮不包括完整媒体、恢复/resume、Qt UI、公开 C ABI 或部署凭证集成；这些必须在状态记录中继续标待完成。

真实 RK 测试发现 bye 成功应答与关闭帧同时到达时，底层已进入 closing，而封装再次 close 导致 invalid_state 被误报为网络错误。已先用同一 TCP 写入应答和关闭帧复现，再修正关闭状态判断：只对 open 发起底层 close，closing 等待原有回调，重复关闭不延长截止时间。回归与真板复验见[验证记录](../verification/session-engine.md)。
