# 核心链路审查：第1批（2026-11-17）

## 范围与结论

本批检查成员/订阅/模式事件的责任边界、有界工作队列受理和回执归属。不是完整代码审查，不构成生产准入。本批已部署测试板 `/tmp/rtc-audit-sfu.QsaPQ0zx`，以仅SFU偏好进入rk-client14；当前收到订阅但视频RTP为0，等待发送源确认，尚未完成本批实流验收。

## 对照依据及行为契约

只读对照 Windows `libs/engine/src/media_orchestrator.cpp` 的 ApplySfuOfferRequest：在媒体执行器上处理同一会话订阅，依据消费者建立接收 answer；不能把每次订阅变化等同于媒体模式变化。服务端 `server/src/media/room-media.ts::negotiateOnce` 下发完整 consumers/closed 快照，序列化 offer/answer；摄像头退出只应删掉对应消费者。

| 事件 | 客户端允许的影响 | 不应发生的行为 |
|---|---|---|
| 某成员 camera/screen 开关 | 更新该来源可见性，保留其他来源、解码器与显示面 | 全局排空、重建无关窗口 |
| 稳定 SFU 收到新 offer | 同一接收连接原位协商、按完整快照更新来源 | 冒充模式切换、全局清屏 |
| 真正 P2P/SFU 切换 | 目标准备、显示排空、解码资源及 owner 转交 | 旧事件污染新路径或提前释放帧 |
| 工作队列暂满 | 保存最新状态、有界重试 | 把正常背压立即变成退房 |
| 回执类型/路径不匹配 | 忽略，不消耗当前任务 | 误取消合法任务或跨路径提交 |
| 离房/关闭 | 停止受理，取消待处理事务，等真实析构 | 队列已满导致 Close 无法受理 |

## 本批发现及处置

### 1. 临时队列拥塞被当作会话终态（已修，软件回归通过）

旧 AutoCoordinator 在稳定 SFU 的来源更新提交返回空时立即报 Capacity。ReceiveWorker 的容量包含尚未取走的已完成回执，因此合法统计/场景/音量任务即可制造该条件。

先添加真实容量2队列、占满两个快照任务的回归，旧代码在 error==None 断言失败（退出134）。修正为保留最新成员状态，在首次拥塞时冻结受理期限，后续状态通知不能延长期限；队列恢复后提交并清除重试期限。持续拥塞到期才报 Capacity。受理等待最多配置timeout，成功受理后的执行仍按原job timeout；不改变全局模式切换期限。

回归覆盖：短暂拥塞后正常更新且无显示失效/暂停；900ms重复成员通知不能延长1s期限，1100ms结束；等待期间owner不变化，Close在满队列仍可结束。这里只证明软件队列契约，不代表物理设备/网络故障验收。

### 2. 匹配job id但类型/路径不符的回执消耗当前任务（已修，软件回归通过）

旧代码先清空当前job，再检查kind/path并回滚。现先核对generation/id/kind/path，仅完整匹配后消费；取消、执行错误及真实超时仍按失败合同处理。新增稳定SFU任务注入错误kind/path、随后合法回执仍成功的回归。真实ReceiveWorker正常不应产生此类错误；这是隔离防线，不是已观测的板端故障。

### 3. 仅SFU仍走旧全局清屏流程（已修，待实流）

TalkSessionPort仅在auto偏好时使用新协调器；仅SFU仍经OnOffer/TryAnswerOffer及audio_status的offer_遮挡，订阅变化会全局空场景。之前用户确认的是auto房间，不覆盖仅SFU。具备共享媒体后端的构建已统一使用原位订阅协调器，Arm传入强类型模式偏好。仅SFU在hello不声明P2P能力，入房拒绝P2P结果，模式请求返回488，不执行P2P通知。新增仅SFU重复订阅不暂停、P2P请求/结果拒绝的单元回归通过；真实WebSocket控制链新增能力/创建策略/三次订阅/离房关闭场景，验证结果另记。无SDK测试后端仍保留旧适配入口，不将其当板端正式路径。

## 验证与后续

- auto_coordinator 回归新增临时/持续背压和回执归属，修复后PASS。
- RK正式GUI构建成功；当前只构建，未部署此批变更。
- 未改服务端、测试板系统或SDK。没有遇到需处理的私有库问题。
- 下一批继续早到/并发/退出合同及仅SFU实流验证；再做首帧分阶段计时。UI首帧不能依赖统计包数来认定显示。
- 同UID双源、完整auto双角色及异常/长稳矩阵、麦克风上行和生产发布仍未完成。


## 本批最终检查点

- auto_coordinator（含短暂/持续背压、回执隔离、仅SFU拒绝P2P）、receive_worker、render_worker通过；session_engine真实回环WebSocket通过（新增仅SFU能力声明、创建策略、三次订阅、退出关闭），既有auto双角色控制链仍通过。
- RK正式GUI构建、191文件风格检查、diff whitespace通过；服务端server/src及server/test差异为空。
- 正式GUI部署 `/tmp/rtc-audit-sfu.QsaPQ0zx`，PID9703（操作前核验），card0/25%，采集关闭。旧member-leave实例已按路径受控退出。包 `/tmp/rtc-audit-sfu.tar.gz`，暂存 `/tmp/rtc-audit-sfu-kcrgwa0p`。
- 13:09 hello.capability state=sfu、P2P=false，join实际sfu/peers2、现有房间策略auto（仅SFU偏好未修改已有房间策略）；收到6条consumer，未触发auto.begin。13:10视频包/解码0，不能认定实流通过或归因私有SDK。已询问01088是否持续发送/重新共享，再验仅SFU下摄像头成员退出加入时共享连续性。
- 首帧延迟、完整核心审查、auto异常矩阵和生产准入仍未完成，不把本批修复扩大为全工程审查通过。


