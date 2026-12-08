# RK3576 客户端一期开发计划

> 日期：2026-11-06。状态：计划已编写，实施与验收尚未完成。
> 一期范围：RK3576 / Buildroot / Qt5 Widgets / 纯音频对讲。
> 本文为 RK 端后续开发的统一执行计划；原 C0～C7 计划保留为历史依据，不再作为当前排期。
> 本次仅编写计划，不实施主线合并、客户端改造、媒体测试或正式部署。

## 1. 目标、范围与权威来源

### 1.1 一期目标

在现有 RK 客户端上增量收口，交付可以通过 Qt 界面操作、与 Windows 客户端互通的纯音频对讲版本：

- 认证连接、入退房、成员与角色、默认静音、开关麦、收听静音、播放音量。
- free / ptt / moderated 三种对讲模式，PTT 排队、超时收回及主持人管理。
- 双人 P2P、多人 SFU、P2P 失败回退、第三人加入时切换与单路播放。
- 现有 `call.*` 呼叫能力收口：呼叫、振铃、接听、拒接、取消、挂断、超时。
- 音频设备枚举与选择、会议中切换、设备错误处理、真实声卡与软件 AEC 验证。
- 断线恢复、TURN 凭证刷新、ICE restart、质量统计、脱敏诊断及可重现测试包。

### 1.2 明确不在一期

- 摄像头、视频接收、屏幕共享、H.264/H.265 编解码、MPP、RGA、视频窗口及视频性能优化。
- 录音、录制、转写、GB28181、Simulcast、多节点媒体调度。
- 系统网络、mixer、显示服务改造，现有 NVR 业务接入，持久安装和开机自启。
- 正式认证服务、正式 WSS 证书部署、自动升级和生产发布认证。

`sbdc` 中的 MPP 解码、Wayland 渲染仅作为二期参考；不得为“预留视频”引入其解码器、播放器或硬件依赖。软件 AEC3 为一期基线，硬件 AEC 不作为默认能力或完成前提。

### 1.3 依据与冲突处理

1. 本次会话中用户最新确认的范围和设备信息优先。
2. 服务端契约查 [talk-protocol.md](./talk-protocol.md)、[开发计划](./rtc-server-dev-plan.md)、[实现与排障记录](./wiki.md)，并与实际服务端 revision 的代码/集成用例交叉核对。
3. Windows 端参考 [当前执行计划](../../../rtc-win/rtc-talk/plan/gap-driven-development-plan.md)、[交接记录](../../../rtc-win/rtc-talk/handover.md) 及实际代码；复用功能边界、状态机经验和测试场景，不照搬 Windows 平台接口或尚未验收的结论。
4. [原 RK C0～C7 计划](./RK3576_客户端_开发计划_b524300f.md) 与 [libwebrtc 构建记录](./rk3576-libwebrtc-build-plan.md) 用于解释历史事实。

文档与代码不一致时保存差异和最小复现，在 R0 明确实际服务行为；不私创消息、不把客户端补丁当作服务端契约。服务端缺陷形成独立修复项，不在客户端开发中顺带修改服务端。

## 2. 当前基线与证据边界

### 2.1 代码与已有能力

| 对象 | 当前基线 | 已知状态 |
|---|---|---|
| 服务端 | `main` / `8e6ff57` | S3 呼叫/切换、单层视频、S4 floor/host、S5 首批指标与恢复相关实现；完整稳定性验收不能视为完成 |
| RK | `feat/rk3576-client` / `5ea9b60` | C API、websocketpp 信令、SFU/P2P 音频、Qt 原型、构建/打包/冒烟工具 |
| Windows | `rtc-talk-win` / `8420972` | M1～M6 及部分 M7；真实弱网、长稳、部分人工音频和发布验收仍待完成 |
| RK 与服务端分叉 | 共同祖先 `566cba9` | 已检查本地分支：RK 独有 5 个提交、落后服务端 22 个提交；只读合并预演存在 `.gitignore` 同改，未发现冲突标记 |

上述 revision 是计划编写时的本地值。实施前复查工作树、远端及实际测试服 revision，不假设线上已经运行本地主线全部功能。

