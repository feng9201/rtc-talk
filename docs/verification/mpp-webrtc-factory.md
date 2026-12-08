# M146 H.264 解码工厂 → MPP 真板验证

2026-11-10。代码：libs/media/mpp_video_decoder.h/.cpp，目标 rtc_mpp_webrtc；独立于 Qt，所有 MPP 操作在解码 worker 完成。

## 已实现

- 注册 H.264 constrained-baseline / baseline、packetization-mode 1 和 0、level-asymmetry；声明级别 4.0。复用 M146 IsSameCodec 的格式匹配，不自行改写 SDP。VP8 和 SVC/reference scaling 返回不支持；没有软件 H.264 fallback。
- Configure 实际启动 MPP，Decode 检查完整 Annex-B AU 后交给有界队列，最多 4 个队列项、8 MiB 计费（包括等待投递的数据）；MPP 输入等待超过 500 ms 以 codec error 终止，不无限重试。
- 原生 VideoFrameBuffer 持有既有 DecodedFrame/DMA-BUF 租约。通过有界弱引用注册表获取帧，避免将所有 kNative 指针盲目 static_cast 到私有类型；注册表不额外保留解码资源。ToI420 返回空，不进行隐式 CPU 转换。
- RTP timestamp 从 MPP 输出恢复到 SDK VideoFrame；正常 Release 先停接收并等待 worker 退出，无 callback 在 Release 返回后继续发生。调用者不得在输出 callback 内销毁/Release decoder。
- 还需在接入层设置 native-compatible sink，不能请求软件 crop/rotation。没有据此声称音画同步或首帧延迟达标。

## 设备证据

RK 构建 `rtc_mpp_webrtc_device_test` 成功；显式部署 `/tmp/rtc-mpp-webrtc-check.UhIQLJ2O`，实际链接当前用户提供的 M146 静态 SDK 和板端 MPP 库，输出：

```
M146 -> RK MPP H264 -> native 320x240 RTP=12345 retained after Release
PASS
```

退出 0。测试检查 4 个格式、低级别 H.264 的匹配、拒绝 VP8/reference scaling，实际 Configure/Decode、原生回调、RTP timestamp、Release 后 fd 有效、最后句柄归还后预算为 0。输入仍是之前的单帧合成 H.264 fixture，绝非真实远端视频。

自有源码规范检查通过（144 个文件）。本轮未改 SDK 编译参数、未重编 libwebrtc，也未替换板端现有 GUI 或操作音频。

## 接入边界

该工厂目前由设备集成测试直接调用，尚未选入正式 PeerConnectionFactory；当前正式接收器仍拒绝视频。下一步需要将可见视频状态与真实 track/UID 对应、呈现队列、Wayland release 回执串好，再显式启用 H.264 接收。不能把本次解码器接口测试表述为真实房间视频已经可见。
