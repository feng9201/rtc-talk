# 原生应用入口

当前已交付原生 rtc-talk，main 只调用进程宿主；真实连接、入房与退出走 SessionRuntime → C API → Engine。可选接收后端已实际播放房间声音并经用户确认；无采集/音视频发送或 Qt 页面，不代表双向语音产品完成。

用户指定使用 /dev/token，因此当前启动模式要求显式 --development-auth。这不是正式身份服务；应用不会在缺少该开关时自行申请开发 token，也没有用户名/密码或 token 命令行参数。

## 构建

```sh
cmake --build build/host-net --target rtc-talk -j4
cmake --build build/rk3576-net --target rtc-talk -j2
```

协议依赖沿用固定 vcpkg 基线；HTTP 使用平台 curl（最低 7.68，要求异步 DNS），主机构建已核对 7.68.0，RK 工具链核对 8.6.0。运行需要对应架构的 librtc_client_api.so.1、既有 librtc_log_adapter.so.1 和平台 OpenSSL/curl/C++ 运行库。真板验证使用已有系统库，没有覆盖系统文件。正式安装包、依赖清单与发布入口尚待 R5 交付。

## 启动参数

```sh
./rtc-talk --config client.json --uid rk-device-01 --room rk-development-01 \
  --display RK --log logs/rtc-talk.log --development-auth
```

配置格式见[配置说明](settings.md)。WSS 是默认要求，证书链/主机名校验开启。现有 HTTP 开发服务需要 WS 配置并额外传 --allow-insecure-development；没有此开关时启动直接拒绝明文配置，不能通过 JSON 字段关闭验证。

示例仅用于指定的开发服务：

```json
{"schema_version":1,"endpoint":"ws://47.117.159.193:8080/talk/v1/ws"}
```

```sh
./rtc-talk --config client.json --uid rk-device-01 --room rk-development-01 \
  --log logs/rtc-talk.log --development-auth --allow-insecure-development
```

每台设备使用唯一 uid，测试使用独立房间。当前认证只申请指定房间的权限，uid/room 各最多 64 字节；按实际服务规则，uid 支持字母、数字、下划线、点、@、短横线，room 不支持 @。不提供重定向、环境代理或禁用 HTTPS 验证的选项。

未配置音频时显示 scope=session-control-only；配置后显示 scope=audio-receive-only，并每秒输出缓存音频状态。禁止输出 token、认证响应、SDP 或异常原文。日志由现有 log-cpp SDK 写入，每文件最多 2 MiB、4 份轮转、队列 2048；日志初始化失败会明确失败启动。

接收构建需将 RTC_WITH_AUDIO_RECEIVE=ON，并指定匹配的 WEBRTC_SOURCE_DIR/WEBRTC_BUILD_DIR；交叉工具链和 vcpkg 沿用批准配置。部署还需同版本 librtc_audio_receive.so.1。输出配置见[配置说明](settings.md)，当前验收见[真实下行](verification/engine-audio-receive.md)。离房及信号关闭等待实际媒体释放，不仅检查 WebSocket；OS/SDK 硬阻塞仍需部署 watchdog。

## 运行与停止

应用依次请求开发凭证、连接、入房并保持运行。请求来源与 WebSocket 使用同一配置服务，认证响应检查 token/uid/exp；请求整体限时 5 秒、连接限时 2 秒、响应体最多 16 KiB。token 仅保存在内存，不写配置或日志。

凭证有效期取服务响应 exp，预留 5 秒余量并转换成单调时钟截止时间。凭证到期后不能用于新连接，但不等于服务端撤销已认证会话，不主动中断正在进行的通话。服务端拒绝、连接故障和用户离房仍按原关闭流程处理；新连接需要重新取得有效凭证，当前不自动续期或重连。

SIGINT/SIGTERM 在正常线程提交同一个 Shutdown。启动中停止、候选入房取消和已入房退出都继续消费受理/终态；清理成功才显示 transport_closed=1。Destroy 仅是兜底，不代替检查退出结果。SIGKILL/崩溃/掉电仍需服务端超时和部署 watchdog，第三方/OS 内部清理不承诺进程硬实时上限。

| 退出码 | 含义 |
|---|---|
| 0 | 正常信号退出、清理成功；认证阶段被正常停止也可为 0 |
| 2 | 参数不完整、重复或不支持 |
| 3 | 配置拒绝，包括未显式允许明文 |
| 4 | 开发认证请求/响应失败 |
| 5 | 会话、认证或退出清理失败 |
| 6 | 信号/HTTP/日志/API 初始化或内部失败 |

## 实际验证

主机/板端同一应用二进制经 HTTP(S) 认证、WS(S) 入房与信号退出已验证；RK 还连接现有开发服务的独立房间并正常退出。记录见[原生应用验证](verification/native-application.md)。UI 仍按[既定架构](ui.md)后续实现，当前入口不替代最终界面或真实双向语音验收。

正式GUI的`--audio-diagnostics`显式启用音频结构化诊断，默认关闭。当前用户暂停声音问题及音频专项检查，部署未传入此开关；开关不改变播放、采集或音量。

## 断线恢复（2026-11-18）

正式GUI的FrontendSession在一次SessionRuntime结束并实际析构后，才允许创建下一次连接。仅网络/超时自动重试，连续失败最多5次，基础退避500ms/1s/2s/4s/8s并加0–20%抖动；持续Running 30秒后重置预算，不能靠短暂入房重置。鉴权、权限、TLS、协议、配置/媒体及清理失败直接结束；手动凭证过期时要求重新提供，开发认证每次重新取/dev/token。

恢复冻结Start时的有效配置，保留设备、canvas、Auto/SFU偏好和最后实际应用的增益。每次尝试增加前端代际，清空成员、统计及旧scene；场景和增益命令携带预期前端代际，拒绝旧事件。公开C ABI不变。Stop/Close取消退避与身份获取，已受理的初始化竞争仍走有界关闭，不能把逻辑取消当作资源已回收。

状态、立即重试及取消通过正式GUI调用前端无关宿主，不在窗口中解析协议。详见ADR020和本轮恢复验证记录。