历史记录显示 host CTest 3/3、RK 交叉构建、板端双/三客户端 SFU 合成音频曾通过；C5 无媒体信令曾通过，板端 P2P 媒体验证未收口。这些不是新板的复验结果。本次恢复期间 host 构建曾启动但中断，尚无完整结束和测试通过记录，R0 必须重跑。

### 2.2 开发机与依赖（已实查）

| 项目 | 可用配置 |
|---|---|
| 当前账号 | `huaxiaofeng`；与 `wdz` 同一开发机，可读取现有 SDK、执行工具链 |
| vcpkg | `/home/wdz/projects/cuiqiusong/vcpkg`，基线 `d4d39d71b3e6dd7536592c36ab2f7e84a8a64942`；已添加仅此仓库的 `safe.directory` |
| RK SDK | `/opt/rockchip/rk3576/host`，指向现有 Buildroot host；GCC 12.4.0 |
| WebRTC 源码 | `/home/wdz/projects/hxf/webrtc_m146/src` |
| WebRTC 输出 | `/home/wdz/projects/hxf/webrtc_m146/src/out/rk3576_release`；约 40MB 静态库、2496 个对象 |
| SDK 参数 | ARM64、非 ThinLTO、`use_custom_libcxx=false`、`use_elf_crel=false`；Opus/内部 ADM/PulseAudio 已启用 |
| 构建工具 | CMake 3.28.3、Ninja 1.10.0；Qt 使用 RK sysroot 的 5.15.11 |
| 参考工程 | `/home/huaxiaofeng/project/3576/sbdc`；只读参考路径与工具链经验，不依赖其 build 目录或产物 |

客户端不依赖 Node。host 单元测试也不需要 Node；既有 S2/S3 冒烟入口使用 Python。只有运行本地 TypeScript 服务端或 TS bot 才需要对应 Node 环境，不作为板端包或客户端构建依赖。

### 2.3 新板环境（已通过 SSH 实查）

| 项目 | 当前事实 | 尚未验收 |
|---|---|---|
| 连接 | `root@192.168.20.86` 可登录 | SSH 密码不写入仓库、计划、日志或发布包 |
| 系统 | Buildroot 2024.02、Linux 6.1.99、aarch64 | 最终客户端的 ABI、动态依赖、实时性能 |
| 测试目录 | `/tmp` 可写，tmpfs 约 977MB，检查时可用约 972MB | 重启后不保留；不能当永久安装位置 |
| 现有业务目录 | `/data/nvrgui` 存在 | 本期不向其中部署、覆盖或改动 |
| 声卡 | card0/card1 ES8311，card2 HDMI；检查时 PCM 均 closed | 实际麦克风/扬声器接线、同时采放、AEC 参考与占用变化 |
| 旧板差异 | 未发现旧记录中的 ES7202/card3 | 禁止沿用旧板索引和设备配置 |
| 图形环境 | `/run/wayland-0` 存在；Qt Core/Widgets 5.15.11 存在 | 新 Qt 客户端渲染、实体屏幕与触摸 |

复用现有 [板端诊断脚本](../../../rtc-rk/rtc-talk/client/scripts/diagnose-board.sh)，启动前再次读取设备占用；`closed` 是检查时快照，不是后续可独占设备的保证。

## 3. 代码收口重点与优先级

