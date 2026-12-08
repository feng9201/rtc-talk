# Auto / P2P 实流验证（2026-11-17）

## 范围

仅测试板 192.168.20.86 的 `/tmp` 独立部署；未修改测试服务器或服务端源码。正式 GUI、API、媒体 DSO 使用同批构建。音频专项暂停，采集关闭。

## 已验证

1. 修正 hello 的 H.264 capabilities JSON 为对象数组后，Windows/RK 在 rk-client12 选择 P2P，用户确认共享正常。
2. rk-client14 两人 P2P→第三人加入 SFU：09:58:32.379 开始，.559 空场景 ACK，.569 发送既有 sfu.restartIce，.588 返回，.722 SFU 接管，.825 新场景 ACK。用户确认 SFU 画面正常且 RK 没退出。
3. 切换前 Wayland 最后 buffer 未归还的问题：Hide 退休子 surface，保留帧直至真正 release。独立板端测试 `/tmp/rtc-wayland-retire.KnEtRKFD` 通过 Hide/release/重建/再呈现及预算归零。
4. 1229 摄像头缺失：offer 有 6 路消费者，包括 2 camera、2 screen；旧选择器优先每个 UID 的 screen，未读取成员 camera/screen 状态。关闭共享仍有消费者且 SDP 为 sendonly，故只靠 SDP 不足。修复后协商保留接收槽、按成员状态选显示源，成员变化通过空场景/暂停/更新/恢复事务执行。
5. `/tmp/rtc-camera-visibility.YOjDt8yy` 正式 GUI：10:24:27–30 入站视频流 count=2，包2351→3010，接收帧361→454，解码器2，解码故障0，场景成功。用户确认“正常显示”（大共享与下方1229摄像头）。

## 软件回归

- auto_coordinator 覆盖 offer 在上轮 Answer ACK 后、接管收尾时再次到达；两个 offer 均处理后才 ACK SFU mode，不延长外层 mode 截止时间。
- 覆盖关闭共享不占 camera、camera/screen 状态翻转触发本地源更新，并要求更新时解码暂停。
- 风格检查191文件及 diff whitespace 通过；RK正式GUI构建通过。

## 剩余限制

当前一次真实成功不代表全部 auto 故障、角色、成员快速变化、网络恢复、长期稳定矩阵通过。同 UID camera+screen 仍优先一个显示源；本轮未验收双向音频、音画同步或生产发布。

包校验见板端目录 checksums.json；主机归档 `/tmp/rtc-camera-visibility.tar.gz`。旧部署与日志保留，不混用旧 C++ DSO。


## 10:35 后动态开关回归（先前静态双流通过不覆盖本项）

用户发现关闭1229摄像头会连带关闭01088共享，重新开源慢。旧板端日志显示每次本地变更触发auto.begin→全局空场景→约5秒后auto.active code=9。根因为UpdatePeerTracks仍保留P2P时代最多2条轨道的校验，真实SFU快照6条被拒；Coordinator未处理拒绝，等待事务超时。上轮仅2条轨道的软件测试未覆盖真实规模，属于客户端回归。

修正：本地可见性更新允许同解析器上限64条轨道，并即时处理入队失败；在稳定SFU路径上更新，不创建模式切换/全局空场景/暂停解码。接收端保留未变化的sink，按原producer身份原子更新场景版本；显示worker只隐藏删除或变化的view；Qt保留身份和几何均未变化的窗口，原有尺寸按MID/producer映射保留。

回归覆盖6条轨道实际队列、开关时无模式失效/暂停，以及移除/恢复第二view不隐藏第一view。auto_coordinator、render_worker、room_video_bridge通过；RK正式GUI构建和191文件风格检查通过。

新部署 `/tmp/rtc-isolated-source.ebeEONZ6`，PID18614（操作前核实gui.pid），同房间rk-client14。主机包 `/tmp/rtc-isolated-source.tar.gz`，暂存 `/tmp/rtc-isolated-source-cpcy9ikl`。已真实入房/收流解码，动态开关与实际显示延迟正在等用户复测；尚不能把源码修正当作动态验收通过。auto.sources记录订阅规模、阶段、队列处理耗时。


## 10:51 共享重开导致显示线程关闭：独立来源代际误比较

用户反馈摄像头开启降至2–3秒（仍慢于Windows），但关闭/恢复共享后两路都不显示。日志证明本地source更新10–20ms且两路RTP/MPP仍增长；RenderWorker却已closed、presenter_status=2(kInvalid)。不能把收包/解码正常误判为显示成功。

