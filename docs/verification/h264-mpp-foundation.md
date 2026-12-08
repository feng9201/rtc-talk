# H.264 / MPP / Qt 透明区域验证

日期：2026-11-10。

## 软件范围

- Annex-B 检查器：三/四字节前缀、NAL 范围、SPS/PPS/IDR/VCL 标记，空/截断/非法 NAL/FU 载荷拒绝，4 MiB 和 128 NAL 上限；失败不返回部分范围。
- Qt VideoViewport：实际 ARGB 渲染验证占位不透明→视频区域 alpha=0→故障恢复不透明，相邻不透明面板不被清除；验证全局裁剪、隐藏及旧代际呈现请求拒绝。
- 这些测试只证明对应组件行为，不证明真实 Wayland/BSP 合成显示。

## 真板 MPP

`RTC_WITH_MPP_H264=ON` 下使用目标 SDK 的公开 Rockchip MPP C 接口。MPP C 头以 SYSTEM 引入，保留自有代码 -Wall/-Wextra/-Wpedantic/-Werror；调用 mpp_buffer_group_get 公开函数，避免其 C 可变参数便利宏在 C++17 中的空参数警告。不修改 SDK 文件。

显式设备测试 rtc_mpp_h264_device_test 部署 `/tmp/rtc-mpp-check.gO4xKmzC`，输出：

```
MPP decoded 320x240 NV12 stride=448 rows=240 bytes=215040 fd retained after context shutdown
PASS
```

进程退出 0。检查真实 H.264 输入的 SPS/PPS/IDR、真实 MPP 出帧、NV12 布局、RTP timestamp 回传、解码上下文关闭后 fd 仍有效/预算仍保留，以及最后帧归还后预算回到 0。未启动渲染、音频、网络会话或采集。

输入是本机已有 x264 生成的单帧蓝色测试访问单元，不是真实房间媒体，也不是视频显示验收。生成器为 scripts/generate-h264-fixture.c，显式依赖主机已有 libx264，不是客户端运行依赖。输出留在忽略的 build 目录。本机 ffmpeg 缺少 libfdk-aac.so.1，因此未修系统或伪造库软链接，直接用既有 x264 生成测试数据。

复现：

```
cc -O2 scripts/generate-h264-fixture.c -lx264 -o build/generate-h264-fixture
build/generate-h264-fixture build/mpp-h264-one-frame.h264
cmake --build build/rk3576-net --target rtc_mpp_h264_device_test -j2
# 在 RK 上显式运行测试，传入所生成的完整单帧 Annex-B 文件
```

真实 H.264 房间接收、MPP 解码工厂注册、底层视频显示和 wl_buffer.release 端到端回收尚待集成验证。