| 优先级 | 当前事实或风险 | 处理阶段 |
|---|---|---|
| P0 | RK 分支带有过期服务端和协议副本 | R0 同步基线，不运行旧副本进行“最新协议验收” |
| P0 | SFU→P2P 在新链路 connected 前暂停 SFU；P2P→SFU 仅等 publish 成功即应答 | R2 显式切换状态、接收就绪条件和失败保留链路 |
| P0 | 新板真实声卡、外放 AEC、双讲从未闭环 | R3 分级真实音频验证，不把合成音频当听感结论 |
| P1 | core 集中信令、会话、模式切换和媒体任务，扩展容易引入竞态 | R1 按职责增量拆分并提供 fake media/transport |
| P1 | `room.join` 当前覆盖为 `talk_mode=free`；floor/host/subscribeLevels 不在命令分发表 | R4 实现策略与权限全链路 |
| P1 | Qt 原型按 JSON 直接维护状态，恢复、P2P 首次开麦、拒接/取消等 UI 路径待收口 | R3/R4 通过应用状态驱动控件，补齐用户可操作路径 |
| P1 | 已有 resume/ICE 配置刷新，但无完整 ICE restart 和恢复矩阵 | R5 补恢复状态机；刷新 TURN 凭证不等于恢复媒体 |
| P1 | stats 目前主要是包数、丢包、jitter，缺 RTT、码率、完整路径和诊断 | R6 完整聚合、上报和诊断包 |
| P2 | 打包脚本版本固定、缺完整可追溯制品及依赖清单 | R7 版本、SDK 指纹、符号、清单与干净目录启动 |

R0 契约核对必须包含：

- `talk-protocol.md` 写了 P2P 需 `max_peers<=2`，但当前 [desiredMediaMode](../server/src/call/mode-policy.ts) 只检查实际两人、能力、策略、talk_mode 和 stickySfu，并不检查人数上限。先记录实际服务版本结果，不把房间上限改为 2 来“满足文档”，否则无法测试第三人加入。
- `sfu.stats` 的单位、缺失值、聚合及实际指标存储方式；服务端当前支持通知处理，但客户端发送成功不等于端到端监控验收。
- `room.mediaMode` 的 ack 含义：P2P 分配接收与实际链路完成分开处理；SFU 切回需与服务端关闭旧 P2P 的时序严格对齐。
- `sfu.restartIce` 的 send/recv 行为，以及服务端请求时限、P2P 建链超时、resume TTL；以实际配置为准。
- 纯音频与混合房间的边界：当前 SFU 按房间 producer 建 consumer，不能假定 `media.video.send=false` 就不会收到视频 offer。首轮创建 `policy.video.enabled=false` 的纯音频测试房间；已有房间 policy 不受新成员 join 参数覆盖。若混合房间的非音频 m-line 拒绝影响音频，记录为兼容缺陷并核对服务端行为，不为解决该问题引入视频解码/渲染。

## 4. 技术架构与实现约束

### 4.1 保持现有工程，按职责增量拆分

```text
Qt Widgets UI
    ↓ 强类型状态 / 用户操作
Application：Room / Floor / Host / Device / Diagnostics
    ↓ EngineClient（C ABI 适配）
talk_core.so：CommandRouter / Session / Signaling / MediaModeCoordinator
    ↓ IMedia / IAudioDeviceService
WebRTC Adapter：ADM / APM / Opus / SFU send+recv / P2P
```

- 不从零重写，也不整体迁入 Windows 引擎；先保证旧功能回归，再按触及的职责拆分。
- UI 不包含 WebRTC/asio 头文件、不拥有 PC、不逐页解释协议 JSON；C ABI JSON 在适配层转换为强类型应用模型。
- core 保持不依赖 Qt，对外只暴露版本化 C API；新增命令可保持 ABI，若修改结构布局或回调签名则升级 ABI。
- 推荐拆分 `SignalingTransport`、`SessionController`、`MediaModeCoordinator`、`FloorController`、`HostController`、`AudioDeviceService`、`StatsCollector`；不要求一次建立全部空壳。
- SDK、vcpkg 共用 ports、`sbdc`、Windows 工程只读。项目自行维护 overlay triplet、安装根、buildtrees/packages/downloads，不复用其他业务的产物缓存目录。
- 不照搬 `sbdc` 的全局 `--allow-shlib-undefined` / `--Bsymbolic`；保留严格未定义符号检查、隐藏符号和 `talk_*` 导出约束。

### 4.2 线程、生命周期与安全静音

