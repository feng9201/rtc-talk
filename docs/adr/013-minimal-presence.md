# ADR013：正式全屏 GUI 的最小成员存在确认

状态：实施中。按用户最新限定，直接开发正式 GUI，不扩展 Demo。

窗口无边框全屏铺满、支持点击，增加显式退出按钮，不做缩放方案。成员只显示姓名/UID，不加入角色、权限或静音操作。完整业务仍保留在全局计划，不能提前塞进本轮。

Engine 私有适配读取 room.join.peers 和 peerJoined/peerLeft，转换为无 JSON/SDK 的成员快照。包含自己；peers 中出现自己的 UID 时去重。最多 64 人、UID/display 各最多 256 字节，超限/非法快照报告错误，不截断成误导性的名单。入房应答之前的成员通知暂存为至多 64 条类型化事件，基线验证后按顺序归并；离房/取消/断线清除，现有连接序号和 RPC ticket 过滤旧应答。

新增独立 C API 输出带 revision/generation/ready 的有界完整快照，不扩展既有 ABI 结构。ready=false 表示未就绪而非空房。SessionRuntime/FrontendSession 只读该 API，Qt 只按版本更新最小列表，不解析远端协议。角色与 peerUpdated 的业务展示不在本轮。

信令通知未携带 room_id，依赖同一连接的协议顺序及服务端 leave/重新 join 的边界；不宣称能识别服务端任意乱序跨房事件。尚未实现自动恢复，未来恢复必须重新取得权威基线。
