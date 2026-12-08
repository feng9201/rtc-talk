# 严格P2P正式入口验证

日期：2026-11-12；对应R2-C，R2-D实流尚未验收。

## 实现

- application中的单一P2pReceiveAvailable()函数提供编译能力；API/Frontend/GUI均调用同一实现。带WebRTC接收后端为true，主机无后端为false。
- 仅P2P须有播放profile与接收工厂；Frontend认证前拒绝不支持/缺profile配置，C API对应UNSUPPORTED/CONFIGURATION，不创建残留句柄。
- 修复创建后立即查询能力仍为默认false的初始化竞态；getter即时填充静态构建能力，不依赖首次Publish。
- 正式GUI按能力启用仅P2P；auto仍走SFU，严格冲突显示明确文字。C结构及20个导出不变。

## 软件与板端契约证据

- 主机qt_window、client_api、client_api_exports：3/3通过（1.06秒）。session_engine真实本机WS回归通过（22.64秒）。能力getter修正后client_api及exports再次2/2通过。
- RK正式GUI及rtc_client_api_test构建成功。日志：/tmp/rtc-p2p-public-rk-final-build.log；主机最终构建：/tmp/rtc-p2p-public-host-capability-build.log。
- getter修正后最终风格186文件及git diff --check通过。
- 板端首次API测试暴露mode.p2p_supported初始化错误，退出134；修正后同一契约测试PASS。是本项目状态初始化缺陷，不是私有库问题。

## 部署及实际状态

- 新独立目录/tmp/rtc-p2p-gui.VOhWhtM8，配置仅P2P、rk-p2p、uid rk3576-p2p；card0完整设备身份，25%，采集关闭。不改系统库/服务，旧/tmp/rtc-context-gui.774LFk7G保留。
- 修正包完成上传/解包，板端API测试PASS后正式GUI启动命令已提交。随后读取日志的工具请求被用户拒绝，未取得本轮GUI进程存活、实际入房、视频包、MPP输出或呈现证据；不能记录为启动/媒体验收成功。
- 用户随后反馈“未看到windows端进入房间，我自己先排查一下”。跨端联调暂停，未重启或继续入房测试，等待用户排查反馈。声音、麦克风专项继续暂停。

## 下一步

用户确认Windows可入房后，恢复正式GUI两角色P2P单源H.264验收，先核对控制入房/模式，再核对收包→解码→呈现及源启停/退出回收。远端inactive/recvonly转发送仍需另行SDP重协商；自动P2P与P2P→SFU接管仍属R3，未实现。


## 2026-11-16 rk-client12复现与Windows对照（未解决）

用户恢复联调，Windows已以P2P进入rk-client12。新正式GUI目录/tmp/rtc-p2p-rkclient12.zcckim7z，沿用严格P2P、card0/25%、采集关闭。实际响应日志：join.mode state=sfu、count=1、ok=false（无p2p分配），随后join.invalid code=16，RK发room.leave/session.bye并关闭连接。控制入房请求成功不等于本地验收成功；尚未到SDP/ICE/视频阶段。

新增安全固定字段诊断join.mode、join.invalid、session.failed；后续补hello.capability与join.policy，避免输出Token/SDP/ICE凭据。日志label只允许少于两个点，诊断事件遵守此规则，不修改私有日志库。

Windows源码对照：libs/engine/src/session_controller.cpp接受room.join返回的SFU并MarkJoined；libs/engine/src/media_orchestrator.cpp处理后续room.mediaMode。Windows的p2p配置为入房策略偏好，不能直接等同本项目此前ADR015的严格不回退规则。另一个差异是Windows创建策略同时传talk_mode，RK目前只传media_mode；已有房间的join策略不覆盖主持人策略。

服务端mode-policy.ts要求两人、双方caps.p2p、free且非stickySfu才分配P2P。room-mode.ts中P2P结束的部分路径会保留stickySfu；该源码机制不能替代本轮服务端运行证据，尚未确定本轮返回SFU究竟由哪个条件触发。用户已验证两Windows能P2P，不能据一次SFU响应认定服务端配置错误。

当前等待用户确认rk-client12只留一台Windows后，部署已构建的能力/策略诊断库复现；不在三人房间声称测P2P。实际根因/修复及Windows实流仍未闭环。构建日志/tmp/rtc-p2p-windows-compare-rk.log。
