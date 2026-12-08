# 共享媒体宿主：资源与门控验证

日期：2026-11-11。范围：R1宿主资源拆分，不是P2P或切换验收。

## 代码与构建

WebRtcMediaHost承接当前接收器ADM、三线程、工厂、渲染器、解码预算/诊断；SFU receiver使用宿主。
AudioPathGate限制两条附加路径；初始静音，单一路径可获得主音量；ID不复用。
SDK信令线程应用既有音轨音量及未来OnTrack增益；接管先静音旧路径，Detach关闭Peer后删除回调。

RK目标rtc_audio_receive、rtc_media_host_device_test、rtc_receiver_device_test构建成功。
日志：/tmp/rtc-shared-host-rk-build.log、/tmp/rtc-host-device-build.log。
接收DSO链接检查：仍仅工厂/枚举两个内部导出，不依赖系统OpenSSL。

## 主机测试

ctest --test-dir build/host-net -R '^(audio_path_gate|receive_worker|receiver_options|render_worker|video)$' --output-on-failure

5/5通过，0.02秒。覆盖门控容量/非法值/旧ID/主音量/切换，以及既有媒体队列、参数、帧预算与渲染回收。
格式/守卫检查172文件通过，git diff --check通过。

## RK板端实际运行

板：192.168.20.86，独立目录 /tmp/rtc-shared-host.AfmMcISm。
未覆盖旧正式GUI部署，未启动任何房间或音频日志专项。
测试前无运行中的rtc-talk进程，card0播放closed。

使用已确认输出标识：rockchip-es8311, dailink-multicodecs ES8311 HiFi-0-Default Audio Device。

1. rtc_media_host_device_test：真正M146工厂、ADM和两条PeerConnection；第三路径附加拒绝。
2. 初始路径静音→第一路40%→第二路接管→第一路销毁→迟到第一路ID拒绝→主音量0%/25%。
3. 同一宿主重复Initialize保持同一工厂/ADM；连续三轮完整创建/销毁均成功。
4. rtc_receiver_device_test：通过原有DSO导出创建实际接收器，双声道配置、非法SDP拒绝、资源销毁通过。
5. 最后/proc/asound/card0/pcm0p/sub0/status和pcm0c/sub0/status均closed。

板端日志：host-test.log和receiver-test.log，两个测试退出均0；host测试输出cycle=0/1/2、peers=2、closed=1。

## 明确限制

没有发送SDP或RTP，没有播放或采集，不证明物理听音、实际音轨的双路径门控、解码或视频接管。
门控在板端检查的是真实SDK路径注册/生命周期和未来轨道增益回调；真正收到音轨后的切换仍待实流验证。
当前MakeWebRtcReceiver仍装配自己的单SFU宿主；后续P2P必须由共享应用上下文传入同一个宿主，不能再调用工厂创建第二套ADM。
视频scene/revision在多路径下的接管未接入；192MiB/3池上限保持不变，不能同时开四个视频解码池。
RenderWorker真实析构等待仍可能延长关闭；这轮未宣称修复有界退出或历史exit=5问题。
真实SFU音视频回归、新版模式GUI真板验收、P2P及模式切换仍需后续验证。

后续共享MediaContext、逻辑显示权和正式GUI实流进度，以[上下文验证](media-context.md)为准。
