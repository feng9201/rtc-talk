# 会话 C ABI 与进程退出验证

日期：2026-11-09。范围为组件、真实回环 WS/WSS 和真板进程退出；未新增外部业务房间或双向听音验收。

## 主机

```sh
cmake --build build/host-net -j4
cmake --build build/host-net-asan -j2
ctest --test-dir build/host-net --output-on-failure
ctest --test-dir build/host-net-asan --output-on-failure
```

两套全量结果各 17/17；随后新增真实信号测试，再次针对 session_engine 在普通与 sanitizer 配置运行通过，耗时分别约 5.45s、6.16s。默认泄漏检查开启，预编译日志 SDK 不在插桩范围。最终规范检查 61 个源文件、25 个头文件独立/重复包含通过。

新增 C 测试由 C 编译器编译、C 链接器链接，不以 C++ 测试替代 C ABI 兼容检查。覆盖 NULL/版本/结构大小、扩展输出尾部不被覆盖、字符串长度/NUL/保留字段、坏 token、受理队列满、Shutdown 保留与复用、receipt 消费、终态和销毁。

实际 TLS 服务核对 Authorization、能力声明和非策略修改的入房，验证入退房、真实 leave/bye、结果背压、取消后结果缓存、并发 receipt、析构时离房及资源回收。共享库导出检查只允许十个 rtc_client_v1_* 函数和 RTC_CLIENT_1 版本标记。

信号测试 exec 独立子进程，先创建信号源再创建 Engine。父进程等到子进程公开 API 实际 WSS 入房完成，再分别发送 SIGTERM/SIGINT。核对正常退出码、服务端收到 room.leave/session.bye、成员清空；不只检查 socket 关闭。信号只发给测试自己创建的子进程。

测试开发时修正了两处自有集成问题：等待辅助函数原先会在成功后重复调用消费型 predicate，导致 receipt 第二次读取返回 NOT_FOUND；现改为成功后立即返回。RK 最终消费者链接新增共享库时，需要显式传递既有日志 SDK 的 -rpath-link 目录；已在自有 CMake 接口修正，未修改日志库/SDK。

## RK 板

部署目录：192.168.20.86:/tmp/rtc-client-api.Hpfj8Jl7。只部署本次二进制、API 共享库和既有日志 SDK，使用进程局部 LD_LIBRARY_PATH；未改系统库、服务、混音器或现有业务进程。

| 记录 | 结果 |
|---|---|
| build/client-api-rk.json | C 调用测试、真实板内 WS/WSS 集成测试各 PASS，exit=0，无 stderr |
| build/client-signal-rk.json | 包含真实 SIGINT/SIGTERM 子进程的集成测试 PASS，exit=0，无 stderr |

API 共享库 SHA256：0248283d46253a1a2444a750578722ea9c5db4e6e0f3af4f7ea5ae974eade1ed。

C 调用测试 SHA256：de1f84efa1f36c7b5e4ea3197b3dedc02157043a01f8598a94600ceda830df90。

包含信号测试的会话二进制（板端名称 rtc_signal_session_test）SHA256：efd5bd8486aae3ec6a4c694746b3ffc692c4782678cc77b4c309080086724ce8。

## 边界

这些程序是产品组件的集成测试，不是产品 CLI。正式入口/Qt 尚未装配，不能称 R1 或产品已完成。信号源要求主线程在任何工作线程启动前安装并在工作线程停止后销毁；SIGKILL、崩溃或掉电无法保证 bye。Destroy 的 OK 只表示句柄销毁完成，远端清理结论必须读取 Shutdown 的 error/cleanup_error/transport_closed，不能从 Destroy 推断。

未验收正式身份服务、自动恢复、麦克风、扬声器、AEC、视频、UI、打包或长稳。
