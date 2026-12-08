# 原生帧出口与渲染线程（2026-11-10）

实现：RenderWorker、WaylandRenderPort、M146 NativeVideoSink。
生产代码位于 libs/video 和 libs/media；没有增加 Demo 页面或修改系统服务。

## 已验证

- 主机 render_worker 测试通过：显示接口及实际析构位于专用线程；每视图 latest
  邮箱覆盖后旧租约立即释放；错误 UID/producer/revision 不进入显示；MID/tile
  复用后的旧回调拒绝；保留关闭请求；真实析构尚阻塞时不发布 closed；排空
  timeout 保留为失败。测试使用接口替身，不代表设备呈现。
- RK rtc_video_chain_device_test 构建通过。
- 真板 /tmp/rtc-render-owner.dee5pxXf 测试退出 0：当前 M146 decoder factory →
  MPP → NativeVideoSink → RenderWorker → Wayland 生产 port → buffer 导入和
  commit sync → Close 排空 → 实际显示线程析构。submitted/released=1、inflight=0，
  关闭后回调被拒绝，最后预算归零。
- 本次特意使用会话 generation=7，与工厂解码池代际分离，验证二者不必相等。
- 首次测试创建时用 1、场景用 7，触发测试自身的 SetScene 拒绝断言；修正测试
  代际后复验通过。这不是 SDK/MPP 错误，没有改动或重编 SDK。

输入仍是 320×240 合成 H.264 单帧。没有接收真实房间视频，没有打开正式 GUI
透明区域，不能用协议回执认定画面可见、音画同步或完整视频功能通过。
没有操作现有客户端音频、录音、混音器或系统库。

## 未接线

正式 PeerConnection 的视频工厂选择、按 SFU mapping 挂接/移除 track sink，
以及 UI→应用→Engine→media 的场景投递和逐视图回执，尚待实现。
正式视频仍拒绝，不能请求用户验收真实房间视频。
