# ADR 016：共享媒体上下文与显示权

日期：2026-11-11。状态：上下文、SDK装配及任务队列已实现；P2P协商和服务端切换事务未实现。

## 实际调用链

Frontend → C API → SessionEngine/TalkSessionPort → ReceiveWorker → MediaContext → MediaPath → WebRtcMediaHost。

MakeWebRtcReceiver仍保留同一签名及内部导出，现在返回MediaContext；其路径工厂闭包只持有一个WebRtcMediaHost。
初始创建并选中一条SFU路径，既有Answer/SetVideoScene/snapshot/SetOutputGain委托当前路径，保持现有控制链。
随后PreparePath创建的SFU路径复用同一宿主，不重新创建ADM/线程/工厂/预算。P2P路径工厂仍明确拒绝，能力声明保持false。
不引入全局宿主，不复用其他会话的凭证、ICE或帧；context关闭后新generation创建全新宿主。

## 目录与所有权

- include/rtc_client/media/media_context.h、libs/media/media_context.cpp：不依赖SDK的有界路径容器与接管顺序。
- MediaPath：路径适配接口，Activate获取显示权再打开音频；Deactivate先静音、移除sink、排空并交还显示权。
- libs/media/webrtc_receiver.cpp：实际SFU路径、共享宿主工厂闭包；备用路径不会自行静音/清除当前路径的场景。
- libs/media/webrtc_media_host.*：显示权唯一持有者、全局渲染版本分配、真实空场景回执等待。
- include/rtc_client/media/receive_worker.h、libs/media/receive_worker.cpp：所有操作/销毁留在原有专用线程，复用容量、generation和Close屏障。

路径容器最多两条，context ID只递增不复用；SDK内部路径ID独立，不能混用。宿主由工厂及实际路径共同持有，所有路径先销毁、工厂最后释放。
不能通过调用第二次MakeWebRtcReceiver实现切换；应在现有context内PreparePath。

## 内部任务接口

以下为C++内部契约，不新增公开C ABI命令：

| ReceiveWorker方法 | 结果 |
|---|---|
| PreparePath(generation, kind) | 任务受理后异步返回新path；未选择，静音且无显示权 |
| AnswerPath(generation, path, sdp, tracks) | 指定备用/当前路径协商，不改变活跃路径 |
| SelectPath(generation, path) | 旧路径Deactivate成功后才尝试新路径Activate |
| RetirePath(generation, path) | Deactivate成功才销毁；排空失败保留资源并返回错误 |

ReceiveReply保留job/generation/kind/error/cancelled；path是请求/准备出来的句柄，active_path是执行后的真实活跃路径。
初始化完成同样报告active_path；控制器不应假定初始句柄恒为1。只有未取消、generation匹配、error=None且active_path符合目标，才能确认接管。
容量拒绝、关闭期间或旧generation在受理时拒绝；已受理任务通过原有回执通道完成或取消。
路径为0、过大/空/包含NUL的SDP及超限track列表在入队前拒绝。

## 失败状态

Select旧路径排空失败：active_path清为0，保留pending_drain；不激活新路径，不伪造旧路径仍可正常播放。
新路径部分激活失败：同样记录pending_drain；重试必须先Deactivate该残留路径。
Retire活跃路径失败：保持资源，active_path为0；之后Select仍须排空它。
不自动回滚为成功；协调器可以显式重选旧路径，成功后才重新发布活跃状态。
SDK异常仍经媒体任务边界转Internal；清理中的路径标记在调用SDK前设置，便于后续重试。

## 显示场景合同

- 只有宿主已附加且持有显示权的路径可以申请渲染版本、提交场景或记录当前renderer快照。
- 渲染版本由宿主全局递增；用户GUI的scene.revision仍是独立请求版本，不能用它重置渲染器版本。
- standby Answer不清当前场景；其SetVideoScene被拒绝，不会打断当前路径。
- Deactivate先将音频门控归零，移除sink；BlankScene等待applied_revision匹配且inflight/importing均为0，成功才释放显示权。
- 超时保留显示权；全局销毁时即使Peer已Detach也不允许另一条路径抢占残留场景。
- Qt恢复不透明占位必须在上层提交切换前完成；目前未接入服务端切换，不能以SDK排空测试代替Qt跨路径呈现验收。

192MiB、三个MPP池、两路有效输入限制保持不变。未实现新旧四路同时预热；分源接管、冻结帧占用和实际预算验证属于R3。

## 验证边界

见[上下文验证](../verification/media-context.md)。单测故障注入覆盖超时、部分激活、旧ID与任务关闭。
RK资源测试覆盖真实SDK路径复用和逻辑显示权/版本；没有实际Wayland帧、RTP或物理听音。
新版正式GUI整体重新编译；这些内部C++虚表变化要求接收DSO及应用按同一源码整体构建，禁止向旧部署单独替换库。
