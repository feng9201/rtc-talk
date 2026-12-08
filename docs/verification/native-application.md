# 原生应用、开发认证与真板验证

日期：2026-11-09。用户本轮指定使用 /dev/token；实现保留显式开发认证与明文开关。全部范围仍是会话控制，不涉及采播、视频或 UI 验收。

## 主机

- host-net 全量 19/19 通过；补充启动中停止、候选入房取消、拒绝/断线及到期的 Runtime 边界后，application_host/application_help 再次通过。
- host-net-asan 全量 19/19 通过，包含上述边界、实际应用子进程和默认泄漏检查。预编译日志 SDK 与系统 curl/OpenSSL 不在自有源码插桩范围。
- 69 个自有源文件（含 apps）、29 个头文件独立/重复包含检查通过；git diff --check 通过。

```sh
ctest --test-dir build/host-net --output-on-failure
ctest --test-dir build/host-net-asan --output-on-failure
```

application_host 复用明确的测试协议服务，但实际 exec 构建出的 rtc-talk，不以另一套测试主流程代替入口。覆盖 HTTP/HTTPS 认证、HTTP 302 拒绝、无效/超限响应、取消、未信任 CA 拒绝，以及 WS/WSS 入房后的 SIGINT/SIGTERM。检查 leave/bye、服务端成员清空、正常退出和 stdout/日志不含测试 token。

## RK 板内应用测试

目录：192.168.20.86:/tmp/rtc-native.eB7M6TbU。

报告 build/native-application-rk.json：应用 help、C ABI、配置和 application_host 测试通过，exit=0。报告中的 development authentication failed code=4 来自刻意设置的 HTTP 302 拒绝用例，是预期负例，不是 SDK 初始化失败。

仅上传本次应用、测试、C API 和既有日志 SDK 到独立目录，使用局部 LD_LIBRARY_PATH。未替换系统 curl/OpenSSL、系统服务、混音器或已有业务进程。RK 构建使用工具链 curl 8.6.0，板端现有运行库实际加载执行通过。

## RK 原生应用连接实际服务

报告 build/native-application-live-rk.json，结果 ok=true、exit=0，stderr 为空。

- 服务：http://47.117.159.193:8080，显式开发认证和允许明文。
- 测试 uid/房间：rk-native-89929d1b803a47db，与现有 rk-client 房间隔离。
- 配置：上述目录 live-client.json；日志 live-client.log、live.stdout、live.stderr；本次 PID 记录 live.pid。
- 实际执行目录内 rtc-talk，自行请求 /dev/token，经公开 API 连接和入房。
- 观察到 connecting → joining → joined；仅在核对本次 /proc/PID/exe 等于独立目录应用后发送 SIGTERM。
- 观察到 stopping → stopped，error=0、cleanup=0、transport_closed=1，wait 返回退出码 0。本次应用已退出。

这里的外部服务结论来自真实应用终态；成员清空的直接服务端断言由板内受控 WS/WSS 集成测试提供，没有将外部房间成员列表或实际听音冒充成已观察事实。

原生应用 SHA256：5822fc95afa595312d55d67287a760b989a722324411fb5cedb7ef6ecb9fe861。

C API 共享库 SHA256：445eb8614b6e294fbd61d05aee20b90476cb88ffd8589f9a24703589ca5d379c。

既有日志 SDK SHA256：2728c87e2853aa2f6c204b75d461315494802d65c15322f2556b42914180a707，未修改。

## 剩余范围

正式身份/自动刷新、完整成员与权限事件、自动恢复、真实音频设备/APM、Qt UI、视频、打包/长稳仍未验收。当前 /dev/token 是用户明确指定的开发流程，不当作生产认证准入完成；不能据此声称完整对讲产品已交付。
