# ADR010：接收诊断统计

状态：已实现；真实 SDK/C API 计数增长已观察，听音与退出核对另行记录。

SDK GetStats 仅在媒体 owner 线程发起，独立 ref-counted callback 只保存 promise，不捕获后端地址；超时后的迟到回调不会访问销毁的接收对象。报告不可变，媒体线程筛选音频 inbound-rtp，再转换为项目拥有的 optional 指标。生产代码不依赖实验实现或第三方 JSON 序列化统计。

独立 portable 聚合器验证缺失值、有限非负 jitter、整数求和边界；允许有符号负丢包。每项指标仅在所有音频条目完整时有效，不输出部分合计。无条目时有效位清空，区别真正的零流量。条目上限 256，超出时本次聚合不可用；不泄露 track/SSRC/网络端点。

ReceiveSnapshot 携带统计，由现有有界 worker 和 generation 流转；新建后端重置序号，关闭清除统计。C ABI 新增独立结构与 audio_statistics 函数，原有 ABI 结构大小/布局保持不变。API 只读缓存；SessionRuntime/ProcessHost 不接触 SDK，只显示固定字段。

750ms 仅限制等待 callback future，不承诺 SDK proxy/OS 调用硬中断。未及时返回/返回 kTimeout 继续受既有健康检查控制。序号表示成功报告，不表示其中必有媒体；消费者依据有效位显示“不可用”，不要把没有数据诊断为零丢包或播放成功。

统计计数属于当前报告中现存入站流，不是整个会话永久累加器。换流或移除轨道可能下降；当前不输出速率/丢包率，也不通过网络计数给声学结论。
