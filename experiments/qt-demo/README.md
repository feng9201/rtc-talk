# 独立 Qt 自动入房示例

用户明确要求：自动勾选 /dev/token 并进入对讲房间。此工程只驱动真实产品窗口的复选框与入房按钮，不复制认证/会话/媒体逻辑。产品 CMake 不导入本目录。

独立 CMake 入口，使用批准的 vcpkg/交叉工具链、目标 Qt 和 WebRTC SDK；RK 需 RTC_WITH_AUDIO_RECEIVE=ON。不要使用产品 build 目录作为此示例的 binaryDir。

```sh
./rtc_qt_room_demo --config client.json --uid unique-device --room rk-client \
  --display 'RK UI demo' --log demo.log --allow-insecure-development
```

启动参数不传 --development-auth 时，窗口最初未勾选；示例通过 QTest 实际点击复选框和入房按钮。HTTP/WS 明文必须显式授权，WSS 不关闭证书验证。成功只报告 joined-via-widgets 并保存自己窗口的 joined.png，不冒充用户听音；窗口继续运行，可点击离房或关闭，SIGTERM 走同一关闭流程。未入房超过 30 秒或失败时请求正常关闭；SDK/OS 硬阻塞限制仍需外部 watchdog。

可选 --exercise-gain：入房 5 秒后通过真实控件应用 0%，收到成功终态后保持 30 秒，再应用 25%；输出 gain-applied-0 / gain-applied-25。--exercise-lifecycle 额外在恢复 15 秒后点击离房，确认资源释放，再点击入房，输出 left-via-widgets / rejoined-via-widgets。运行时调音本身不会断开会话，额外离房是明确测试步骤。主项目不包含这些定时动作。
