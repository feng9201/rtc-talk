# 接收诊断统计验证

日期：2026-11-10。采集关闭，无参考音或合成音源；真实房间 rk-client。

## 实现与自动验证

SDK M146 GetStats 在接收 worker 中调用；future 最多等待 750ms，回调只拥有自身 promise，不捕获后端地址。只提取 audio inbound-rtp 的 packets_received、bytes_received、packets_lost、jitter，转换为项目类型后聚合。

每项指标独立有效位；缺字段、无音频条目、非法 jitter、整数溢出不伪造零值或部分合计。允许负丢包，多流抖动取最大值，聚合上限 256。新增独立 audio_statistics C API 和结构，原有公开结构保持 ABI 不变；API 只读缓存。主机实际 C 调用测试检查版本、扩展输出保护与无统计时的不可用状态。

host-net 22/22、host-net-asan 22/22 通过（ASan/UBSan，默认泄漏检测）；预编译 SDK 不在主机插桩范围。DSO 继续严格链接，无系统 OpenSSL 依赖，仅两个内部导出；C API 限制为 13 个版本化函数。

## 真板实测与当前听音边界

目录 `/tmp/rtc-statistics.GT98j0Sn`，uid `rk-statistics-GT98j0Sn`，显示名 RK-statistics。启动前无旧 rtc-talk/rtc-cli，card1 播放 closed。

第一轮 gain=0.25，PID 30837。初期成功报告 sample=31–36，但没有可识别音频入站条目，有效位 0；未将其解释为真实零丢包。请用户重新听后，后续报告出现 streams=1、available=15：sample 134–137，packets 1923→2074、bytes 155515→167750、lost=1、最大 jitter=0.002–0.003 秒。

用户反馈“刚开始听到了，后面没听到”，要求提高至 40%；不能将第一轮标为持续播放正常。停止前 sample 295–297 仍有 packets 9938→10038、bytes 801556→809736、lost=1、jitter=0.003 秒。接收包增长不能证明声音内容或物理输出正常，初期无条目的根因也未确认。

第一轮精确匹配 exe 后发送 SIGTERM，实际 wait 退出码 0，stopped/error=0/cleanup=0/transport_closed=1，card1 播放 closed。随后同 UID 启动第二轮，gain=0.4，PID 31886；未重复入房或写硬件混音器。sample 10–13：packets 438→589、bytes 35457→47688、lost=0、jitter=0.003 秒、available=15、streams=1，stderr 为空。该轮听音结果和最终清理仍待核对。

第二轮用户反馈未听见并要求停止播放、自测扬声器。因此本轮持续听音未通过。按要求仅向 exe 路径匹配的 PID 31886 发送 SIGTERM，实际 wait 退出码 0，stopped/error=0/cleanup=0/transport_closed=1；进程 exe 消失、card1 播放 PCM 确认 closed。此后不自行重启播放或占用设备，等待用户扬声器检查结果。

两轮配置均为 card1 完整身份、48kHz S16_LE 双声道，报告 connected=1/playing=1/recording=0；第一轮运行核对 card0/card1 采集 PCM 均 closed。

| 实际部署产物 | SHA256 |
|---|---|
| rtc-talk | bd5ae98494685240eadce8e175db1f49da950735ba391fdcef83d3d110c0f95a |
| librtc_client_api.so.1.0.0 | a65ff65211f7ffc5ee36867dfdadc4d2a775d704facada9f3c24b012c8b1044b |
| librtc_audio_receive.so.1.0.0 | 546977cd23bc461c3e69b498ec1aafba93103e25d2c2fde44282e6a6d0e11fe2 |

## 用户确认接线变化后复验

用户明确说明排查麦克风时已将扬声器安装到 card0，要求 card0/25% 重新测试。先核对旧客户端均已退出、card0 播放/采集 PCM closed；复用同一套应用和库，不修改 SDK 或硬件混音器。配置改为完整身份 `rockchip-es8311, dailink-multicodecs ES8311 HiFi-0-Default Audio Device`、channels=2、gain=0.25，同一 UID/房间启动，PID 2883，日志 stdout-card0.log/stderr-card0.log。

card0 实际 S16_LE / RW_INTERLEAVED / 48000Hz / 2 channels / period 480 / buffer 1920。sample 8–11：packets 337→487、bytes 26751→38901、lost=0、jitter=0.003–0.004 秒，streams=1/available=15，connected=1/playing=1/recording=0/error=0；stderr 为 0 字节，card0/card1 采集 PCM 均 closed。

用户明确确认：**“能持续听到，声音正常”**。因此本次 card0/25% 配置的真实下行听音通过；当前扬声器映射以 card0 为准，原 card1 记录仅代表当时接线。不能将接线改变后的 card1 无声归因为 SDK 统计失败。初期统计无条目的具体原因仍未确认。

本次仍保持运行供用户使用，尚未记录此 PID 的最终退出；结束测试时须精确核对 exe 后正常 Shutdown 并确认释放。统计增长和本次听音均不代表双向/APM、自动恢复或长稳通过。
