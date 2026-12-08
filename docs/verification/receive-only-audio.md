# 接收后端首版验证

日期：2026-11-09。用户已暂停采集测试；本记录只覆盖新增接收后端，不代表原生应用已能播放房间音频。

## 已实现范围

纯类型 ReceiverOptions/AudioReceiver、输入容量校验、精确输出身份、仅双声道准入、固定数字增益、M146 recvonly 应答、视频拒收和独立 rtc_audio_receive DSO。产品代码不引用实验目录、不创建本地音轨或发送 PC，也没有合成音源。

OutputOnlyDevice 只向 SDK 暴露已选定的一个真实输出。SDK default index 0 被映射到该设备的真实 SDK 索引；选择/初始化重新验证身份。录音、麦克风初始化/启动和硬件音量/静音写入不转发给真实 ADM。软件 spy 在完整 SDK 编译配置下验证底层 capture/mixer 写入计数均为 0，并验证设备身份改变时拒绝初始化。

## 构建与主机验证

```sh
export VCPKG_ROOT=/home/wdz/projects/cuiqiusong/vcpkg
export RK3576_HOST=/opt/rockchip/rk3576/host
export WEBRTC_SOURCE_DIR=/home/wdz/projects/hxf/webrtc_m146/src
export WEBRTC_BUILD_DIR=/home/wdz/projects/hxf/webrtc_m146/src/out/rk3576_release
cmake --preset rk3576-net -DRTC_WITH_AUDIO_RECEIVE=ON
cmake --build build/rk3576-net --target rtc_receiver_device_test rtc_output_only_device_test -j2
```

该开关当前仅构建接收组件，不会使原生入口自动启用音频。主机不伪造 ARM SDK，而是运行便携准入/应用测试。

- host-net、host-net-asan 全量各 20/20；最后收紧单声道拒绝规则后，两套 receiver_options 复验通过。
- ASan/UBSan 保留默认泄漏检查；ARM SDK/新 DSO 未在主机插桩。
- DSO 保留 -z defs，禁止放行未定义符号。构建后检查不依赖系统 libssl/libcrypto，且只导出两个内部工厂/枚举函数。
- M146 libwebrtc.a SHA256：2540c6a19cc6ae9fa1563852c24a5acd74937552a965207f2e9da9727f131df3。
- args.gn SHA256：c99b6c9a74c8e7069f7ba3aaa174d54b9ffdfb043366bd504280d2d414bf42fb。

## 板端事实

独立目录：192.168.20.86:/tmp/rtc-receive.dklz5vrX。未修改系统库、服务、驱动或混音器；只部署本次库/测试。

选定的真实完整身份：

```text
rockchip-es8311-1, dailink-multicodecs ES8311 HiFi-0-Default Audio Device
```

这是 card1 的完整枚举名称，不是全局 default，也不是 ALSA card 号与 ADM 序号互换。

| 记录 | 实际结果 |
|---|---|
| build/receiver-enumeration-rk.json | 初版严格枚举封装失败，exit=134；保留失败证据 |
| build/receiver-enumeration-fixed-rk.json | 修正后枚举/无采集策略通过；2 个不可用槽被跳过，原始 SDK 索引保留 |
| build/receiver-initialize-rk.json | card1 真实 ADM/工厂/PeerConnection 初始化和释放通过，录音/播放未启动 |
| build/receiver-final-rk.json | 最终双声道版本：真实 M146 混合音频/H264 offer 应答通过，exit=0、stderr 为空 |

初版问题在自有封装：假设每个 SDK 枚举槽都有效，且没有保留跳过条目后的原始索引。已修正为跳过不可用槽、保留 SDK 索引、唯一身份匹配；未改 SDK 源码，也没有回退默认设备。

最终测试保持系统 OpenSSL context 与独立 WebRTC/BoringSSL 同进程存活，创建真实 PeerConnection、生成应答并回收。使用公开惰性 SDP fixture，无远端音源、无 RTP 或摄像头；没有实际远端用户或秘密凭证进入 fixture。

验证内容：音频 m-line 保留且方向 recvonly；H264 视频 m-line 的 port=0，MID 保留；协商后 audio_tracks=1、ADM 查询声道=2、recording=0。最终检查 card0/card1 采集 PCM 与 card1 播放 PCM 均 closed。声道查询是 SDK 配置状态，不等于实际 PCM 时基/声学验收。

最终接收 DSO SHA256：1fe097ec63898cc0cfb052c394fa79e5eae2c02f985015ba5337f47662e2f8dc。

最终设备/协商测试 SHA256：a6572bff7a07b51fe331de25b9e621d3845fcee9edf49461c5767d1c155aa73c。

## 后续集成状态

本页记录后端组件验证时的状态。2026-11-10 已完成 Engine/SFU 接线并由用户确认真实下行播放，详见[当前集成验收](engine-audio-receive.md)。以下为当时待办，不再代表当前接线进度。

1. Engine 中接入有界媒体 worker、连接代际/旧回调过滤，关闭须等待媒体释放确认，不能先报告干净退出。
2. 接 session.hello 的 ICE 参数及 sfu.offer/answer；不宣称未接入的音频能力，不改房间策略，继续不上行音视频。
3. 公开音频状态与设备配置、真实服务下行 RTP/PCM 核对及用户听音；届时才能认定该下行路径通过。
4. 采集等待用户明确设备并恢复测试，之后再做双向语音/APM；视频渲染不越过语音阶段。

当前 rtc-talk 仍是会话控制入口，尚未链接并启用此接收后端。不能用本记录宣称房间声音、双向对讲或生产发布已完成。