### 2026-11-17 13:13 仅SFU共享恢复后的证据

用户反馈“共享已经恢复了”。只读测试板 `/tmp/rtc-audit-sfu.QsaPQ0zx`：13:13:13–14视频包5890→5908、接收帧1029→1038、解码输出1028→1037、Wayland提交980→989，显示status0、解码故障0；场景revision3成功，GUI PID9703。共享源恢复后实际媒体链路已有证据，不再停留在RTP为0的状态。

本段没有成员退出/重新加入的新记录或用户连续性确认，不把恢复发送源的答复扩大为仅SFU成员退出连续性验收。首帧2–3秒延迟与其余核心/故障矩阵仍待处理，音频专项暂停。


## 第2批：在途协商、取消及离房（本地修复，未部署）

固定顺序采用真实容量2工作队列，故意延迟消费回执，不靠sleep概率复现。测试板仍是第1批仅SFU版本 `/tmp/rtc-audit-sfu.QsaPQ0zx`。

### 已复现并修正

1. SFU订阅answer在途→受理P2P（暂存）→收到SFU模式请求或同session的p2p.close→消费answer。旧代码会在已接受SFU/关闭通知后仍启动暂存P2P；新回归旧代码在最终应保持SFU断言失败（退出134）。修正为撤销待执行P2P信令意图，不动当前SFU owner；旧session的close忽略。
2. P2P PreparePath已分配、回执尚未交付→收到SFU回退请求。旧代码先Stop P2P协调器，清空任务后拒绝其创建回执，丢失新path的回收依据；新回归旧代码在创建回执应被消费处失败（退出134）。现等待在途owner任务完成再停止/退役；等待沿用其原期限，超时由会话有界关闭兜底，不伪造释放。
3. 成功分配的PreparePath回执迟到时，P2P协调器先保存资源ID再判断超时，允许父事务退役该路径；并将P2P的kind/path回执隔离检查前移，与auto一致。
4. 当前P2P在切换收尾期间收到close，不在未完成任务中途覆盖状态步骤，暂存SFU意图由收尾处理。此分支已代码修正，完整实流时序尚未独立验收。

### 新增回归结果

- SFU answer在途，P2P暂存后被SFU请求取消：保持SFU、无全局暂停、无额外路径。
- 同场景由匹配session的close取消：保持SFU；错误session不影响当前意图。
- 在途answer时Stop：待offer应答487一次，迟到回执不被消费，不恢复模式，关闭后live路径0。
- PreparePath在途时SFU请求取消：先收回执再退役，最终只剩原SFU路径。
- PreparePath在途时匹配close取消：同样最终只剩原SFU。
- PreparePath成功回执迟到：超时失败不丢资源ID，取消后路径数回到1。
- P2P错误kind/path回执后，合法回执仍正常完成。

auto_coordinator、p2p_coordinator回归PASS；RK正式GUI构建成功。上述测试是控制/资源软件契约，不是MPP/网络真实故障与物理画面验收。完整核心审查和首帧性能仍未完成。


第2批最终检查：auto_coordinator（六种新交错）、p2p_coordinator（补回执kind/path隔离）、真实WebSocket session_engine均PASS；RK正式GUI构建、191文件风格和diff检查通过。创建回执迟到测试实际等待超过既定1秒期限后消费，不用时间倒退模拟。第2批未部署，板端仍为第1批仅SFU实流版本。下一项先补P2P已选路但收尾未完成时close的独立回归及控制/退出矩阵，再推进首帧计时；不标整个核心审查完成。


### 2026-11-17 两种模式范围调整已落地

正式GUI只显示自动/仅SFU；旧p2p配置读取迁移为auto，保存输出auto，直接写入已移除的偏好被配置校验拒绝。C API历史枚举2保留为ABI保留值，公开快照不再输出强制P2P偏好；实际媒体模式仍可为P2P，自动协商不受删除选项影响。

settings、client_api、room_page、qt_window四项回归PASS，RK正式GUI构建、style191和diff通过。测试板新部署 `/tmp/rtc-two-modes.iQnPs62y` PID10663（操作前核验gui.pid/路径），rk-client14、仅SFU、card0/25%、采集关闭；旧audit-sfu GUI受控退出。16:24已正常入房，日志实际收视频包327、接收帧85、MPP输出82、Wayland提交79、显示status0/无解码故障。本次简单控件无需用户重复验收；这些媒体日志不扩大为完整新动态/故障场景验收。

主机包 `/tmp/rtc-two-modes.tar.gz`、暂存 `/tmp/rtc-two-modes-yebrune8`。同批包含前轮并发取消审查修复，已部署不等于P2P故障真机矩阵通过。强制P2P产品任务移出后续范围；继续auto内部切换/退出审查、首帧延迟及生产交付。服务端未修改。


## 收尾关闭回归补齐

新增P2P选路完成但仍在退役/恢复阶段收到close、恢复job回执尚未消费时收到close两种真实owner队列测试，均回到SFU、原P2P路径退役、最终live1，关闭后live0。对应上轮已加入的延后关闭逻辑通过，不新增未经复现的模式分支。完整真实WS回归仍通过。此证据只覆盖指定软件交错，不等于真实网络/设备故障或长稳。

随后进入首帧阶段计时，基线与优化见video-startup-latency.md。自动内部P2P继续保留，强制P2P产品入口已按用户要求移除。
