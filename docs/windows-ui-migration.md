# Windows GUI → RK：逐页迁移

2026-11-10。设计基准为 [HTML V1.1](ui-design/index.html)，每完成一页交给用户验证，再推进下一页。不能以入口名称、编译或软件测试通过代替 GUI 验收。

## 当前交付：入房页，等待用户验证

- `libs/ui/prejoin_page.cpp`：独立双栏页面，主表单、两种认证方式、播放设备及滑块/百分比；文件与 CA 等信息进入连接设置窗口。
- `libs/ui/desktop`：移植 Windows theme、pill、icon_button、control_button、segmented_control 与主题/下拉图标；移植来源和原始文件哈希见 windows-ui-source-map.json。保留 Windows 色彩和组件结构，字体适配板端 Source Han Sans CN，命名空间、头文件保护及格式遵守本仓库规范。
- 当前已确认的播放配置启动时后台读取并枚举设备；设备完整标识仍用于保存和后端匹配，显示名称不充当身份。
- 麦克风选择保持可见、禁用，并显示采集设备待确认；不启动采集。摄像头及屏幕采集入口移除。
- 手动 Token 默认隐藏，可切换显示；不随配置保存、不进入快照/日志，启动受理后清除输入。当前服务是 JWT，沿用 Windows 的 exp 到期投影思路，以 exp 减 5 秒及至多 24 小时限制本地会话寿命。此解析不验证签名、不授予身份或权限；认证和房间权限由服务器判断。无 exp、已到期或非法格式在本地拒绝。不声称支持任意无到期信息的 opaque Token。
- FrontendSession 支持开发认证与手动 Credential 二选一；手动路径不请求 /dev/token，沿用 TokenCache 与会话统一退出。
- 保存作用于连接和播放配置；设备用户、显示名、房间的跨启动偏好持久化尚未实现。本次部署通过启动参数预填。

## 后续页面

房间页仍是迁移中的内容，本轮不宣称其按 HTML V1.1 完成，也不进行新一轮音视频或成员验收。待入房页反馈收敛后，迁移房间主舞台、麦克风不可用按钮、成员/人数、播放控制与侧栏状态。视频后端、采集硬件与恢复等分别保持原有未完成状态。

## 本轮检查与部署

- 主机 coding_style、manual_token、playback_selector、qt_window：4/4 通过。
- application_host：本机真实回环 1/1 通过。首轮 sandbox 禁止监听导致 Operation not permitted，授权后同一测试通过；未修改代码规避。覆盖手动 Credential 建连而无 dev.token 请求，再切回开发认证及统一回收。
- RK rtc-talk-ui 构建成功。
- 板端 `/tmp/rtc-prejoin-review.itA9gEY4`，PID 28208，正式 rtc-talk-ui 已启动，启动参数不含 --join-on-start。预填 rk-client、rk3576、card0 对应完整标识、25% 增益；全部六项播放/采集 PCM closed，未播放、未录音。
- GUI SHA256：`14b3b8783cca038d7bb5976a6fdb8ca729f916d24732a2b926fc9e697c71ff69`。
- 控制台仅观察到 Wayland 不支持 requestActivate 提示；启动检查时进程存活，没有退出文件。不据此声称物理屏幕/鼠标交互或用户验收已经通过。

### 入房页反馈：中文显示名乱码

用户反馈启动显示名 RK 后中文乱码。启动脚本含 UTF-8 中文，但板端未设置 LANG/LC_*；Qt5 默认命令行解码依赖 locale。修复为 QApplication 创建前明确设置 UTF-8 codec，不修改系统 locale。新增回归先用 ASCII codec 复现损坏，再验证 Qt QCommandLineParser 精确得到“RK 终端”。主机与板端 LC_ALL=C 回归均 PASS。板端新版部署 `/tmp/rtc-prejoin-encoding.iNRI3cg5`，待机启动，等待用户复核屏幕显示；没有字体替换或音频行为改动。

### 房间页音频范围：等待用户验证

2026-11-10，页面构造独立到 room_page.cpp；底栏采用音量滑块、百分比、待应用/应用中/已应用/失败状态，静音按钮提交同一增益命令并在实际成功后保留上次非零增益。新会话按 generation 重置音量草稿，避免旧房间未应用值误显示到重入会话。

麦克风按钮及设备面板输入设备保留禁用状态，并明确采集设备待确认。设备/状态页展示后台快照；成员列表与头像卡片同源，断线/离房清除旧成员。离房先确认，再走既有停止/回收路径。

主机 room_page、qt_window、coding_style 3/3 通过；RK 正式程序构建成功。房间组件测试覆盖两人→一人→不可用时列表及卡片清除，滑块百分比以及麦克风禁用；不把注入组件数据当真实房间证据。真实音量生效、听音和远端成员变化留给用户本轮验收。

新版部署 `/tmp/rtc-room-review.a6HPpYce`，GUI SHA256 `4a1dad371c6de21ff279888b147d3319db1b73ad40895645574d159480233f24`。正常关闭已识别旧测试实例后启动新版，从入房页待机，不自动播放或采集。视频解码、视频筛选/聚焦及自动恢复等尚未实现，不宣称完整房间功能或生产应用验收完成。


### 用户房间页反馈

用户对上一轮房间页反馈“验证通过”，继续视频开发。该反馈不扩展到尚未接入的视频、采集或硬件异常恢复。