- 控制线程串行处理信令、请求超时、房间和用户操作；耗时媒体/设备工作不阻塞控制线程或 Qt 主线程。
- WebRTC network/worker/signaling 线程遵循接口线程约束；音频实时回调不做磁盘、网络、JSON 或等待操作。
- 独立维护会话 generation、媒体 generation、切换 ID、操作 ID 和 mute/PTT 代次。旧请求、ICE candidate、stats、回调不能污染新房间。
- 保留编码前 `CaptureGate`；关麦、松开、失焦、取消、revoke、断线、退房优先本地关闸，再异步同步服务端。
- 开麦需服务端确认且当前操作仍有效；排队、迟到 granted、旧 unmute 成功不能重新开闸。
- 析构与退房幂等；停止回调后再释放接收者；C API 回调内不得等待或销毁句柄。

### 4.3 默认产品行为

- 初始静音。真实声卡只在明确选择 ALSA/Pulse 和设备后启动；`none` 为信令诊断、`fake` 为合成媒体诊断。
- free 可配置 auto/sfu；ptt/moderated 使用 SFU。P2P 能力仅在 R2 通过后在产品配置默认开启，`p2p_video` 不声明为 true。
- 产品会话失去恢复条件后回到连接/入房页并提示；不无限自动创建新会话/新房间。诊断脚本若需要自动重入房，应显式配置。
- 设置仅保存服务地址、用户/房间偏好、设备选择、音量；Token 默认仅内存，不写 QSettings。
- 首期对接现有测试环境 `ws://` 和开发凭证入口；正式 WSS/认证列为生产前置任务，不把一期测试包标记为生产可发布。

## 5. 分阶段实施与交付

下列 R0～R7 为新的执行阶段，不与历史 C0～C7 混用。工期是开发/短回归的工作日估算，不是连续日历承诺。

| 阶段 | 目标 | 依赖 | 估算 |
|---|---|---|---|
| R0 | 基线同步、构建复验、新板启动 | 现有开发机和板子 | 0.5～1 天 |
| R1 | 核心职责拆分、会话/协议一致性 | R0 | 2～3 天 |
| R2 | SFU/P2P、呼叫、切换正确性 | R1、实际 S3 服务 | 2～3 天 |
| R3 | 真实音频/AEC、设备与 Qt 可用版本 | R2、现场音频配合 | 3～5 天 |
| R4 | PTT、moderated、主持人和音量 | R3、实际 S4 服务 | 2～3 天 |
| R5 | resume、ICE restart、网络异常 | R4 | 2～3 天 |
| R6 | 统计、日志、诊断 | R1 起建立字段约定，R5 后闭环 | 2～3 天 |
| R7 | 综合回归、板端包和交付记录 | R3～R6 | 1～2 天 |

两次主要交付：

1. **A：R0～R3，真实可用音频版**。Qt 入房、设备、双向音频、静音/收听/音量、P2P/SFU、基本呼叫均可操作。
2. **B：R4～R7，一期功能完整测试版**。补齐对讲策略、恢复、诊断及交付验证。

总计约 14.5～23 个工作日，约 3～5 周；不包含等待现场配合、服务端修复、硬件声学整改、跨 NAT 环境或专用长稳窗口的时间。R0 结束后按真实构建和板端结果调整估算。

### R0：恢复可复现基线

工作：

1. 复查三个仓库状态，记录 RK/服务端/Windows revision；在 RK 工作区保留现有客户端提交并同步服务端已确认主线。合并前检查用户改动，不修改另两个实现工作区或部署线上服务。
2. 同步本计划与协议入口；清理当前 RK 分支“仍停留在 S2”的认知差异。处理 `.gitignore` 时保留双方合理忽略项。
3. 配置本机环境，按独立 preset 安装三项 C++ 依赖；重新执行 host configure/build/CTest，再执行 RK 交叉构建和 package。
4. 检查 ARM64、GLIBC/GLIBCXX、依赖、RPATH、`talk_*` 导出、SDK 参数与 Qt 宿主工具。用最终产物验证，不只看旧探针。
5. 只部署 `/tmp/rtc-talk/<版本或时间>/`，启动 `--version`、`none` 信令冒烟和 Qt offscreen；读取测试服 `/healthz` 并记录 rev。

验收：host 原有 api/protocol/signaling 全通过；RK 库/CLI/Qt 可构建且在新板装载；新板真实服务入退房、角色/成员、初始静音正确。媒体未知项保持“待测”，不因 `--version` 成功宣布通过。

