# 正式 GUI 视频控制边界（2026-11-10）

已实现：正式 RoomVideoBridge → FrontendSession → SessionRuntime → 两个新增 C ABI →
Engine 最新场景邮箱 → TalkSessionPort → ReceiveWorker → 接收适配器场景扩展点。
呈现和轨道快照反向投影。没有新增 Demo 页面。

## 行为

- 前端和 Engine 各一个最新期望场景，未执行版本可覆盖；媒体任务仍走原有有界队列。
- 输入校验代际、版本、固定容量、身份、矩形范围及重复身份；隐藏使用空场景。
- API 受理、媒体完成、实际应用和 compositor commit 是不同状态，不能互相代替。
- 场景失败单独记录，不覆盖音频错误；新媒体代际清理旧场景与版本，避免重入房误拒绝。
- GUI 使用权威 UID/MID/producer 和当前 tile 的全局几何，只对完全可见的区域投递。
  轨道存在和 API 受理不打开透明；旧版本、换 producer、错误或离房恢复不透明。
- 正常 Stop/Close 和信号退出先恢复占位，再向会话请求回收；新会话才解除暂停。
- 视频状态确认不触发音频 GetStats/设备查询，避免几何更新引入音频统计等待。

## 验证

主机七项通过，总计 16.41 秒：

- video_scene：无效代际、重复路由、整数溢出、非法/超长身份等边界。
- room_video_bridge：实际 Qt ARGB 绘制；无确认/旧确认保持 opaque，当前确认才 alpha=0；
  相同 MID/UID 换 producer 立即 opaque，错误、暂停和新会话版本正确。
- video_viewport：原有实际 alpha/裁剪/代际检查通过。
- client_api：真实 C 调用，新增 ABI/容量/空指针边界、失败输出不变；无视频后端明确 UNSUPPORTED。
- client_api_exports：仅十八个版本化 C 函数导出。
- receive_worker：原有有界任务、取消和实际析构屏障通过。
- session_engine：真实本机 WebSocket 回环，scene 经 Engine/worker 到测试接收器；
  场景错误与音频错误隔离、重复版本拒绝、离房重入新的媒体代际可从 revision=1 开始。

RK 正式 rtc-talk-ui 交叉编译成功；编码规范 163 文件检查及 git diff --check 通过。

## 边界

当前正式 M146 接收器尚未选择 H.264 工厂、注册 NativeVideoSink、实现 SetVideoScene，
video.enabled 仍为 false。GUI 的媒体接收扩展点明确不支持，不伪造 ready。
本轮没有部署新版 GUI、没有真实视频听看验收，不能据此认定视频可播放。
Qt 软件绘制和媒体替身仅验证控制契约；后续仍须实际 SDK 轨道与停流/释放编排，
再用真实房间、正式 GUI、底层 Wayland 合成进行验收。
