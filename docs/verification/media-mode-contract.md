# 模式配置与入房守卫验证

日期：2026-11-11。范围：R0合同、R1配置及入房防误报；不是P2P验收。

设计：[ADR015](../adr/015-media-modes-and-shared-host.md)。

## 实现

- MediaPreference强类型，配置media_mode默认auto；auto/sfu/p2p读写往返，未知/空/非字符串拒绝。
- 原有schema_version=1及C结构保持兼容；仅增加可选配置字段。
- 仅SFU发送policy.media_mode=sfu，默认auto保留原入房请求。
- 配置p2p在C API创建时返回UNSUPPORTED，句柄不创建；内部Engine同样拒绝。
- 入房响应必须明确为sfu。合法RPC响应不再自动等于支持当前媒体路径。

## 最终检查结果

主机构建：rtc_settings_test、rtc_client_api_test、rtc_session_engine_test成功。
日志：/tmp/rtc-mode-contract-final-build.log。

命令：ctest --test-dir build/host-net -R '^(settings|client_api|client_api_exports|session_engine)$' --output-on-failure。

4/4通过，16.63秒：
- settings：旧配置默认、三种枚举往返、持久化、非法值及既有原子写入回归。
- client_api：p2p创建UNSUPPORTED且空句柄，既有接口回归。
- client_api_exports：导出边界不变。
- session_engine：真实回环WS/WSS、SFU策略请求、SFU入房成功；p2p/未知/空/缺失/数字模式拒绝；既有取消、关闭、媒体、成员及信号退出回归。

python3 scripts/check-style.py：166文件通过。git diff --check：通过。

首次回归失败已纠正：C API新测试的端点未使用规定路径；旧延迟入房测试夹具缺少media_mode。未放宽正式校验。
沙箱内回环测试因Operation not permitted失败，随后获准在沙箱外重跑；最终结果以上述完整通过为准。

## 未验证与后续

未部署板端、未改变已验收SFU实例、未恢复音频日志专项；这些主机测试不代表真板模式或P2P通过。
本记录第一轮验证时模式快照及GUI未接入；后续增量见下节。共享MediaHost、P2P、模式切换仍待实现。

## 同日第二轮：模式快照及正式GUI

已实现：
- 新增rtc_client_v1_media_mode及独立v1结构；旧结构不变，导出由19增至20个。
- Engine仅发布已验证入房的模式，非Joined状态清为Unknown；快照受现有互斥保护，偏好初始即可查询。
- Gateway→Frontend→正式GUI传播；前端完成/关闭清除实际模式，P2P配置在认证前拒绝。
- 正式连接页选择自动/仅SFU；P2P条目可显示但禁用，旧p2p配置可改为受支持值并保存。
- 正式房间页头部显示实际模式，提示区分偏好与媒体就绪；运行期间偏好不可编辑。

构建rtc-talk-ui、rtc_client_api_test、rtc_connection_settings_test、rtc_room_page_test、rtc_session_engine_test成功。
构建日志：/tmp/rtc-mode-gui-build.log。

ctest --test-dir build/host-net -R '^(client_api|client_api_exports|connection_settings|room_page|session_engine)$' --output-on-failure：5/5通过，16.47秒。

覆盖：C空参/结构错误及失败不改输出、初始模式/能力、SFU成功与拒绝响应的实际模式、关闭清Unknown；配置偏好投影/保存保留；正式Qt组件P2P禁用、未知/SFU显示；既有WS/WSS与会话回归。
格式/守卫检查166文件通过，git diff --check通过。

这是主机真实Qt组件和回环网络测试，不是板端媒体验收；未改动板端运行实例，未部署包含暂停音频诊断的本地改动。
下一步：共享媒体宿主实现。在线切换命令及目标/阶段将在实际Coordinator就绪后开放。
