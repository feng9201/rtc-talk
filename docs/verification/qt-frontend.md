# 首个 Qt 接收界面

日期：2026-11-10。当前交付范围为首个可操作页面和后台前端宿主，不是完整 UI 或生产发布。

## 已实现

独立 rtc_frontend 负责单后台线程、配置、显式开发认证和 SessionRuntime 所有权。一个 Start 槽，重复启动拒绝；Stop/Close 不依赖普通队列，认证取消读原子标志，会话退出继续走 C API Shutdown。Runtime 析构返回后才公布 Finished，窗口等待前端关闭后再结束事件循环。

rtc-talk-ui 的入口只调用 Qt 进程宿主，窗口只投递类型化请求和读取快照。配置/用户/房间/显示名、入房/离房、错误、输出身份/配置音量、接收状态/统计均有实际实现。没有本地音轨、采集或发送 PC；麦克风显示未验收。数字音量可在入房前覆盖，运行中不能热调；没有把该限制隐藏为可用功能。

## 主机验证

Qt 5.12.8 实际 Widgets 离屏测试：点击入房按钮触发后台配置失败，界面显示错误、重新启用启动按钮，窗口关闭等待宿主释放；测试保存窗口截图并已检查。真实回环服务测试 FrontendSession 认证/入房/Stop/再次 Start/Close、代际 1/2、成员清理、重复启动拒绝。

最终针对性 coding_style、qt_window、application_host、settings 四项均通过；application_host 的 ASan/UBSan（默认泄漏检测）通过。89 个源文件规范检查通过。Qt 平台库没有声称经过 sanitizer 插桩，本轮未重新执行全套 CTest 或稳定性测试。

## RK 构建与启动

用户提供工具 `/opt/rockchip/rk3576/host/bin/qmake`，查询版本 5.15.11；开发包实际存在于工具链 sysroot/usr/lib/cmake。CMake 直接使用这套目标 Qt，不链接 sbdc 业务库，不复制其构建产物，也不使用其 allow-shlib-undefined 等链接开关。

```sh
cmake -S . -B build/rk3576-net -DRTC_WITH_QT_UI=ON \
  -DQt5_DIR=/opt/rockchip/rk3576/host/aarch64-buildroot-linux-gnu/sysroot/usr/lib/cmake/Qt5
cmake --build build/rk3576-net --target rtc-talk-ui -j2
```

沿用本机已批准的交叉工具链/依赖缓存；新机器须先配置对应 preset 和 SDK，不能仅靠上述增量命令生成环境。

实际部署 `/tmp/rtc-ui.arAXHJ71`，使用已有 Qt/Wayland/系统库；私有 runtime/wayland-0 链接现有 `/run/wayland-0`。旧 CLI PID 2883 已退出：记录到的退出码为 5、error=8/cleanup=0/transport_closed=1，对应凭证到期路径，不能标记为退出码 0；card0 播放 closed。

首次窗口 PID 19271 正常启动，但默认 `/usr/lib/fonts` 不存在。字体查找请求一度被拒绝，未改系统；用户随后指定 `/usr/share/fonts/source-han-sans-cn/SourceHanSansCN-Normal.otf`。正常退出首次窗口（exit=0），以进程级 QT_QPA_FONTDIR 指向该目录重启。

字体修正后的首次窗口 PID 21433，stderr-fonts.log 为 0 字节；预填 rk-client、输出 card0/25%，UID rk-ui-arAXHJ71，显示名 RK UI，未自动入房或采集。此时请求了用户交互确认。该窗口随后已关闭，当前状态以下节独立示例记录为准。

## 用户要求的独立自动操作示例及听音确认

用户随后明确要求“写一个 demo 勾选 dev/token，并进入对讲房间”。实现于独立 `experiments/qt-demo`，独立 binaryDir `build/qt-demo-rk`。它单向复用产品窗口/FrontendSession，通过 QTest 实际点击开发认证复选框和入房按钮，不复制协议、认证或媒体逻辑；产品构建不导入示例，不自动入房。

正式窗口新增实际开发认证复选框，默认未选或由显式 --development-auth 初始化；未选时不受理入房。主机真实 Widgets 测试已覆盖取消勾选禁用入房、重新勾选恢复按钮、配置错误和异步关闭。

此前等待操作的字体版窗口已正常退出（exit=0），card0 释放。随后示例部署到 `/tmp/rtc-qt-demo.YGIAqeAD`，使用板端现有 Qt5Test 5.15.11、用户提供字体目录和私有 Wayland runtime；UID rk-qt-demo-YGIAqeAD，房间 rk-client，显示名 RK UI demo，输出 card0/25%，采集关闭。启动 supervisor=23119，实际 demo PID 由该目录 demo.pid 记录；未凭空填写 PID。后续日志/截图读取命令被拒绝，因此不声称已下载或检查板端截图。

用户实际确认：**“可以看到窗口，进入房间后正常听到房间声音”**。本次真实窗口显示、自动 UI 入房及当前听音通过；尚未得到板端离房按钮与最终关闭的用户确认，不能标完整 UI 或长稳通过。示例按当前要求保持运行，退出需核对该目录 PID/exe 并走正常关闭。

完整成员/权限、运行时音量、设备管理/热插拔、视频、自动恢复及发布打包仍待完成。OS/SDK 回收硬阻塞需 watchdog，窗口不会提前显示资源释放来伪装成功。
