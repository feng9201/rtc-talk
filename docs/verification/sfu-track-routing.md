# SFU 轨道身份契约（2026-11-10）

已实现 Engine 对真实 sfu.offer.consumers/closed 的有界、全有或全无校验，
以及 MID/UID/producer/consumer/source 随同 Answer job 传入媒体 owner 线程。
参考服务端仅只读核对，未修改服务端。

验证证据：

- remote_tracks：通过。覆盖字段缺失、重复 MID/producer/consumer、类型与来源、
  active/closed 冲突、MID 复用换成员、空快照、非法控制字符和标识长度。
- receive_worker：通过。验证媒体线程收到协商携带的完整强类型轨道身份，
  原有队列容量、代际隔离及关闭析构屏障继续通过。
- session_engine：通过，14.96 秒。本机真实 WebSocket 回环 offer 经 Engine、
  有界 worker 抵达接收适配器，MID/UID/screen 来源准确；原有入退房、取消、
  错误和退出流程通过。媒体 SDK 使用测试替身，不代表真实视频测试。
- RK rtc_audio_receive、rtc_engine 交叉编译通过；未重新构建或改动 SDK。
- 编码规范检查 151 文件通过，git diff --check 通过。

未完成：正式 SDK 视频 sink、渲染线程、GUI 几何和逐视图呈现回执接线。
现有音频适配器的 AnswerWithTracks 默认委托原 Answer，视频仍被拒绝；
这一步不代表真实房间视频可以播放，没有部署新版 GUI 或请求用户验收视频。