### R1：核心状态与可测试边界

工作：

- 将命令路由、信令运行时、会话生命周期、模式协调从现有 `Core` 按职责抽取；允许先抽最小接口，并配 fake transport/media。
- 区分“已连接、已 hello、已入房、媒体建立中、媒体可用、重连中、退出中、终止”；UI 不凭按钮状态推断会话状态。
- 命令使用白名单、类型校验、长度限制、有界队列；请求结束只有一次结果，未知请求 501，未知字段忽略。
- `room.join` 保留调用方合法 policy，默认值只填未给字段；区分 requested/effective mute、room policy 和实际 media mode。
- 校验早到 `sfu.offer`、迟到结果、重入房、未知通知、媒体初始化失败、关窗与析构。

验收：原测试全绿；新增针对真实状态迁移/竞态的测试；任何失败保持麦克风安全静音；重构前后真实 SFU 短链路行为一致。

### R2：媒体切换与呼叫收口

工作：

- SFU 上行 publish、下行 offer/answer 独立且串行协调；维护 `mid → consumer/uid/kind/source`，处理 inactive、关闭和槽位复用。
- 非音频 consumer/m-line 不误映射为音轨；未知或不支持媒体可安全拒绝并给出明确错误，混合房间能否保留纯音频按 R0 契约核对结果验收。
- P2P 按服务端指定角色协商，缓存 remote description 前的 candidate；限制数量与时长，旧 session candidate 不得创建或污染当前会话。
- 修正 SFU→P2P：模式分配 ack 可按服务端时序及时返回，但只代表接受分配；不在新 P2P 可用前提前暂停仍有效的 SFU，持续维护单路播放选择。
- 修正 P2P→SFU：等待上行 answer 和所需 recv 协商完成、连接可用后才确认；目标房间存在远端音频时验证接收通路，不能只凭 publish 成功或静音时没有 RTP 判断成功/失败。
- 不等待真人发声才判 readiness；用 PC、remote track、协商完成等状态定义条件，再用合成信号验证实际连续性。超时前返回失败，保留仍有效旧链路；禁止用增大客户端超时掩盖服务端期限。
- 在等待服务端 `p2p.close` 期间也保持单路播放；维护当前仍有效的静音意图，新链路不能默认开麦。
- 强制 relay 使用明确诊断配置 `iceTransportPolicy=relay`，用选中候选对确认实际路径；不能以 TURN 端口可达替代中继成功。
- 对齐 `call.invite/ringing/accept/reject/cancel/hangup`，补齐 Qt 拒接/取消和超时。CLI 自动接听必须是显式测试选项，产品 UI 不默认自动接听；接听成功后再入房。

验收：

- RK 同板双 fake 实例及 RK↔Windows 验证 P2P 双向音频；第三端加入转 SFU，退回两人不自动反复回切。
- 直连、跨 NAT、强制 TURN UDP/TCP、禁止 relay、P2P 失败回退逐项记录；环境不具备就标为待验，不标通过。
- 合成音频记录切换缺口，目标 <500ms；无双路重复播放，失败链路不会拖死会话。
- 反复进出、迟到 candidate、重复模式通知、切换时关麦/离房/断线均有测试。

### R3：真实音频、设备与 Qt 可用交付 A

工作：

1. 重新映射两路 ES8311 与物理接口，读取 PCM 能力、mixer 和占用；不沿用旧板 card3 配置，不停现有音频服务。
2. 先用耳机或受控低音量验证 ALSA，同时采放；仅当现场确有 PulseAudio 服务/路由时验证 Pulse，不因 SDK 带 Pulse 就认定后端可用。
3. 配置使用稳定设备标识并重新映射 ADM 索引；会议中切换、枚举刷新、设备消失/被占用后回退或安全静音并明确提示，不重入整个房间。
4. 补齐本地收听静音，和发送静音独立；音量对 SFU/P2P 及新 remote track 一致生效。
5. 软件 AEC3 + NS + AGC2 + 高通；按耳机→低音量外放→正常外放→双讲逐级验证。没有足够回采/同步证据不启用 `aec=hw`。
6. Qt 提供连接/房间、成员/角色、设备设置、媒体模式/路径、静音/收听/音量、呼叫与错误展示；解决首次直接加入 P2P 时开麦入口不可用等状态路径。
7. 异步操作、generation 检查、可操作错误提示；关闭窗口有序释放 core 和音频占用。

