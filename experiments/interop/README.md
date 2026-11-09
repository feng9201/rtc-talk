# 信令/音频互通诊断实验（非产品）

原Probe保留为诊断与迁移参考，不得作为新Engine、正式登录、Qt后端或发行入口。
本目录独立构建，正式产品构建图没有rtc-cli/rtc_media_worker/rtc_audio这些实验targets。
已知SIGTERM不主动leave/bye、缺恢复/产品API、SDK回收可能阻塞，不能以改名宣称修复。

在本目录、已设置VCPKG_ROOT后：

```bash
cmake --preset host
cmake --build --preset host
ctest --preset host
```

ARM64诊断另设置RK3576_HOST、WEBRTC_SOURCE_DIR、WEBRTC_BUILD_DIR：

```bash
cmake --preset rk3576-dev
cmake --build --preset rk3576-dev
```

依赖先由根目录构建脚本安装。RK依赖位于根build/rk3576-net/vcpkg_installed；
实验产物位于根build/experiments/interop-rk3576，根组件测试在其client-components子目录。
RTC_ENABLE_TEST_AUDIO仅本实验preset显式启用；真实板端测试必须指定实际ALSA设备，不使用fake参数。
已验证输出card1需48kHz双声道；输入仍未确认，详见[硬件事实](../../docs/hardware-audio.md)。
凭证只stdin，密码来自环境变量；不提交core/录音/Token，不覆盖系统库或修改混音器。
板测脚本仅部署独立/tmp并保留证据；运行前明确房间、设备、时长和音量。
