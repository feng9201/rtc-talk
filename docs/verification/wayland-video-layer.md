# 底层 Wayland 视频呈现与释放回执

2026-11-10。独立组件 rtc_wayland_video，选项 RTC_WITH_WAYLAND_VIDEO=ON，仅限定 RK ARM64 Linux。类 WaylandPresenter 自身不创建线程，要求所有调用/事件分发/销毁在同一显示 owner 线程；不得直接从 Qt 或 MPP 解码回调操作。

## 实现与约束

- 标准 xdg-shell 根窗口、viewporter、subcompositor、linux-dmabuf，协议 C/头由目标 SDK XML 生成，未复制旧业务的二进制或私有日志依赖。
- 沿用 sbdc 的 BSP Weston 标题约定 `flags=-stay-on-top|stay-on-bottom`；这是平台约定，不是通用 XDG 协议的置底保证。窗口及子 surface 使用空 input region，不接管鼠标输入。
- 单输出 canvas、最多 4 个可见区域。当前只接受完全在 canvas 内的矩形；局部裁剪交由后续 GUI 桥接隐藏/正确计算，不压缩整帧去冒充裁剪。
- 视频保持 NV12 DMA-BUF；只为不变的黑色根背景使用 1×1 SHM，不把动态图像塞进 SHM。按 FrameDescription 的真实 stride/offset 导入。
- 异步 buffer create，失败时不 attach；一个导入任务在途、最多 8 个 committed 帧及 8 个提交 sync。每帧保留 shared_ptr 租约到 wl_buffer.release。
- 每视图提供 rect、generation、epoch、visible、committed；重复相同几何为幂等，不使已提交状态反复失效。旧 epoch 的异步导入或 sync 不可把新位置标成 ready。隐藏立即清掉 committed 状态并撤下 buffer。
- `committed` 仅代表服务端处理了导入/提交，并非物理屏幕已显示。Qt 开透明区域还必须核对当前视图几何/代际；视觉效果需要实际正式 GUI 验收。
- Close 在停止生产者、恢复 Qt 占位后调用，撤下子 surface 并等待释放，至多等 500ms。超时不报告成功排空。异常析构前必须停解码器，断开连接后才丢客户端残余租约，不让旧解码池继续覆写在途存储。

## 首次失败及实际原因

首次设备测试在创建窗口前返回 kUnsupported。只读 wayland-info 确认核心协议齐全，Weston 发布：

```
wl_compositor v5
wl_subcompositor v1
wp_viewporter v1
zwp_linux_dmabuf_v1 v3
xdg_wm_base v5
NV12: SAMSUNG_16_16_TILE, INVALID (implicit)
```

代码最初只接受显式 LINEAR modifier，未接受已公布的 INVALID/隐式布局。改为使用公布的隐式 modifier；不伪造 LINEAR 支持、不启用 Samsung tiled 格式、不修改 MPP、Weston 或系统配置。MPP 帧本身仍严格为线性 NV12。

## 真板证据

1. `/tmp/rtc-wayland-check.VxMKEsiH`：真实 MPP 单帧 → NV12 import → commit sync → wl_buffer.release，输出 PASS，退出 0。
2. `/tmp/rtc-video-chain.Vxq934eT`：当前 M146 decoder factory → MPP → native VideoFrameBuffer → 同一呈现器 → commit ack/release，输出 PASS，退出 0。RTP timestamp=12345，320×240。
3. 增加逐视图 committed 状态与幂等几何检查后，最新版 `/tmp/rtc-wayland-check.myF79e2f` 再次 PASS、退出 0；Hide 后 committed=false，Close 后 submitted=1、released=1、inflight=0、importing=0，全部帧租约归还，预算回到 0。

本轮没有重启 Qt 客户端或操作音频。测试仅短暂创建自己的视频底层窗口，结束后销毁。输入是已有合成蓝色单帧 fixture，不是真实房间的视频；没有用协议回执声称画面已经可见。自有代码规范检查通过（147 文件）。

## 仍待接线/验收

正式 PeerConnection 的 H.264 接收仍未开放。还需真实 track/UID 绑定、帧出口/有界显示宿主、Qt 视图几何投递及 ready 状态回执。尚无真实房间 RTP → GUI 视频的证据，也未完成多输出、热插拔/Weston 重启、超时故障注入或音画同步验收。
