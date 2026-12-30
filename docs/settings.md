# 非秘密配置与凭证缓存

配置、公开会话 C ABI 与原生入口已装配；入口当前按用户指定支持显式开发认证。设计见 [ADR004](adr/004-settings-and-credentials.md)，启动方法见[应用说明](application.md)。

## 配置 v1

```json
{
  "schema_version": 1,
  "endpoint": "wss://rtc.example.com/talk/v1/ws",
  "ca_file": "",
  "command_capacity": 64,
  "result_capacity": 64,
  "tick_ms": 10,
  "action_timeout_ms": 8000,
  "shutdown_timeout_ms": 12000
}
```

schema_version 与 endpoint 必填，其余字段可省略，默认值如上。示例域名是占位符。

RK 接收后端通过可选 audio_receive 启用；省略时保持会话控制模式。未链接 RTC_WITH_AUDIO_RECEIVE 的应用拒绝该配置，不使用模拟后端。当前经验证的输出配置为：

```json
"audio_receive": {
  "device_identity": "rockchip-es8311-1, dailink-multicodecs ES8311 HiFi-0-Default Audio Device",
  "channels": 2,
  "gain": 0.25
}
```

该字段是根 JSON 的一个成员。identity 必填、最多 256 字节、无 NUL，拒绝 default 并在 SDK 中唯一匹配；channels 当前仅允许 2，省略默认 2；gain 有限数值 0–1，省略默认 0.25，只作用于远端音轨，不写硬件混音器。嵌套未知字段和重复键也拒绝。采集不属于本配置。

| 字段 | 约束 |
|---|---|
| endpoint | WSS，路径必须 /talk/v1/ws；不含用户信息、query、fragment；最多 2048 字节 |
| ca_file | 最多 4096 字节、无 NUL；空值使用系统 CA；文件实际可读性与证书验证由连接阶段检查 |
| command_capacity / result_capacity | 整数 1–4096；结果未消费仍占用容量 |
| tick_ms | 整数 1–100 |
| action_timeout_ms | 整数 100–30000 |
| shutdown_timeout_ms | 整数 100–120000；为整个关闭事务的期限 |

启用音频接收后，action_timeout_ms 同时作为单次接收状态查询从提交开始的控制侧期限。SDK 调用超期会触发失败清理，不保证强制打断底层调用；资源释放以 audio_snapshot.resources_closed 为准。正常采样每秒最多一次，连续三次返回超时也会触发故障，单次超时允许后续查询成功恢复。

拒绝未知字段、重复键、错误类型、超范围整数和大于 16 KiB 的文件。Token、密码、房间成员、默认自动入房和开发 TLS 开关都不属于配置。默认 LoadSettings/DecodeSettings 和普通 C API create 只接受 WSS；只有调用者显式选择开发明文策略或 create_development 才接受 WS，默认 SaveSettings 保存仍拒绝 WS；仅显式传入 kDevelopmentPlaintext 的保存调用允许 WS（不把策略写入文件）。WSS 校验始终开启。相对 CA 路径依赖进程工作目录，部署时应传绝对路径。

LoadSettings / DecodeSettings 返回 options 或固定 SettingsError；不要将原始输入记录到日志。SaveSettings 只写入既有可信目录，不创建目录。成功写入使用 0600 权限和同目录原子替换；符号链接/FIFO 等最终路径会被拒绝。目录 fsync 失败时新内容可能已可见，返回 kIo，调用者需重新读取并报告持久化不确定。

## 凭证生命周期

TokenCache 是端点绑定的内存 TokenProvider。身份适配器完成正式认证后调用 Replace(token, steady_clock_deadline)；有效截止时间须来自部署方验证过的认证结果，并预留刷新余量。接口拒绝空值、过期值、超过 8192 字节或含空白/控制字符的 token。

缓存不会自动请求/刷新凭证，不解析 JWT、不写磁盘、不输出日志。非法刷新保留旧值；Clear 使后续读取失败，但不自动断开已认证连接。SessionRuntime 已在退出时协调 SafetyMute、Shutdown 和 Clear，并在凭证有效期结束时安全退出；不能将缓存清除当作远端撤销。正式身份适配和刷新仍待实现。

## 验证

2026-11-09：主机 host-net 15/15、host-net-asan 15/15 通过；包含 ASan/UBSan 默认泄漏检查，既有预编译日志 SDK 不在插桩范围。56 个源码规范检查、23 个头文件独立/重复包含检查通过。

两个新增测试交叉编译后，在 192.168.20.86 的 /tmp/rtc-settings.9gCHjD3r 实际运行，均输出 PASS、退出码 0。测试只创建并清理自己独占的配置测试目录；二进制和局部日志 SDK 保留在上述部署目录，未修改系统文件、服务、混音器或现有业务进程。

