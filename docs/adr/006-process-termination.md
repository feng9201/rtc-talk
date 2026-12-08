# ADR006：进程信号与统一退出

状态：Linux 信号源已实现，主机普通/sanitizer 和 RK 板真实 SIGINT/SIGTERM 子进程集成验证通过；产品入口尚未交付。

进程主线程在任何 Engine/Qt/其他工作线程创建之前构造唯一 TerminationSource，阻塞 SIGINT/SIGTERM，由后续线程继承掩码。使用非阻塞 CLOEXEC signalfd；主线程通过 Poll 或 native_handle 接入正常事件循环，不安装异步 signal handler，不在信号处理器调用 C++/网络/日志/API。

源只返回无请求、已请求、错误，并锁存退出意图。应用在正常线程调用 SafetyMute 和同一个 C API Shutdown，受理、取消、leave/bye/close、截止时间及失败状态完全复用已有事务，不建立第二套退出协议。其他操作终态仍交给既有结果消费者处理，不由信号源偷取消费。

信号源必须在创建线程、所有工作线程停止后销毁，恢复之前的信号掩码；不能在进程已运行时随意创建/移交线程。仅支持可捕获的 SIGINT/SIGTERM；SIGKILL、崩溃及机器掉电不可能保证发送 bye，仍需服务端超时回收和部署 watchdog。此处不承诺底层 OS/第三方阻塞的硬超时。

集成测试先 exec 干净子进程，子进程安装源并通过公开 API 实际 WSS 入房；父进程只向自己创建的子进程发送 SIGTERM 或 SIGINT。检查正常退出码以及回环服务收到 leave/bye、成员清空。测试入口与生产组件分离，不把该子进程测试程序作为产品 CLI 交付。
