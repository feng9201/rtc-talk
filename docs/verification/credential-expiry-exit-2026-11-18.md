# 2026-11-18 自动离房排查

现场保留：测试板 /tmp/rtc-resize.wPTyzIep，GUI PID15539仍存活，未重启、未重新入房、未修改服务端。

## 日志事实

以下使用板端日志原始时间，不重新解释为UTC：

- 2026-11-17 20:12:08.620：join.mode=sfu；20:12:08.700成员3。
- 21:11:58.763：session.ping成功，耗时18ms。
- 21:12:03.086：RK主动发送room.leave；21:12:03.109成功。
- 21:12:03.110：RK主动发送session.bye；21:12:03.128成功。
- 21:12:03.145：WebSocket正常关闭，code1000。
- 次日检查GUI进程仍存活，没有exit.code。不是进程崩溃，也没有服务端先断开连接的日志。

## 代码对应原因

DevelopmentIdentity固定请求/dev/token的ttl=3600；解析exp时把有效期提前5秒。SessionRuntime::Tick在credential_deadline到达时记录UNAUTHORIZED并RequestStop，进而发送SHUTDOWN/room.leave/session.bye。入房到退出约3595秒，与3600秒减5秒相符。此处把用于认证的凭证有效期直接作为已建立会话的强制终止时间，RK没有配套续凭证策略；这是客户端现有策略造成的自动离房。

本次没有独立credential-expired事件，现有判断依据为准确时序、正常主动退出链和代码条件；应补充明确终止原因日志，避免以后靠间隔反推。

Windows的/dev/token请求没有显式ttl参数，该gateway文件没有按Token exp定时主动离房的对应逻辑。只读服务端源码显示WebSocket建立时验证Token；本次未访问或修改测试服务器，未据此泛化所有部署策略。

后续应明确已认证会话的有效期语义，凭证过期仅阻止新认证还是终止现有会话；按现有协议与Windows行为对齐。若服务端要求持续授权，应提供明确刷新/失效协议，而不是单方面延长TTL掩盖。先补充终止原因与到期边界测试，不把一小时主动离房当成长稳通过。

## 修复与验证

已删除SessionRuntime独立的credential_deadline强制停止逻辑，Start与TokenCache有效期验证保持不变；/dev/token TTL仍3600。真实回环WS/WSS application-tests通过，覆盖：过期凭证Start被拒绝；有效凭证建立并入房后跨越到期点仍Running、房间成员保留且未发送leave/bye；过期凭证不能创建第二会话；主动RequestStop后正常leave/bye及成员清理。settings凭证缓存回归通过，RK正式GUI构建及193文件风格检查通过。

修复包/tmp/rtc-token-lifetime.tar.gz，暂存/tmp/rtc-token-lifetime-uput1qcd，已启动到测试板/tmp/rtc-token-lifetime.xfcUxME6，沿用rk-client16、Auto、card0/25%、采集关闭。后续日志读取被用户拒绝，随后用户要求直接继续开发，未重试；因此本版实际入房及跨一小时真实运行尚未确认，不标长稳验收完成。原故障日志留在/tmp/rtc-resize.wPTyzIep。
