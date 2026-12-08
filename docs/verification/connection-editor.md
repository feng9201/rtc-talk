# 正式 GUI 配置编辑验证

日期：2026-11-10。

- 主机：`cmake --build build/host-net --target rtc_qt_window_test rtc_connection_settings_test rtc_settings_test -j4` 成功。
- `ctest --test-dir build/host-net -R '^(qt_window|settings|connection_settings|coding_style)$' --output-on-failure`：4/4 通过。
- 配置服务测试使用独占 `/tmp` 文件：编辑并实际保存、重读验证高级参数及音量精度、非法地址不覆盖原文件、WS 默认拒绝/显式开发策略允许、符号链接及缺失文件拒绝。
- 正式窗口测试从连接设置页读取真实文件，修改 CA 并保存，验证磁盘值，非法地址保存显示错误且磁盘保留旧值，未保存草稿禁止入房，读取在途时关闭并等待任务完成。复用产品虚拟键盘、异步会话失败/关闭测试。
- RK：`cmake --build build/rk3576-net --target rtc-talk-ui rtc_connection_settings_test -j2` 成功，尚未在板上运行本轮配置测试。
- 既有 settings 测试继续覆盖 0600 权限、FIFO/符号链接拒绝、并发原子替换及大小/格式限制。

本轮没有启动入房、音频播放或采集，没有修改 Demo。本轮板端部署与功能验收未执行。软件测试不等同于实际设备听音或生产准入。当前只支持编辑已有配置，不宣称首次启动配置流程已完成。