测试覆盖真实文件权限、符号链接/FIFO 拒绝、并发替换无半文件、非法配置不覆盖旧文件、凭证端点隔离、过期/刷新/清除与并发访问。未模拟断电，不代表文件系统断电恢复或正式身份流程已验收。


## 正式 GUI 配置编辑

连接设置页提供“读取配置”“保存配置”，可编辑服务地址、CA 文件、接收音频开关、播放设备完整标识及默认数字音量。支持新建配置及编辑已有文件，不保存用户身份/房间。使用精确设备标识，不依据 card 索引猜测设备。

页面 → ConnectionEditor（单个在途后台任务）→ frontend::ReadConnectionSettings / WriteConnectionSettings → 既有严格配置组件。UI 不解析 JSON、不调用信令或 SDK。保存前重新读取现有文件，保留 command_capacity、result_capacity、tick_ms、action_timeout_ms、shutdown_timeout_ms；只替换页面公开的字段。未改动的非整数百分比音量保留原精度。多个进程并发编辑同一公开字段时仍可能最后写入者覆盖，不声称具备跨进程编辑冲突保护。

未读取且未选择新建时编辑器禁用；编辑已有文件时路径变化使读取结果失效。未保存编辑或文件任务在途时禁止入房，避免磁盘旧值与页面草稿混淆。读取会明确替换草稿。会话中禁用配置修改；保存不更新在房会话、不会入房或播放。关闭仍先停止会话，并等待配置工作线程结束；没有强行终止持久化操作。

WS 编辑/保存仅由进程显式 --allow-insecure-development 授权；/dev/token 选择本身不授予明文权限。默认保存策略仍为生产 WSS。错误不会包含原始配置或凭证。写失败可能发生在 rename 之后，页面提示持久化不确定并要求重新读取，而非宣称原文件必然未改变。


### 首次新建配置

点击“新建配置”进入独立草稿，清空旧路径和连接参数，默认音量 25%、启用接收但要求填写已确认的设备完整标识；默认不启用采集。通过“选择文件…”指定新路径，也可直接输入路径。地址、设备及路径未明确时不猜测可用值。标准文件选择框支持鼠标/实体键盘，取消不修改当前草稿。

创建通过 frontend::CreateConnectionSettings → engine::CreateSettings 执行，采用标准高级参数默认值。仅向已有可信目录创建文件，不创建系统目录。先写同目录 0600 临时文件并 fsync，再用 linkat 原子发布到目标名称，随后移除临时名称并同步目录。目标已有任何条目（包括符号链接）或并发创建抢先占用名称时返回“已存在”，不替换目标。发布/目录同步错误仍按持久化不确定报告，需要重新读取确认。

创建成功后转为编辑已有文件模式；新建失败保留草稿。文件重名时可更换新路径，或显式读取已有配置后再编辑。新建草稿未保存前禁止入房。创建和选择路径均不会触发认证、入房或播放。


### 播放设备选择

新建或读取配置后，可点击“刷新播放设备”，在列表中明确选择设备，再保存。列表采用 SDK 返回的完整标识作为 item data，不把 card 索引或显示名称当作持久化身份。刷新不更改草稿；选择才标记未保存。保留完整标识输入以呈现现有配置和缺失设备，不因枚举缺失自动替换。设备尚未出现时仍可保留旧标识，实际打开是否成功由入房接收后端判断。当前不提供在房切换或热插拔自动恢复。

## 媒体偏好（2026-11-11增量）

`media_mode` 为可选字符串：`auto`（旧配置默认）、`sfu`、`p2p`。
配置读写保留偏好；当前仅实现SFU，`p2p`在C API创建时返回`RTC_CLIENT_UNSUPPORTED`，不会连接。
`sfu`入房携带创建房间策略；既有房间仍以服务端结果为准，客户端拒绝不支持的入房模式。
偏好不是实际模式或播放就绪状态。详见[ADR015](adr/015-media-modes-and-shared-host.md)。

正式连接页新增“媒体模式偏好”，保存至同一配置文件；新建默认自动，旧配置缺省同样自动。
仅P2P可显示但禁用选择，读取已有p2p配置时保留显示，必须改为受支持模式并保存才可入房。
会话运行或配置任务进行时不可编辑偏好。房间页的实际模式来自C API快照，不直接复用选择框文本。

## 2026-12-09：可选本地采集

在已有配置中增加`"audio_capture":{"device_identity":"hw:CARD=rockchipes83111,DEV=0"}`，使用明确的ALSA CARD身份。当前要求audio_receive同时存在，采集硬件格式固定为本板已验证的48kHz/S32/双声道，送SDK前转换为48kHz/S16/mono。不配置该字段即不采集，不隐式采用默认输入；其存在不表示上行已启用。删除该字段停用配置，不接受null。连接设置可编辑可选采集硬件标识；采集状态只读展示，发送入口显示“上行待接入”，设备配置编辑不会丢失已有合法采集配置。
