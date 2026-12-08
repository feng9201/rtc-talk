# 运行时音量与 GUI 生命周期验证

日期：2026-11-10。采集关闭，仅调整远端音轨数字增益。

## 实现

SetOutputGain 为现有 typed SessionCommand/Action 新成员，复用有界受理/终态、代际、期限和 Shutdown 抢占；新增专用 C API，不扩大既有公开结构。只允许 finite 0–1，已入房才能执行；参数/不支持错误不清空房间，SDK/超时故障沿用清理。

接收 worker 执行命令，SDK signaling 线程更新现有远端 audio source 和未来 OnTrack 的默认增益。Qt 前端只提交一个在途请求，收到成功终态才更新已应用值；失败回退至旧值，不重新连接、不写硬件音量，也不隐式保存配置。

## 软件回归

- 接收 worker：原 owner 线程执行；旧代际和非法值拒绝，满队列仍可关闭，排队音量被取消且不落地。
- 真实回环 Engine：0/1 边界成功，房间状态保持 Joined；非法值拒绝；在途 SetOutputGain 被阻塞时 Shutdown 抢占，命令只产生取消终态，实际析构前不报告释放。
- 实际 C 调用：NaN/越界值立即拒绝，未入房返回状态拒绝，复用原 receipt 容量和导出边界。导出计数为 14；普通旧 submit 结构不承载 gain 参数。
- 普通 receive_worker/session_controller/client_api/client_api_exports/session_engine 与 Qt 窗口针对性回归通过；ASan/UBSan 对上述五项核心/回环测试通过，默认泄漏检测开启。另补 application_host 中前端请求不支持的增益时保持房间的回归，普通及 ASan/UBSan 均通过，不把非致命的调音拒绝当成断线。90 个源文件规范检查通过，主项目 RK rtc-talk-ui 增量构建通过。本轮未重复全套 CTest 或长稳。

## 真板、真实控件与用户听音

旧示例 `/tmp/rtc-qt-demo.YGIAqeAD` 正常退出（exit=0），card0 closed；新示例独立目录 `/tmp/rtc-gain-ui.E4JLe4Sy`，PID 27277，UID rk-gain-ui-E4JLe4Sy，房间 rk-client，显示名 RK UI gain。现有 Qt5/Wayland/SourceHan 字体，card0 完整身份、双声道、初始 25%，采集关闭。

通过真实控件依次执行：自动勾选开发认证 → 入房 → 0% → 保持 30 秒 → 25% → 保持 15 秒 → 离房 → 重入。全过程同一客户端进程，调音期间没有重新入房；后续离房/重入是单独的验证动作。

实际 stdout 记录：

```text
dev-token-checked
joined-via-widgets
gain-applied-0
gain-applied-25
left-via-widgets
rejoined-via-widgets
```

另有 GPU 驱动版本提示行，不作为测试结果。stderr 为 0 字节。用户明确确认：**“静音、恢复及重新入房都正常”**。

用户确认后，匹配 exe 路径向本次 PID 发送 SIGTERM，走 Qt/FrontendSession 的统一关闭。实际 wait 退出码 0，card0 播放和 card0/card1 采集 PCM 均 closed，exe 消失。示例最终返回还检查了会话错误/清理错误及两类资源释放，不能仅凭 QApplication::exec 返回 0 当作干净退出。

| 部署产物 | SHA256 |
|---|---|
| rtc_qt_room_demo | d988b4b63395a141a65556664b1bfb18d2f1c0f7925e467e879a9c03a229ec9d |
| librtc_client_api.so.1.0.0 | e88de9d268caa4af07262df4e2db60cfd0c7a5564f92826e3dd331bb5955ff58 |
| librtc_audio_receive.so.1.0.0 | 41be9408ad23ff1224c4fea60536e356b06fa79409d83fb8d36d97144d8e3203 |

## 边界

本轮没有更改混音器、系统库、服务或私有 SDK，也没有测试采集、双向/APM、视频或长期稳定性。窗口关闭的主机控件测试与板端信号驱动关闭已分别通过，未把系统强杀当成正常回收。SDK/OS 硬阻塞仍需部署 watchdog。运行时音量只属于当前会话，新入房恢复配置值；持久化和多设备策略仍待实现。
