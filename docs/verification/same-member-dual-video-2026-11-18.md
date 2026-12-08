# 同成员摄像头/共享双源（2026-11-18）

## 改动与边界

对应顺序3/ADR021。Windows VideoStreamKey(uid, source)作为语义参考；RK原有按UID去重、按UID找唯一Tile的问题已改为UID+camera/screen。传输仍检查MID+producer_id+UID，保持最多两路可见视频、既有MPP池和内存预算；不扩展到无限多流。

接收选流共享优先，剩余位置优先共享成员的摄像头，重复UID+source只选一路。成员行仍按UID计数，摄像头保留成员Tile，共享使用独立Tile。共享大画面、摄像头下方缩略条、姓名左上角紧凑覆盖；共享姓名增加来源标识。

Render view ID按逻辑来源保留，不能从route数组位置推断；单独关闭来源、producer替换或route重新排序只改变对应绑定。另一来源的sink和surface在身份不变时保留，几何变动复用现有buffer及Wayland确认。

## 软件验证

- video_scene：同UID camera+screen均入选；重复逻辑源去重；关闭screen仍保留camera；在两路预算内共享成员camera优先其他候选。
- room_video_bridge：同UID两路拥有不同view ID/不同矩形；route交换顺序后ID归属保持；screen producer替换时screen保持不透明等待确认，camera仍透明显示；camera/screen分别停止、恢复及回执隔离。
- room_page：两名成员可有三个来源Tile但人数仍2；成员变化保留主共享窗口与缩略条；成员离开和关闭时清空。
- 既有render_worker、logging回归，197文件风格/diff检查及RK正式GUI构建通过。

## 真实同成员双源

首版部署/tmp/rtc-dual-source.wVbPhRgh，PID20328，rk-client16，Auto实际三人SFU。10:38:44.149 video.selection=count2,state=same-member，证明权威选流UID相同、source不同，不靠成员数或截图猜测。10:38:44.869 camera MID4/view2、10:38:44.919 screen MID5/view1均Qt-ready；两个解码器输出持续增长，无解码/场景错误；旧实例exit0。

用户反馈：“正常，连续，可以恢复；但共享画面关闭再打开恢复的比较慢。”记录同成员双路及分别关开功能通过，恢复性能未以此判通过。

## 共享恢复性能及用户停止排查

首版两次共享恢复source-on→Qt-ready为1614.878/1605.497ms，其中source-on→frame-ready约1503/1520ms；MPP约5–6ms，呈现与Qt在其后约85–112ms。source-on只是RK本地来源状态提交，不是Windows点击，Qt-ready也不是面板物理完成。

已沿当前M146源码确认公开VideoTrackSourceInterface::GenerateKeyFrame，经VideoRtpTrackSource/VideoRtpReceiver调用RequestRecvKeyFrame。在新接收sink挂接后、SDK worker线程请求一次关键帧；保留绑定的Rebind、几何更新及逐帧回调不触发。没有SDK/服务端修改、没有新服务端端点。

修复后共享恢复样本source-on→Qt-ready为1542.370、1453.053、1404.730、1402.716、1521.120ms；主要等待仍在完整IDR输入之前。请求已执行且PLI计数增长，不等于已证明发送端/SFU/网络某端有故障；本轮未宣称根因全部解决或大幅提速。

用户随后明确：“就这样吧，我发现windows端共享画面这样停止恢复出现画面的速度也不快，可能是windows端或者服务端问题。”按要求停止进一步性能排查/测试，保留已知项，不改服务端，不把该推测写为根因结论。

## 最新运行版本

/tmp/rtc-dual-keyframe.pyEGFqHx，PID22067，rk-client16，Auto（三人SFU），card0/25%，采集关闭。包/tmp/rtc-dual-keyframe.tar.gz，暂存/tmp/rtc-dual-keyframe-252ujnwy；保留旧包及日志。最后采样10:50:52–54入站2路、bytes24566364→25216628、packets25988→26653；未见解码/场景错误。

顺序3同成员双源功能实测通过。P2P下同成员双源、完整分辨率变化/长期资源矩阵未在本轮验收；音频专项继续暂停，Auto性能复测不因本次更新恢复。
