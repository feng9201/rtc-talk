# 共享媒体上下文与显示权验证

日期：2026-11-11。设计：[ADR016](../adr/016-media-context-and-scene-ownership.md)。

## 已实现

- 原有MakeWebRtcReceiver装配一个MediaContext及一个共享WebRtcMediaHost，初始选中SFU；后续路径从同一闭包创建。
- 最多两条路径，准备不激活；指定路径Answer、Select、Retire进入原有有界ReceiveWorker队列。
- 回执包含path及实际active_path；Close/generation/容量屏障沿用原机制。
- SDK显示权互斥、宿主分配渲染版本；备用路径不清当前场景，旧路径退出不清新场景。
- 排空失败保留资源及显示权，active_path清零；部分激活失败在下次选择前先排空，不假报成功。
- P2P适配仍未实现，创建P2P路径被拒绝，能力不变。

## 主机最终检查

构建：rtc_media_context_test、rtc_receive_worker_test、rtc_audio_path_gate_test、rtc_session_engine_test。
日志：/tmp/rtc-context-host-complete-build.log。

ctest --test-dir build/host-net -R '^(media_context|audio_path_gate|receive_worker|render_worker|video)$' --output-on-failure

5/5通过，0.02秒。新增覆盖：双路径容量/备用协商、旧场景排空超时、激活部分失败、活跃路径Retire失败、静音重试、旧ID拒绝、共享工厂生命周期、任务generation/关闭及实际活跃句柄。

ctest --test-dir build/host-net -R '^session_engine$' --output-on-failure

1/1通过，16.24秒；既有回环WS/WSS、会话/媒体/成员、取消及关闭回归通过。

python3 scripts/check-style.py：175文件通过；git diff --check通过。

## RK完整构建与资源测试

rtc-talk-ui、rtc_receiver_device_test、rtc_media_host_device_test整体构建成功。
日志：/tmp/rtc-context-rk-complete-build.log；接收库仍仅两个内部导出，不依赖系统OpenSSL。

部署仅测试产物：/tmp/rtc-shared-host.AfmMcISm/context-v2。资源测试没有覆盖旧正式部署或系统库，未启动GUI、房间或音频专项；之后正式GUI部署见下节。

最终版本实跑：
- host-test.log：三轮真正M146双PeerConnection，共用工厂/ADM；逻辑显示权互斥、场景版本递增、旧路径拒绝、门控交接及销毁通过，退出0。
- receiver-test.log：通过正式接收工厂得到MediaContext；两条真实SFU路径、备用选择、旧路径销毁/旧ID拒绝、第三条容量拒绝、P2P拒绝通过，退出0。
- 测试结束card0 pcm0p与pcm0c均closed。未启动采集或播放。

## 验收限制与下一步

这里没有SDP协商成功、RTP、MPP解码帧或实际Wayland缓冲区交接；显示权测试在无renderer的资源配置下验证控制逻辑。
超时/部分激活故障用单元测试注入，不冒充板端GPU/网络异常已复现。
随后已部署配套正式GUI，见下节；内部C++虚表已变化，不能把新接收库单独替换到旧GUI包。
P2P offerer/answerer、ICE事件、room.mediaMode、Qt跨路径占位与场景接管、分源预算和真实音视频切换仍未实现/验收。
正式GUI的画面/SFU标记已获用户确认后，可推进P2P协议适配；声音、麦克风及音频日志专项仍按用户指令暂停。

## 正式GUI实流回归与用户反馈

配套部署：/tmp/rtc-context-gui.774LFk7G；PID24644，rk-client，card0、数字音量25%，采集关闭。
未覆盖旧部署。GUI与接收/C API库按同一源码整体构建并核对SHA256：
- rtc-talk-ui：6dbb7479aae426307d34167fc4d1b16ca17e7a7380da791325abcaf900a58950
- librtc_client_api.so.1：7327aa1a33f2116a2feb60ed3af121c8125a75f173e25197dc6b00ffb97bdae5
- librtc_audio_receive.so.1：966f5ec21bfdf0493c11b82cf301f5b6ca3c4b05b77dd1b124202614be4a2695

音频诊断改为--audio-diagnostics显式开关，默认关闭，本次未传入；未恢复用户暂停的音频日志专项。
主机正式窗口qt_window测试通过，0.83秒。

真实媒体日志（12:29:53→12:29:54）：
- 视频包2229→2245、字节2114446→2124416；当前一条有效视频源。
- MPP输出369→377、解码fault为0。
- 渲染提交353→362，呈现状态0、committed=true。

用户先确认有画面，随后明确“标记正常，声音可能异常先不用处理可能是硬件问题”。
据此记为：新版GUI共享画面可见、SFU标记正确；声音暂缓，不能记为通过，也不能确定软硬件原因。
板端PCM RUNNING不替代听音证据。麦克风仍关闭，P2P能力仍false。

本轮不重复验证布局/基本点击，也不把旧版本听音验收直接覆盖到新媒体上下文。
新进程保持运行供后续使用；历史退出5问题未在本轮修复或关闭。
