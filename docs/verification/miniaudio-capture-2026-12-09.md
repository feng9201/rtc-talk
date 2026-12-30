# miniaudio本地采集接入 — 2026-12-09

## 需求与范围

用户确认测试板192.168.20.86的card1 rockchip-es8311-1可采集，提供命令`arecord -D hw:1,0 -t wav -f S32_LE -r 48000 -c 2 -d 10 /tmp/mic.wav`；无私有采集封装，建议miniaudio。用户明确“先完成采集接入，房间听音稍后安排”。本轮未入房、未播放、未改服务器/系统服务/混音器，没有把采集当双向对讲。

## 实现

- 固定miniaudio0.11.21官方源码，取自现有vcpkg下载缓存并按portfile SHA512核对。只在本工程编译，不使用sbdc构建产物。来源、许可证及hash在third_party/miniaudio/manifest.json。
- 显式原生ALSA S32/48000/2，禁止自动格式/声道/采样率回退，初始化后核对实际native参数。稳定硬件身份为hw:CARD=rockchipes83111,DEV=0。
- 转换输出S16/48000/1，480帧/10ms。独立AudioCapture生命周期，默认OutputOnlyDevice路径保留。
- 真实CaptureDevice→WebRTC AudioTransport；先创建Peer等SDK注册回调，再启动采集。默认MicrophoneGate关闭，数据块统计取门控前的真实PCM，向SDK输入受门控，音频sender未创建。
- 可选audio_capture配置、新增rtc_client_v1_capture_snapshot、Frontend缓存、GUI只读采集状态及脱敏诊断。缺失计数有available标志，JSON为null；计数快照有界读取且一致，不阻塞音频线程。
- 输入无效不改默认设备、不静默回退；设备/格式/转换错误可见。停止先关闭门控、等待回调静止，再释放factory/设备。

## 真实证据

1. arecord S16/16k/mono录音不构成麦克风无效证据；通知与实际开始曾有审批/连接时差。对齐板端开始回执后，按用户S32命令录10秒，两声道持续有效且相同，约-31.4dBFS。文件仅在/tmp，未进仓库。
2. miniaudio产品后端测试`/tmp/rtc-miniaudio-check.6RJWEcnQ`：3秒300块、144000样本、143456非零、peak7734；Stop后回调与样本数不再增加，Restart通过。
3. 初版SDK桥接提前Start返回自身Device(2)。源码核对M146首次Peer才注册回调，修正启动点后`/tmp/rtc-capture-bridge.lYYdT9Te`两轮通过：200/201块、96000/96480样本、95481/95962非零。两轮释放后重开同一输入成功；无播放，发送门控关闭。
4. 后续收敛采集计数一致性与停止/回调错误的门控关闭；最终检查结果追加在本节末尾，不覆盖历史数字。

## 软件验证与边界

完整主机47项回归通过（24.73秒），此前10项定向回归通过。最后计数一致性/状态调整后执行相关定向回归；RK正式GUI及真板测试目标构建通过，最终结果见下方记录。

没有进行实际房间上行听音，没有声称PTT/主持人权限、AEC、音频恢复/Auto双路径发送或生产准入完成。正式GUI采集状态已接通；板端本轮运行产品组件测试，未部署或启动新版GUI入房。旧输出配置保持不变。

## 配置与接续

保留已有合法audio_receive/endpoint等配置，加入以下片段启用本地采集：

```json
{"audio_capture":{"device_identity":"hw:CARD=rockchipes83111,DEV=0"}}
```

当前捕获依赖共享媒体宿主，要求同时配置audio_receive；关闭接收配置时会同步取消采集配置。既有默认播放设置保存会保留合法采集配置，已补回归。删除audio_capture字段即回到不采集路径，不能以null代替。

后续按用户安排接本地音轨/Opus sender、SFU发布/P2P发送、权限与切换门控，再做Windows端真实听音。原连接页和生产故障矩阵仍保留，不因本轮采集接入取消。

最终软件检查：47项完整主机回归通过；计数一致性/C ABI/诊断/UI相关8项定向通过；连接设置输入标识编辑的3项定向通过。RK正式GUI和采集回归目标构建通过。216文件风格检查与git diff --check通过。10ms是PCM块长度，不是端到端延迟证明，AEC/双工延迟仍未验收。

最终真板回归（最新计数一致性与GUI配置代码构建后）：`/tmp/rtc-capture-final.tqTElOMk`，原生采集307块、147360样本、146829非零，peak5701，停止/重开通过；WebRTC桥接两轮均201块、96480样本，非零95957/95959，初始化成功且释放重开通过。全程不入房、不播放，测试结束释放设备。
