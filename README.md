# rtc-rk-client

独立的 RK3576 原生对讲客户端工程。仅开发客户端，不包含服务端、Node 工程或 Windows 工程。
沿用 `rtc-rk-win` 分支，无需重新建分支；保留 Git 历史不意味着保留服务端工作树。

## 交付目标与当前状态

最终交付是可操作、可维护、可发布的生产应用：RK 只采集/发送音频，接收播放远端音视频；
Qt UI、应用引擎、恢复、权限、诊断、打包和真实验收必须完整，客户端不依赖 Node。

**当前仅完成客户端仓库清理和架构重新基线化，尚未交付生产 Engine/API/UI。**
保留的基础组件是迁移起点，不因组件测试通过而宣称整个产品通过。
旧 `Probe` 只在独立 [互通实验](experiments/interop/README.md) 中保留，根构建不编译、不链接、不安装它。

- [必须遵守的需求](docs/requirements.md)
- [系统架构](docs/architecture.md)
- [目录与依赖方向](docs/directory.md)
- [API 契约](docs/api.md)
- [UI 架构](docs/ui.md)
- [阶段计划及验收](plan/development-plan.md)
- [当前状态与已知缺陷](docs/status.md)
- [硬件音频实测](docs/hardware-audio.md)

## 组件构建与测试

在本仓库根目录执行，基础测试无需 SDK/网络依赖：

```bash
bash scripts/check-host.sh host
bash scripts/check-host.sh host-asan
```

协议、日志和 WS/WSS 组件通过 vcpkg 固定版本依赖：

```bash
export VCPKG_ROOT=/your/approved/vcpkg
bash scripts/install-host-deps.sh
bash scripts/check-net.sh host-net
bash scripts/check-net.sh host-net-asan
```

这里构建的是组件及测试，不是可安装的完整应用。正常组件测试保留，不能用实验取代。
私有 log-cpp 只交付受控头文件、二进制 SDK 和 manifest，私有源码不入库；
需要重建时显式指定仓库外的 `LOGCPP_SOURCE_DIR`，遇到私有库问题先向用户求助。

## 清理与恢复

服务端、旧服务端计划、部署脚本、Node 配置、私有源及旧构建缓存已移出当前仓库。
清理前的 Git bundle、源码归档与未提交补丁保存在仓库外恢复目录；没有改写历史或远端分支。
服务端、Windows、旧 RK 和 sbdc 独立工程没有被修改。
