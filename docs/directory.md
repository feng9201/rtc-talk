# 真实目录与目标模块

仓库根就是客户端根工程，不再套一层 client/ 或携带 server/。

| 当前目录 | 当前内容/限制 |
|---|---|
| include/rtc_client、libs/domain、libs/video | 保留状态机、操作登记、关麦 gate、帧布局/租约/预算组件 |
| libs/protocol、libs/signaling、libs/logging | 协议/RPC/WS/WSS/日志适配组件，不等于完整会话控制器 |
| cmake、scripts | 客户端依赖、工具链、组件构建检查；无服务端部署脚本 |
| third_party/log-cpp、adapters/log-cpp | 受控日志 SDK、manifest、许可及自有封装；无私有源码 |
| tests/unit、tests/integration | 正常产品组件测试，必须继续维护 |
| docs、plan | 客户端要求、架构、协议契约、事实和分阶段验收 |
| experiments/interop | 原型 CLI/媒体 worker、SDK/audio probes；独立 CMake，不是产品 |
| build | 忽略目录，产品和 experiments 使用不同 binaryDir |

下一步按架构落地 apps/rtc-talk、libs/application、libs/engine、libs/client_api、
libs/client_gateway、libs/media、libs/platform/rk、libs/ui。它们尚未交付，当前不创建空壳
目录或 stub target 冒充实现。新 Engine 不能直接导入实验 Probe。

依赖固定 vcpkg baseline/triplet；SDK由环境导入，不引用其他业务的构建产物。
UI/gateway 只依赖公共 API；Engine 依赖 ports；platform/adapter 实现 ports。
产品 CMake 不得 add_subdirectory(experiments)；实验可单向复用客户端组件，不能反向依赖。
