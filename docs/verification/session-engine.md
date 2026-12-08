# 会话 Engine 验证记录

日期：2026-11-09。范围仅为会话控制，不代表媒体、界面或生产发布验收。

## 本机构建及回归

```sh
cmake --build build/host-net -j4
cmake --build build/host-net-asan -j2
ctest --test-dir build/host-net --output-on-failure
ctest --test-dir build/host-net-asan --output-on-failure
```

两组均 13/13 通过；ASan/UBSan 保留默认泄漏检查，预编译日志 SDK 不在插桩范围。
回环测试覆盖 WS/WSS、凭证/畸形 hello、心跳、取消后迟到应答、通知顺序、析构退出、断线、bye 超时、并发提交及结果背压。

## 开发服务与真板

显式测试入口为 tests/integration/live_session_test.cpp，EXCLUDE_FROM_ALL，不安装、不自动连接外部服务。辅助脚本仅在显式 --dev-token 时申请开发测试凭证，通过 stdin 传递，不放入参数或报告。生产 Engine 只接收注入的缓存凭证。

- 开发服务：http://47.117.159.193:8080；仅测试显式允许 ws。
- 主机报告：build/live-session-host.json，连接、三轮入退房、Shutdown 成功。
- RK3576：192.168.20.86，AArch64 交叉构建；最终报告 build/live-session-rk-fixed.json，exit=0、无操作错误。
- 独立测试用户/房间：rk-engine-2257fe04040445cb9314。
- 板端独立目录：/tmp/rtc-engine.wJPh436A。
- 板端测试客户端 SHA256：833b917ccd57bae9b504e1784898bff99b034927dfe38b832d6253c6da79f42d。

只上传测试客户端和既有日志 SDK 到独立 /tmp 目录；没有修改服务端、系统服务、系统库、混音器或既有客户端进程。测试目录保留用于复查。房间成员退出依赖真实 leave/bye 协议，不把裸断开等同服务端成员已清理。

## 真实发现与回归

首次板测入退房正常，但 Shutdown 返回网络错误。服务端 bye 应答与正常关闭帧可能紧邻到达：封装重复调用已 closing 的底层连接 close，产生 invalid_state 并错误中止握手。

回归服务器将 bye 成功应答和关闭帧放在一次 TCP 写入中，修复前本机稳定失败；记录 build/ws-close-race-before.log。修复后本机全量回归及上述真板测试通过。修复保留原关闭截止时间，重复 close 不重新计时，只有 open 状态才发起底层 close。

## 未验收范围

未测试真实双向听音、AEC、视频解码渲染、Qt UI、自动恢复、正式身份服务或长稳。当前 Engine 不发布音视频能力。薄产品 CLI、SIGTERM 接线、公开 C ABI 和完整配置流程仍待实现；不能据此认定 R1 或产品完成。
