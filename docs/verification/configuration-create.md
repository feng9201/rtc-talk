# 正式 GUI 首次创建配置

日期：2026-11-10。

- 主机目标：rtc_qt_window_test、rtc_connection_settings_test、rtc_settings_test 构建成功。
- `ctest --test-dir build/host-net -R '^(qt_window|connection_settings|settings|coding_style)$' --output-on-failure`：4/4 通过。
- 文件服务：默认策略拒绝 WS 且不创建目标；显式开发策略创建并可重新读取；权限 0600；重复创建/符号链接拒绝且原文件内容保留。两个真实线程竞争同一路径时仅一个成功，另一个返回已存在，最终文件可严格解码。
- 正式窗口：新建后路径为空、编辑器可用；填写新路径和 WSS 地址、显式关闭音频后创建，重读检查磁盘值；再次新建相同路径显示“文件已存在”且旧值保留。随后验证读取在途时关闭。未经过 Demo。
- RK 目标 `rtc-talk-ui`、`rtc_connection_settings_test` 交叉构建成功（`cmake --build build/rk3576-net --target rtc-talk-ui rtc_connection_settings_test -j2`），未在板端运行。
- 原有配置编辑、非法保存保护和已有文件原子替换测试继续通过。

测试没有连接真实房间或启动音频。本轮未部署 GUI 至板端，也未人工验证文件选择框；不将主机软件检查或交叉编译视为板端验收。
