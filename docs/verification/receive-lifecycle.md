# 接收生命周期与取消验证

日期：2026-11-10。采集关闭；测试不修改服务器配置或板端系统库/混音器。

## 修复与确定性回归

发现 CloseMedia 直接丢弃待处理 sfu.offer，未向服务端回复取消。服务端可能等待请求超时，而本地已经发起离房。新测试在真实回环 WebSocket 上卡住 Answer，提交 Shutdown：要求立即收到 487、媒体析构尚未完成时不得发送 leave，也不得报告 resources_closed。

旧代码在等待取消应答处失败。修复后先回复 487，再取消本地任务；放行 Answer 后不发送旧成功 SDP，等待媒体析构，再执行 leave/bye/close。测试检查取消的 Join 和 Shutdown 各一个终态、媒体资源释放、远端测试成员清除；没有将测试替身的媒体行为当作 SDK 听音结果。

host-net 的 session_engine/coding_style 均通过；host-net-asan 同样通过（ASan/UBSan，默认泄漏检测）。此轮为针对性回归，没有重复宣称全套或长期稳定性测试。

## 真板三轮初始化与释放

扩展独立集成测试 rtc_live_session_test 的显式 --audio-output 参数；仅 RK SDK 构建支持。生产应用不导入该测试，不生成音源、不录音。认证凭证经 stdin 传入，不进入命令行、报告或磁盘。

运行入口 tests/integration/run-live-session.py，显式 --dev-token，真实服务 `http://47.117.159.193:8080`，板端独立目录 `/tmp/rtc-engine.gINKi2LO`，唯一 uid/房间 `rk-engine-78bed32e5ac049b4b243`。输出使用已确认的 card1 完整身份、双声道、数字增益 0.25。

实际完成 connected → joined/left 三轮 → shutdown → PASS，退出码 0、无操作错误、stderr 为空。每次 Join 检查后端已初始化、无录音、媒体代际依次为 1/2/3；每次 Leave 必须等 resources_closed 才通过。原始非秘密报告保存在忽略目录 build/receive-lifecycle-rk.json。

退出后另行 SSH 只读检查：card1 播放、card0/card1 采集 PCM 均 closed；没有本次测试可执行进程残留，ps 匹配项仅为检查命令自身及 grep。

测试二进制 SHA256：3ba6d181a46b0b856c9ca511279a9d3b7f959b94df07472b3852937f3f7e854b。

这是无远端音源独立房间中的真实 SDK 生命周期测试，不新增 RTP、声学、媒体故障恢复或长稳验收。真实房间听音结论仍以[前次用户确认](engine-audio-receive.md)为准。超时、异常断线、设备故障与更多反复循环仍需扩展，不能据三次循环宣称生产稳定。
