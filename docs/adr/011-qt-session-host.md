# ADR011：Qt 接收界面与前端宿主

状态：最小页面与后台宿主已实现，主机 Qt 5.12.8 测试通过；已用用户指出的 `/opt/rockchip/rk3576/host/bin/qmake` 对应 Qt 5.15.11 SDK 交叉构建，用户确认板端窗口可见、自动入房后正常听到声音。首次递归查找遗漏目标配置，实际开发包齐全；不再标依赖阻断。板端离房/关闭及完整界面仍待验收。

Widget 只持有 FrontendSession，提交有界 Start、保留 Stop/Close，定时读取类型化 Snapshot。前端宿主拥有唯一后台线程，配置读取、开发认证和 SessionRuntime 生命周期均在该线程执行；SessionRuntime 继续只调用公开 C API，不把远端协议或 SDK 放进窗口。凭证不进入界面快照、排队参数或日志。

启动受理不等于入房成功，重复启动被拒绝；停止可在认证或会话阶段生效。完成状态在 Runtime 析构返回后才发布。关闭窗口先请求 Close 并继续事件循环，宿主线程退出后才关闭窗口，不能在 GUI 线程等待网络认证或正在回收的 Engine。信号屏蔽及 curl 初始化必须先于 QApplication/工作线程，所有线程停止后再清理。

本次最小页面提供配置文件、UID、房间、显示名、连接/入房、离房、错误及接收诊断。输出设备沿用显式配置身份；数字音量最初仅入房前覆盖，现已按 [ADR012](012-runtime-output-gain.md) 扩展为有终态确认的运行时操作，不能只改控件数值假装生效。麦克风显示未验收且不可用，不创建采集/发送轨。成员/权限、视频和完整恢复仍需后续实现，不把首个页面标为完整产品。

板端字体由部署环境 `QT_QPA_FONTDIR=/usr/share/fonts/source-han-sans-cn` 指向用户提供的 SourceHanSansCN-Normal.otf。使用已有字体，不复制或修改系统目录；Wayland 通过本次私有 runtime 目录连接现有 `/run/wayland-0`，不重启 Weston。
