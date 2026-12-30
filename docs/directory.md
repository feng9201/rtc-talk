# 真实目录与目标模块

仓库根就是客户端根工程，不再套一层 client/ 或携带 server/。

| 当前目录 | 当前内容/限制 |
|---|---|
| include/rtc_client、libs/domain、libs/video | 保留状态机、操作登记、关麦 gate、帧布局/租约/预算组件 |
| include/rtc_client/application、libs/application | 强类型会话契约、SessionController、SessionPort 与缓存凭证接口 |
| include/rtc_client/engine、libs/engine | 单线程 SessionEngine、有界提交/结果、WS/RPC/心跳及接收 worker 编排；SDK 不进入控制线程 |
| include/rtc_client/client_api.h、libs/client_api | 版本化会话 C ABI、明确导出范围和独立共享库 |
| include/rtc_client/platform、libs/platform/linux | Linux 信号源；主线程在其他工作线程启动前安装 |
| apps/rtc-talk、libs/application/process_host.cpp | 薄 main、参数/配置/日志/身份/信号装配；不编写远端协议或媒体逻辑 |
| include/rtc_client/client_gateway、libs/client_gateway | 前端无关的会话工作流，消费 C API 受理/终态，处理连接入房、有效凭证准入与退出。release_guard.h 为独立进程提供最终销毁超时保护 |
| include/rtc_client/frontend、libs/frontend | UI 前端宿主：有界启动、后台认证/Runtime 所有权、停止/关闭保留及非秘密快照 |
| include/rtc_client/ui、libs/ui、apps/rtc-talk-ui | Qt Widgets workspace 页面、KeyboardApplication 虚拟键盘、状态/动作宿主与薄入口；不直接调用信令或媒体 SDK |
| include/rtc_client/identity、libs/identity | 通用凭证值与显式 /dev/token HTTP(S) 适配器，不依赖 Node |
| include/rtc_client/media、libs/media | 类型化接收契约、有界 owner-thread worker、精确输出选择、禁止采集的 ADM 视图、独立 M146 DSO；已接 Engine/SFU |
| libs/protocol、libs/signaling、libs/logging | 协议/RPC/WS/WSS/日志适配组件，不等于完整会话控制器 |
| cmake、scripts | 客户端依赖、工具链、组件构建检查；无服务端部署脚本 |
| third_party/log-cpp、adapters/log-cpp | 受控日志 SDK、manifest、许可及自有封装；无私有源码 |
| third_party/pinyin | 受控 AOSP 拼音引擎、许可与来源哈希；不携带系统词库 |
| tests/unit、tests/integration | 正常产品组件测试，必须继续维护 |
| docs、plan | 客户端要求、架构、协议契约、事实和分阶段验收 |
| experiments/interop | 原型 CLI/媒体 worker、SDK/audio probes；独立 CMake，不是产品 |
| build | 忽略目录，产品和 experiments 使用不同 binaryDir |

下一步补全 Qt 板端交互验收、实时音量和后续页面，后续落地 libs/platform/rk。尚未交付的部分不创建空壳
目录或 stub target 冒充实现。libs/application 将继续扩展实际控制器，新 Engine 不能直接导入实验 Probe。

协议依赖固定 vcpkg baseline/triplet；OpenSSL/curl 使用受控平台 SDK/系统开发包，由 CMake 核对版本和目标架构，不引用其他业务的构建产物。当前主机 curl 7.68.0、RK 工具链 curl 8.6.0，真板实际加载现有运行库验证通过。
UI/gateway 只依赖公共 API；Engine 依赖 ports；platform/adapter 实现 ports。
产品 CMake 不得 add_subdirectory(experiments)；实验可单向复用客户端组件，不能反向依赖。


视频增量实际文件：include/rtc_client/media/video_receive.h、libs/media/video_receive.cpp
定义并校验场景/状态；libs/ui/room_video_bridge.* 投递正式页面几何并控制 alpha；
C API 在既有 client_api.h/.cpp 增量定义，旧 ABI 结构保持不变。

## 共享媒体宿主增量

`libs/media/webrtc_media_host.{h,cpp}`是接收DSO内部的设备/线程/工厂/视频资源拥有者；`webrtc_receiver.cpp`保留路径协商。
`include/rtc_client/media/audio_path_gate.h`为不依赖SDK的路径门控，供宿主使用。
`tests/unit/audio_path_gate_test.cpp`验证准入/接管/静音/迟到ID；`tests/integration/media_host_device_test.cpp`为显式运行的RK资源测试，不在默认测试或产品安装中启动。

`include/rtc_client/media/media_context.h`及`libs/media/media_context.cpp`管理同宿主内的路径；路径生命周期任务复用ReceiveWorker。
`tests/unit/media_context_test.cpp`覆盖故障交接与队列；设计详见[ADR016](adr/016-media-context-and-scene-ownership.md)。

P2P增量：`application/p2p_session.{h,cpp}`为角色/会话隔离组件；`media/peer_negotiation.{h,cpp}`为有界SDP/ICE值与回调队列。
`tests/unit/p2p_session_test.cpp`为软件故障/边界测试，`tests/integration/p2p_backend_device_test.cpp`为显式RK真实SDP/ICE测试，均非Demo或产品UI。

`libs/engine/p2p_coordinator.{h,cpp}`承接房间P2P协议/owner任务编排；`talk_session_port`负责适配及统一收尾。
`tests/unit/p2p_coordinator_test.cpp`和`p2p_backend_fixture.h`验证背压/隔离/边界；`session_engine_test.cpp`补充真实回环WS两角色、单人等待及冲突退出。


2026-11-17实际增量：libs/engine/auto_coordinator.{h,cpp}（auto事务）；include/rtc_client/media/video_decode_gate.h（SSRC活动路径/解码排空）；tests/unit/auto_backend_fixture.h与auto_coordinator_test.cpp（媒体替身/重复切换/失败回退）；现有session_engine_test.cpp增加真实WS双角色auto循环。SDK后端、C API/gateway/frontend/正式GUI已接通，未把实验或Node工程引入客户端。

设备设置视图位于 libs/ui/device_settings.h/.cpp，通过现有ConnectionEditor/PlaybackSelector及FrontendSnapshot工作，不新增媒体/IO所有者；对应真实Widgets回归 tests/integration/device_settings_test.cpp。

## 2026-12-09采集组件

- include/rtc_client/media/audio_capture.h、libs/audio/：无WebRTC依赖的原生采集与格式转换。
- libs/media/capture_device.*：公开ADM接口桥接、默认发送门控。
- libs/ui/capture_projection.*：区分配置、实际采集与发送状态的只读投影。
- third_party/miniaudio/：固定开源版本及来源/hash/许可证，不使用其他工程build产物。
- tests/integration/audio_capture_device_test.cpp、capture_host_device_test.cpp：真实本地PCM/SDK桥接/停启回收，无入房或播放。