确认的自有错误：显示slot按route顺序复用，WaylandPresenter::Hide退休surface/epoch，却保留上一来源的decoder generation。摄像头占过共享slot后，原共享以较小的独立decoder generation返回，被SetView的单来源代际校验拒绝，RenderWorker按终态错误关闭全部显示。

测试先复现再修正：板端 `/tmp/rtc-slot-before.025FjlZ1` 原代码失败，验证SetView generation2→Hide→SetView generation1被错误拒绝。修正Hide清除该slot的generation归属，保留递增epoch隔离旧import/frame回调；可见slot内旧generation仍被拒绝。板端 `/tmp/rtc-slot-fixed.UcgtsfKH` 同测试通过，实际NV12 import/commit/release及帧预算归零通过。

新版正式GUI `/tmp/rtc-slot-client.dXVdqlwT` PID20225（操作前核对gui.pid和/proc路径），rk-client14，auto，card0/25%，采集关闭。旧故障GUI按精确路径SIGTERM退出。包 `/tmp/rtc-slot-client.tar.gz`，本地暂存 `/tmp/rtc-slot-client-lhvxjajm`。10:58日志两路入站、解码/呈现增长、场景revision12、presenter_status0，未见新的kInvalid；已发起用户共享反复开关复测，尚待实际屏幕反馈。2–3秒摄像头延迟保持未优化完成，不归咎硬件/服务端。


## 共享恢复与成员退出验收（11:12）

用户已确认上一版共享关闭/恢复后两路画面恢复，但速度仍慢于Windows。随后发现摄像头成员退出时共享短暂关闭再打开，不能把开关验收扩大为退出验收。

退出根因有两层：稳定SFU收到删减消费者的新offer仍调用全局Begin(SFU)，清空场景/暂停全部解码；GUI名单数量变化时删除全部VideoViewport并重建布局。板端旧日志11:01:09.883为3条consumer的新offer→auto.begin→空场景ACK→恢复，与用户现象一致。

修正稳定SFU reoffer原位协商，保留共同source的sink、尺寸与显示面，不创建模式切换；同一owner处理完在途更新后才允许进入P2P切换。GUI按UID保留窗口，只增删对应成员；共享者不变时只更新缩略条，不移动/遮盖共享窗口。成员已就绪而UID不存在时不再视该来源为活跃。

软件回归：SFU消费者删除/恢复不增加暂停次数且无invalidated；真实Qt页面新增/删除摄像头成员时，共享窗口指针、几何、缩略条对象保持。auto_coordinator、room_page、room_video_bridge PASS；RK正式GUI构建、style191及diff通过。

新部署 `/tmp/rtc-member-leave.tEjCR2Lj`，PID22555（操作前核实gui.pid），rk-client14/auto/card0/25%/采集关闭。主机归档 `/tmp/rtc-member-leave.tar.gz`，暂存 `/tmp/rtc-member-leave-xgw43xpv`。11:11多次consumer快照更新operation0、未触发auto.begin，显示status0。用户对“摄像头成员退出后再加入，共享是否连续”答复“都是正常的”。本场景通过；摄像头2–3s启动延迟与完整稳定性矩阵仍未解决。

本轮补充回归：receive_worker PASS；本机真实WebSocket会话 session_engine PASS，覆盖既有auto切换控制链。软件通过不扩展上述用户验收范围。

## 2026-11-17 rk-client15 / rk-client16 增量

> 2026-11-17 本轮更新：用户确认 rk-client15 两人 P2P 共享及第三人加入后 SFU 显示均正常。日志模式接管约459ms，但切换开始至共享 Qt-ready 约6.7秒，首帧延迟仍未解决；期间统计缺失不能解释为网络无包。
> 当前测试板正式 GUI：/tmp/rtc-client16.liMCy13W，PID2274，rk-client16，Auto，card0/25%，采集关闭。18:47:37 RK 独自入房，18:47:48 第二成员加入，p2p.assignment 明确为 offerer，18:47:48.721 P2P 接管完成；已收到共享并解码提交，实际屏幕待用户确认。未修改服务端。角色日志定向 Auto/P2P 测试、193文件风格检查及 RK GUI 构建通过。

rk-client15：17:25:21.636 开始 SFU 切换，17:25:22.095 接管完成；17:25:27.199 完整关键帧进入解码，17:25:28.368 Qt-ready。用户确认功能正常不等于切换首帧耗时通过。当前尚未完成两种角色的全部切换、故障恢复和长稳矩阵。
