# ADR021：同成员双视频源

日期：2026-11-18。状态：已实现；同成员双路及独立关开已实测通过。共享恢复偏慢保留已知项，用户要求停止进一步排查。

Windows以VideoStreamKey(uid, source)区分Camera/Screen，RK沿用该语义，不复制Windows软件帧渲染管线。

- 逻辑来源是UID+camera/screen，传输绑定仍以MID+producer_id校验；producer替换只清理该来源。
- 保持既有最多两路实际选流、MPP及DMA预算，不把支持同UID双源解释为无限多流。共享优先，另一槽优先同成员摄像头，其余按原候选顺序；重复逻辑来源不重复解码。
- 成员列表仍按UID计数。保留每成员摄像头/关闭占位，活跃共享有独立Tile；共享为大画面，同成员摄像头在下方缩略条。姓名仍左上角紧凑显示。
- Render view ID按逻辑来源跨选流排序保留，不用route数组下标代替来源。轨道变更保持其余来源的surface/解码租约，退出/关闭分别排空。
- 正式GUI验证同UID双路同时显示、分别关开互不影响；不扩展Demo，不改服务端/SDK，不扩大已暂停音频专项。

共享恢复偏慢另作性能项：先记录完整关键帧之前与解码/显示之后的等待。M146公开VideoTrackSourceInterface::GenerateKeyFrame经VideoRtpReceiver::OnGenerateKeyFrame调用RequestRecvKeyFrame；在SDK worker线程新挂接sink之后请求一次，不改SDK或服务端、不在逐帧/几何Rebind时发送。该API调用成功/PLI发出不等于对端关键帧已到达，提速结论仍需实流样本。