验收：RK↔Windows 两台真实设备双向可懂；关麦/开麦/收听/音量正确，无持续削波或 XRUN；外放回声与双讲有现场记录；局域网端到端音频延迟目标 <300ms，公网单独测量。

记录单路/多路接收 CPU（注明单核或整机口径）、RSS、线程、温度、欠载和延迟；不承诺未经新板实测的 CPU 上限。Qt 实体屏幕/触摸沿用此前分工由用户现场验收；开发线负责构建、离屏/Wayland 启动、中文与交互逻辑，不把这些等同于实体屏验收。

### R4：PTT、moderated 与主持人

工作：

- 实现 `floor.request/release/state/revoked`、`host.grant/muteAll/kick/setPolicy`、`room.subscribeLevels`、`room.activeSpeaker/audioLevels`。
- free 按服务端确认开麦；ptt 按下申请、松开释放；moderated 区分申请排队和主持人批准。消费快照与后续 `floor.state` 的自动递补/授权，不只依赖首次 request 应答。
- PTT 松开、失焦、触控取消、超时、revoke、断线立即关闸；“松开后迟到批准”需释放服务端持麦权并保持静音。
- 主持人按钮按当前角色使能，最终权限以服务端为准；局部 policy 更新不重置其他字段；切到 ptt/moderated 服从强制 SFU 与全员静音。
- 成员排队位置、holder、期限、主持人转移、本人被踢、强制静音均驱动真实 UI 状态。level 订阅在重连后重新开启，通知更新合并，P2P 不伪造 SFU 音量数据。

验收：至少三端抢麦竞争、FIFO 排队、递补、超时收回、主持人审核/抢占/转移、muteAll/kick、无权限拒绝；100 次快速按放后无误开麦或遗留队列；预建媒体上的按下至出声目标 <300ms，记录测量方法。

### R5：恢复与网络异常

工作：

- 退避 1/2/4/8/15 秒并带抖动，resume TTL/心跳使用服务端值；踢出、顶号、无效认证或主动退出不循环重连。
- WS 断开时保留有效 PC 和收听，安全静音；`resumed=true` 使用最新 room/floor/role/mode 快照，不重复 join。只有有效同进程媒体可复用；不把旧服务端 transport 与新建 PC/DTLS 盲目绑定。
- 进程重启、`resumed=false` 或媒体状态失效按新会话路径有序重建；产品侧恢复窗口过期回到连接页，不静默重入。PTT 不自动重新抢麦，其他恢复开麦也必须重新得到服务端确认。
- 提前刷新 TURN；检查 `SetConfiguration` 结果并处理失败。补 SFU send/recv ICE restart、P2P 重协商或服务端允许的 SFU 回退。
- 覆盖设备异常、成员变化、模式切换、媒体超时与重连同时发生的竞态。

验收：短断网、恢复 TTL 边界/过期、服务重启、媒体 ICE failed、网络变化、强制 relay、令牌过期逐项记录；从“网络重新可用且故障已检测”开始计恢复目标 <5 秒，并另记检测耗时。现有心跳不保证所有黑洞故障发生后 5 秒内被检测，不混淆这两个时长。

### R6：可观测性与诊断

工作：

- RTCStats 按 SFU send/recv/P2P 聚合包数、字节、区间码率、RTT、jitter、丢包、选中候选对、路径类型与媒体状态；同一连接同一统计 epoch 作差，重置/计数回退不产生负码率或突刺。
- 明确单位、采样间隔、无样本/不可用值；SFU 质量按协议每 10 秒 `sfu.stats` 通知上报，P2P 无法由该接口表达的统计先本地保留，不私创协议字段。
- 日志关联 session/room、generation、switch/operation ID、PC 和稳定错误码；保留内部根因，UI 采用脱敏提示，不把所有错误仅压成通用 500。
- 增加有限大小滚动日志、UI 状态页、用户触发的脱敏诊断包；不在实时音频线程写日志。
- 诊断包含版本、依赖指纹、环境摘要、近期事件和采样；排除口令、Token、TURN credential、完整 SDP 和原始候选地址。

