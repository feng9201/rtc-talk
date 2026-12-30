# rtc-talk RK 客户端

基于 **C++、libwebrtc M146、Qt Widgets、Rockchip MPP 与 Wayland** 的 RK3576 原生客户端。代码仓库为 `feng9201/rtc-talk`，当前客户端分支为 `rtc-talk-rk`。

RK 接收远端音视频，不采集摄像头、不发送视频。已确认 card1 的 S32／48kHz／双声道采集；通过显式配置可启用 miniaudio 本地采集并转换为 S16／48kHz／单声道送 SDK。上行发布尚未接入，GUI 保留禁用的发送入口。目标是完整生产应用，现阶段尚未通过全部生产准入。

## 代码、实现与验收状态

早期已提交基线为 `f30d685`；2026-12-08按用户要求将此前保留在工作树的正式 GUI、Engine、媒体、测试和设计资料统一纳入源码提交。以下能力按已有验证记录说明，源码已提交不等于全部生产准入通过。

- 正式 Qt GUI、虚拟键盘，开发 `/dev/token` 与手动 Token 入口；默认验证 TLS，开发明文连接需显式授权。
- 产品媒体模式仅 **Auto／仅 SFU**；Auto 内部支持两人 P2P、第三人加入切 SFU，已有真实验收。
- H.264 接收 → MPP 硬解 → DMA-BUF → Wayland 视频底层；Qt 确认的视频区域透明。
- 共享大画面、下方摄像头缩略条、左上角姓名；同一成员摄像头与共享同时呈现、独立启停已有真实验收。
- 房间筛选／聚焦、设备音量同步、状态与脱敏诊断导出页面已获用户确认。
- SFU 断线恢复已有真板记录；P2P／TURN／半开故障、长期资源、安装升级与完整双向语音仍未全部验收。

不做身份偏好和布局偏好持久化，不做触屏适配。2026-12-09 用户已恢复采集任务，房间听音后续安排；原音频故障专项不自动恢复，已验收页面不重复测试。共享重开进一步提速暂停、Auto 切换性能专项跳过，不自动恢复。

## 三端共享文档子模块

[rtc-talk-docs](https://github.com/feng9201/rtc-talk-docs) 由 server、win、rk 共用。本工程已有 `docs/` 架构／API／UI／验证资料，因此共享库接入为 **`shared-docs/`**，保留现有工程文档路径。

| 入口 | 用途 |
| --- | --- |
| [共享文档说明](shared-docs/README.md) | 三端目录约定 |
| [RK 最新计划](shared-docs/plan/rk/README.md) | 当前能力、未完成任务顺序及方案索引 |
| [RK 最新交接](shared-docs/handoff/rk/handoff.md) | 工作树状态、接续与限制 |
| [RK 问题 Wiki](shared-docs/wiki/rk/wiki.md) | 根因、处置与证据 |
| [系统架构](shared-docs/plan/rk/design/architecture.md) | 分层与职责 |
| [目录结构](shared-docs/plan/rk/design/directory.md) | 模块与依赖方向 |
| [API 契约](shared-docs/plan/rk/design/api.md) | 版本化边界 |
| [UI 架构](shared-docs/plan/rk/design/ui.md) | 正式 GUI 与视频区域 |
| [验证记录](shared-docs/plan/rk/design/verification/) | 软件、真板和用户确认分别记录 |

首次检出：

```bash
git clone --branch rtc-talk-rk --recurse-submodules https://github.com/feng9201/rtc-talk.git
cd rtc-talk
```

已有工作区初始化或同步父仓库固定的文档提交：

```bash
git submodule update --init --recursive
```

`shared-docs` 是独立 Git 仓库。修改文档时先在子模块提交、推送，再在父仓库提交和推送指针；普通 `git pull` 不保证更新子模块工作区。主动跟进文档库最新版本前先确认子模块工作区干净：

```bash
git -C shared-docs pull --ff-only origin main
git add shared-docs
git commit -m "docs: update shared documentation revision"
```

后续 RK 共享文档维护在子模块的 `plan/rk/`、`handoff/rk/`、`wiki/rk/`。本轮保留本地 `plan/`、`docs/` 和 `handover.md`，不删除既有资料；迁移快照中的早期能力描述以最新计划、交接和实际实现为准。口令、Token、私钥及私有库源码不放入共享文档。

## 架构与目录

调用链：**UI／CLI → FrontendSession／应用接口 → 版本化 C API → Engine → ports／adapters**。入口只做参数与装配；媒体协调、生命周期及恢复不堆在 main 或 GUI。

```text
apps/               正式 CLI／Qt 应用入口
include/rtc_client/  公共类型、C ABI 与模块接口
libs/               应用、Engine、信令、媒体、视频及 UI 实现
adapters/log-cpp/   受控日志 SDK 适配
cmake/              工具链、triplet 与链接检查
scripts/            依赖、构建与风格检查
tests/              单元、集成与设备验收
experiments/        独立实验，禁止混入生产构建
shared-docs/        三端共享文档 Git 子模块
docs/、plan/        原有设计、计划与验证资料，保留兼容
```

本仓库只维护 RK 客户端，不混入 server、Node 或 Windows 工程。参考工程只读使用；log-cpp 交付受控头文件、二进制 SDK 与 manifest，不提交私有源码。遇到私有库接口、版本、依赖、编译或运行问题，先向用户报告事实并求助。

## 构建与测试

基础组件无需媒体 SDK，在本仓库根目录执行：

```bash
bash scripts/check-host.sh host
bash scripts/check-host.sh host-asan
```

信令、日志与 WS／WSS 组件使用固定版本 vcpkg 依赖：

```bash
export VCPKG_ROOT=/your/approved/vcpkg
bash scripts/install-host-deps.sh
bash scripts/check-net.sh host-net
```

正式 GUI 依赖 Qt，RK 接收媒体还需要已验证的 M146、MPP、Wayland 和对应交叉工具链。`RTC_WITH_SIGNALING`、`RTC_WITH_QT_UI`、`RTC_WITH_AUDIO_RECEIVE`、`RTC_WITH_MPP_H264`、`RTC_WITH_WAYLAND_VIDEO` 为显式选项，**默认 preset 不等于完整正式 GUI 配置**。准确依赖及构建参数以当前工作树 CMake 与 [架构／交接](shared-docs/handoff/rk/handoff.md) 为准，不通过修改私有 SDK 绕过问题。

已有合格配置的工作区可以增量构建：

```bash
cmake --build build/rk3576-net --target rtc-talk-ui -j2
```

该命令不负责初始化 SDK、vcpkg 或 GUI 构建选项。干净机复现与正式安装包仍须独立验证；组件测试、RTP 计数及 Qt-ready 不替代实际音视频和业务验收。自有 C++ 遵守项目 `cpp-style-guide.md`。

## 真板与后续工作

RK 联调使用独立 `/tmp` 目录，不能覆盖 `/data/nvrgui`、系统库或修改系统服务／混音器。本次文档接入不部署或重启测试板。历史声卡索引、PID 和 `/tmp` 路径不当作当前设备状态，重新联调先核对完整设备身份和实例。

下一步按计划推进连接页收尾、恢复／生命周期矩阵、视频边界、生产打包与安装回滚、受控稳定性测试。本地采集已接入，后续仍需上行发布、房间听音、APM／AEC、双向对讲及完整 PTT／主持人业务；不得宣称当前已完成生产交付。

采集实现、显式配置及真板证据见 [miniaudio 采集记录](docs/verification/miniaudio-capture-2026-12-09.md)。默认不配置输入，不改播放设备或混音器。
