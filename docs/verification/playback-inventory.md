# 正式 GUI 播放设备选择与真实枚举

日期：2026-11-10。

## 软件检查

- 主机正式 Qt 页面、PlaybackSelector、C ABI、导出清单、配置编辑与规范检查 6/6 通过：`ctest --test-dir build/host-net -R '^(playback_selector|qt_window|client_api|client_api_exports|connection_settings|coding_style)$' --output-on-failure`。
- 补充 UTF-8 身份往返保护及无后端 C ABI 输出不变检查后，受影响的 playback_selector、client_api、client_api_exports、coding_style 4/4 通过。
- 选择器通过可注入类型化库存边界检查未知当前设备保持原值、刷新不改配置、重复/default 排除、程序同步不触发写入、用户明确选择才修改标识、禁用状态保护。注入库存仅为组件测试，不作为真实设备证据。
- 正式窗口检查实际刷新后台任务及无后端提示；主机没有媒体 DSO 时返回 UNSUPPORTED，不伪造成功空列表。
- 新增 C API 接口接受版本化结构，失败不改输出；导出检查只允许十六个版本化函数。旧状态数值与既有结构保持不变。

## 真板证据

RK 正式 `rtc-talk-ui` 与 `rtc_playback_inventory_test` 交叉构建成功。测试部署到板端独立 `/tmp/rtc-product-inventory.jIHnTrsb`，由产品 C API 调用媒体后端，不通过 Demo。测试进程输出 PASS，退出码 0：

```
devices=4 unavailable=2
default
rockchip-es8311, dailink-multicodecs ES8311 HiFi-0-Default Audio Device
rockchip-es8311-1, dailink-multicodecs ES8311 HiFi-0-Default Audio Device
rockchip-hdmi, rockchip-hdmi i2s-hifi-0-Default Audio Device
```

脚本先要求所有已存在 PCM 状态为 closed，再执行一次产品库存查询。执行后 card0/card1/card2 的 pcm0c 与 pcm0p 六项状态全部 closed。未开始播放、录音或网络会话，未修改服务、系统库或混音器。GUI 将 default 排除；unavailable_entries 是 SDK 名称查询失败计数，不等于新发现的物理设备数。

## 限制

本轮未部署新版 GUI，尚无板端下拉交互证据。枚举不等于设备可发声；只保留用户此前对 card0 接线的实际听音确认，不声称 HDMI 等均已验收。设备选择作用于配置草稿，保存后下次入房生效；未实现热插拔恢复、在房切换或麦克风采集。