验收：两端有真实音频流量时数据合理，异常后可定位到一次操作；重连和重新入房后统计重置正确；可导出诊断并扫描敏感信息；服务端接收/落点与本地报告可对应。常规日志预算先设总量上限 20MiB、诊断包上限 10MiB，R7 用 tmpfs 实测调整并记录。

### R7：综合回归与交付 B

工作：

- 用下节矩阵完成短回归；在用户安排的窗口执行 30 分钟双端、2 小时多人音频、24 小时长稳。此次计划编写不启动长稳任务。
- 压测与真人听感分开；20 人房间目标通过独立 bot/设备环境测量，一个 RK 承载多进程 fake 不当作 20 台设备性能。
- 打包 `libtalk_core.so`、`talk-cli`、`talk-qt`、启动/诊断脚本、无凭证配置示例、依赖/许可证清单、manifest、SHA256 和分离调试符号；统一版本，不固定写死 `0.1.0`。
- manifest 记录客户端/服务端 revision、dirty 状态、SDK revision/补丁/args 指纹、工具链、vcpkg 基线、构建类型及目标系统；无法获得的字段明确标为未知。
- 测试目录与正常包分离；在新建 `/tmp/rtc-talk/<版本>/` 目录验证启动、入退房和退出，保留上一个独立目录作手动回退，不覆盖系统库。
- 发布门禁区分“功能测试版”“完成一期验收”“生产可发布”；缺失项明确列出，不把正式认证/WSS 依赖隐藏在完成状态里。

验收：退出后 PCM/进程/会话释放；反复入退房、设备/模式切换后 PC/consumer/线程/FD 无持续增长；长稳记录资源曲线而非单个末值；日志/磁盘占用受限；新目录包不依赖开发机或 `sbdc` 路径。

## 6. 测试矩阵与测量方式

| 层次 | 必测内容 | 证据 |
|---|---|---|
| host 组件 | 协议正反例、请求超时、generation、析构、mute/PTT 竞态、切换状态机 | CTest 原始结果与用例名 |
| ARM64 装载 | 架构、动态库/ABI、RPATH、C API 导出、CLI/Qt 启动 | readelf/ldd/版本与启动日志 |
| 纯信令 | 认证、权限、人数上限、join/leave、顶号、resume、call 错误路径 | 双向事件时序与稳定错误码 |
| 合成媒体 | SFU 双/三端、P2P、模式切换、静音边界、直连/中继 | ICE/DTLS、轨道/包数、频率/RMS、削波与中断区间 |
| 跨端真实音频 | RK↔Windows；两端非 fake、不同实际采放设备 | 真人听感、双讲、AEC、收听/音量、延迟记录 |
| floor/host | 三种模式、排队、迟到 grant、强制收回、主持人变化 | host 竞态 + 三端集成 |
| 网络 | LAN/公网/跨 NAT、TURN UDP/TCP、短断网、TTL 超期、丢包/抖动/限速 | 故障参数、检测/恢复耗时、路径与可懂度 |
| 长稳/容量 | 30 分钟双端、2 小时多人、24 小时、20 人规模 | RSS/CPU/FD/线程/PC/consumer/日志空间趋势 |

- 弱网建议从 10% 丢包递增到 20%，再组合 100ms 抖动与限带宽；只在隔离网络/namespace、测试数据链路或经确认的测试设备上注入，不切断管理 SSH，不改共用主机全局 qdisc。
- “RTP 有包”“PC connected”“合成 440Hz”“真人听懂”“外放 AEC 合格”是不同结论，报告分别列项。
- 延迟、切换断音和 PTT 时延使用可重复的时间戳/合成 PCM 检测或受控双端测量；不同机器时间戳需说明同步方法，不用 RTT/2 冒充音频端到端延迟。
- 单板同进程/多进程合成测试可证明媒体编排，不能证明跨 NAT、两台设备音质或实体屏操作。

