# 正式 GUI 页面与键盘增量

日期：2026-11-10。

## 实现范围

- 正式 `rtc-talk-ui` 使用 `Workspace` 布局组件；房间、连接设置、诊断三页，不引用实验目录。
- 页面切换仅控制视图，入退房、数字音量及关闭仍走 `FrontendSession`。错误简述留在页头，具体错误码、媒体和统计放入诊断页。
- 全屏、鼠标和实体键盘操作；虚拟键盘通过鼠标点击使用。不做触屏适配。
- 实际输入框仍受会话状态禁用保护。麦克风未验收，保持关闭，不显示可用开麦按钮。不以空视频面板冒充视频已接入。

## 本轮软件证据

- `cmake --build build/host-net --target rtc-talk-ui rtc_qt_window_test rtc_keyboard_test -j4` 成功。
- `ctest --test-dir build/host-net -R '^(qt_window|keyboard|coding_style)$' --output-on-failure`：3/3 通过。
- 正式窗口集成测试使用产品 `KeyboardApplication`，通过实际房间输入框弹出键盘并输入；保留认证开关受理保护、配置失败状态以及异步关闭测试。
- 键盘组件覆盖光标/选区替换、退格、切换输入目标、数字校验和目标销毁。
- 使用从板端只读取得的 `/system/font/dict/dict_pinyin.dat`，执行 `QT_QPA_PLATFORM=offscreen build/host-net/rtc_keyboard_test build/host-net/keyboard-test-dict.dat`，中文 `nihao` 候选生成和提交通过。词库仅位于忽略的构建目录。
- `cmake --build build/rk3576-net --target rtc-talk-ui -j2` 成功。主机软件测试和交叉编译不等同于板端交互、持续听音或生产验收。

本轮未部署新版页面，未连接房间、未启动播放、未进行采集测试。之前已启动版本的当前进程状态没有本轮远程证据，不据此声称其仍运行或已退出。完整产品、视频、设备管理和配置保存尚未完成。
