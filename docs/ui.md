# Qt UI 架构

状态：设计，尚未交付界面。Qt5 Widgets 适配板端 Wayland，不把 CLI 包装成最终 UI。

分层：Widgets/View → Presenter + Store → ClientGateway → Client API → Engine。
Store 只接收强类型快照/事件；UI 不持有 PeerConnection、RPC、MPP 或原始协议 JSON。
重连以权威快照重建状态；丢弃旧 generation 和已过期 operation 结果。

页面：

- 启动/认证：凭证来源与连接状态，正式登录不使用裸 Token 输入框代替身份集成。
- 入房：房间选择、输入/输出 profile、验证状态、数字音量、默认静音，能力不足有明确提示。
- 房间：成员/发言权、麦克风开关、播放音量、视频选择/布局、网络恢复和错误、离房。
- 设置/诊断：设备选择及热插拔、配置保存、可脱敏状态导出、版本和依赖信息。

按钮状态基于快照和待完成 operation：accepted 不等于成功；失败回滚而非只改按钮颜色。
松开PTT、失焦/撤权/断线直接触发 safety_mute，不能等待普通队列。
视频宿主由 UI 提供布局/可见性，Wayland renderer 独立管理 dmabuf/wl_buffer.release；
帧仅 latest mailbox 合并，不逐帧投递 Qt 事件，不复制实验中媒体协商逻辑。

验收必须从 UI 完成真实入房、听音、开关麦和离房，关闭不残留成员/线程，不能靠 shell 重启调音量。