## 7. 构建、部署与凭证约定

开发机使用：

```bash
export VCPKG_ROOT=/home/wdz/projects/cuiqiusong/vcpkg
export RK3576_HOST=/opt/rockchip/rk3576/host
export WEBRTC_SOURCE_DIR=/home/wdz/projects/hxf/webrtc_m146/src
export WEBRTC_BUILD_DIR=/home/wdz/projects/hxf/webrtc_m146/src/out/rk3576_release

cd /home/huaxiaofeng/project/rtc-talk/rtc-rk/rtc-talk
bash client/scripts/build.sh host-test
bash client/scripts/build.sh rk3576
bash client/scripts/package.sh
```

这些是实施入口，不代表本次已经执行通过。Debug 使用独立构建目录与相应依赖配置；不直接覆盖共用 SDK 重编，也不把 ARM 测试强行作为 x86 可执行测试运行。

- 先检查部署空间/挂载选项，分离符号主要归档在开发机；24h 日志启用空间上限，避免填满 `/tmp`。
- SSH 使用 `root@192.168.20.86`；采用非交互、有截止时间的调用，连接超时 5 秒、单次普通诊断上限 15 秒。媒体测试按指定时长外加有限清理窗口设总超时；无需反复等待密码提示。
- 口令由调用时输入或临时运行环境注入，不写入本计划或包内。此前会话允许明文参数作连接诊断，不据此将密码固化到脚本。
- 默认只使用 `/tmp/rtc-talk/<版本>/`；不覆盖 `/data/nvrgui`，不停止已有服务，不改 SSH/网络/全局 mixer，不假定 Buildroot 存在 systemd。
- Wayland 复用现有会话；不切到 EGLFS 抢占 DRM，启动参数以新板实测为准。

## 8. 每阶段完成定义与记录

每个阶段交付：代码/文档差异、接口变化、构建结果、相关 host 用例、板端/真实服务结果、未决缺陷和下一步。涉及媒体的阶段必须有真实服务证据，不以 mock 结果替代。

结果统一写“通过 / 失败 / 待测 / 外部条件待就绪”，附测试时间、命令或入口、客户端/服务端/SDK revision、设备配置与证据路径。缺少现场条件时可以推进独立工作，但相关验收项不能关闭。

R7 输出独立验收报告；执行期在本文阶段状态表回填简要结论，详细证据置于客户端独立测试输出目录。不提交密码、Token、完整 SDP、临时包和大体积运行日志。

## 9. 依赖、分工与尚待落实事项

不阻止编写代码，但到相应阶段必须具备：

| 事项 | 当前情况 | 最晚需要 |
|---|---|---|
| 实际测试服地址、revision、S4/S5 能力 | 旧记录为阿里云测试服；本轮未重新探测在线版本 | R0/R4/R5 |
| 第二台真实音频端 | Windows 工程已具备功能；当前是否可联调待安排 | R3 |
| 麦克风/耳机/扬声器接线及现场知情配合 | ES8311 已识别，物理路由尚未知 | R3 |
| 跨 NAT、4G/不同网络、TURN 端口可用性 | 不能由开发机 SSH 通推导 | R2 网络验收 |
| 实体屏幕/触摸 | 用户现场验收；不沿用 Windows 尺寸/视觉基线 | R3 交互验收 |
| 长稳和规模资源 | 需要专用窗口/独立 bot 环境 | R7 |
| 正式 WSS/认证/持久安装 | 不在本期测试版范围 | 转生产前单独计划 |

## 10. 当前状态与第一步

| 阶段 | 当前状态 |
|---|---|
| R0 | 待实施；开发机依赖路径与新板 SSH/基础环境已核对，构建/新板装载未闭环 |
| R1～R7 | 待实施；已有历史实现只作为复用起点 |

计划落地后的第一步是 **R0：同步 RK 开发基线并完成 host + RK 构建与新板最小运行验证**。R0 未通过前，不增加 PTT、设备热切换等功能，也不把原有 C5 直接标为验收完成。
