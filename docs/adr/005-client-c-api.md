# ADR005：版本化客户端会话 C API

状态：会话 ABI v1 已实现，经主机和 RK 板 C 调用/WSS 集成测试验证；只公开已有会话能力，不提供尚未实现的媒体接口。R1 尚未整体完成。

采用 rtc_client_v1_* 导出、独立共享库及不透明句柄。结构携带 struct_size/abi_version，整数使用固定宽度，字符串采用指针与字节数；跨边界不传 C++ 类型、异常、回调、SDK 指针或秘密快照。输入调用时复制，输出由调用者拥有。销毁必须与所有调用互斥，其余调用可并发；不在音频实时线程使用。

Create 只接受既有严格配置格式，生产 WSS 验证保持开启。身份由部署方提供，凭证通过独立缓存替换/清除接口注入。后续用户指定的 /dev/token 集成与独立命名 create_development 见 [ADR007](007-application-host.md)，普通 Create 的默认限制不变。Connect 使用创建时固定端点，不能通过命令重定向凭证。

Submit 只返回请求编号，表示进入 API 受理队列；poll_submission 返回 Engine 的受理结果，operation_id 非零才表示操作已被接受。取走受理结果后普通请求编号失效；operation_id 后续对应唯一终态，复用关闭事务例外明确标 reused。poll_result 返回终态；无结果和仍等待采用独立状态，不误报成功。

API 待取受理结果有界，Shutdown 使用独立保留位置并复用同一个请求编号。取结果缓存只在空时从 Engine 搬运，大小不超过 result_capacity+1；缓存非空时拒绝普通新提交，避免 API 搬运绕过结果背压。Shutdown 与 SafetyMute 不受普通队列满阻塞。所有分配和依赖异常在 C 边界转成固定错误。

无回调，避免事件重入销毁。应用应 Shutdown、取走受理/终态、核对清理结果再 Destroy；Destroy 是兜底关闭和加入线程，不保证已被调用者丢弃的结果仍能读取。凭证 Clear 只影响未来读取，注销时仍需 SafetyMute/Shutdown 协调。SIGTERM 通过正常线程提交相同 Shutdown，不在异步信号处理器调用 API。

验证包括真正 C 编译/链接、大小/版本/未知命令/坏字符串、队列与 Shutdown 保留、真实 WSS 会话、清理及共享库导出范围；后续再扩展应用生命周期接线和媒体能力。
