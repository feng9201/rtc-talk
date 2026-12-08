# Engine 下行音频集成验收

日期：2026-11-10。范围为当前原生 rtc-talk 的接收链路，采集测试仍暂停。

## 实现和自动验证

ReceiveWorker 的初始化、Answer、状态查询及析构在同一媒体线程；命令和未消费结果共享 4 个槽，Close 使用保留路径，取消排队任务，后端析构返回后才 closed。每次入房使用递增代际，取消后不再发送旧应答；控制线程轮询结果，不由 SDK 回调操作 RPC。

Engine 在初始化成功后才发送 room.join，支持服务端先 offer 后 join 应答的真实时序。离房、bye 和 close 先等待媒体释放；意外断线立即报告故障并启动清理，最终关闭确认仍有媒体屏障。新增可选输出配置和只读 C ABI 音频状态。无配置时继续保持控制面模式；未链接 SDK 的应用拒绝接收配置。

主机 host-net 21/21，host-net-asan 21/21，含默认泄漏检测。覆盖媒体 owner 线程、队列满时关闭、阻塞 Answer 的撤销、析构未返回时不得 closed、未消费结果背压、旧代际拒绝、初始化失败；真实回环 WS 上提前 offer、关闭和第二代入房通过。SDK/log-cpp 预编译库不在主机 sanitizer 插桩范围。

## 真板与用户确认

- 板：192.168.20.86，目录 `/tmp/rtc-downlink.tpJ06Lll`，进程 PID 23860，唯一 uid `rk-downlink-tpJ06Lll`，显示名 RK-downlink，房间 rk-client。启动前无旧 rtc-talk/rtc-cli/aplay，card1 播放 closed。
- 同一原生应用按用户指定通过 /dev/token 认证，连接现有开发服务 `47.117.159.193:8080`。没有生成测试音源、播放参考 WAV 或启动录音。
- 输出身份为 `rockchip-es8311-1, dailink-multicodecs ES8311 HiFi-0-Default Audio Device`，数字 gain 0.25，SDK/ALSA 均为双声道。ALSA 实际 S16_LE / RW_INTERLEAVED / 48000 Hz，period 480，buffer 1920。
- 实际状态：answers=1、tracks=1、channels=2、connected=1、playing=1、recording=0、error=0。card0/card1 采集 PCM 均 closed。没有新增 RTP 字节/包计数采样，本记录不推断统计值。
- 用户明确反馈：**“声音正常，速度正常且无明显卡顿”**。这是当前生产调用链的真实下行听音确认，不能扩展为双向、APM、长稳或视频验收。
- 随后仅向 exe 路径匹配的本次进程发送 SIGTERM：观察 stopping → stopped，error=0、cleanup=0、transport_closed=1；进程 exe 消失，card1 播放和 card0/card1 采集均 closed，stderr 为 0 字节。未采集独立 waitpid 退出码；SSH 最后 readlink 因进程消失返回 1，不作为客户端错误。没有修改系统库、服务或混音器。

测试产物 SHA256：

| 产物 | SHA256 |
|---|---|
| rtc-talk | 90a5816e8174f7293f688f314f2ef7eef5ba3078f7c1bd0f4432691dfc7c9e42 |
| librtc_client_api.so.1.0.0 | 9eb0be5c9f056684b8119a70cbad2f2a0151fe2459cba8d1eb9927ec436dc7f5 |
| librtc_audio_receive.so.1.0.0 | 1fe097ec63898cc0cfb052c394fa79e5eae2c02f985015ba5337f47662e2f8dc |

## 尚未完成

同日追加错误路径回归：新增接收初始化返回设备错误、Answer 返回 SDP 错误、Answer 返回成功但 SDP 为空三种情况。空 SDP 用例先失败，暴露会话已失败但音频 error=0 的状态不一致；修复后统一报告 kSdp。普通 session_engine、ASan/UBSan session_engine（默认泄漏检测）及格式检查通过，RK rtc-talk 增量交叉构建通过。该修复未再次部署板端，以上真板 SHA256 仍对应当次实际听音产物。

测试确认初始化失败不发 room.join、不产生成功 answer；失败后媒体资源完成释放。故障导致的远端残留/网络清理错误仍按实际结果保留，不把本机资源释放等同远端成员已清除。

双向收音、APM、安全静音下的实际上行、完整设备诊断、RTP 统计、自动恢复、Qt UI、稳定性/故障注入和发布准入仍待完成。SDK Answer 当前限时 5 秒；无法强杀 OS/SDK 内部阻塞，析构 join 的进程上限仍需部署 watchdog。不能将本次下行确认标为完整 R2 或可生产发布。
