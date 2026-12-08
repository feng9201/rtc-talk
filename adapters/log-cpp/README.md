# 日志 SDK 封装构建

私有 log-cpp 源码由用户提供，放在当前客户端仓库之外，通过 `LOGCPP_SOURCE_DIR` 指定；不复制或提交私有源码。

## 依赖归属

- [封装构建清单](vcpkg.json) 已声明 spdlog，fmt 由 spdlog 传递引入。
- 固定 baseline `d4d39d71b3e6dd7536592c36ab2f7e84a8a64942` 对应 spdlog 1.11.0、fmt 9.1.0#1。
- log-cpp 自身通过 `find_package(spdlog CONFIG REQUIRED)` 和 `spdlog::spdlog_header_only` 传递依赖包含目录、宏定义和链接配置。
- 客户端根清单消费预编译 C SDK，不需要 spdlog/fmt；不能拿客户端 `host-net` 的 include 目录替代日志封装依赖。

## 仅验证，不替换 SDK

先设置 `VCPKG_ROOT`、`LOGCPP_SOURCE_DIR`；源版本必须为 `d8062b7a74c86028a3a927e76e590f986ce7267b`。在客户端根目录执行：

```sh
bash scripts/build-log-sdk.sh host --verify-only
```

脚本会用 vcpkg 安装固定依赖，再用 CMake 编译 log-cpp 和封装；产物仅在 `build/log-sdk-host/`，不安装到 `third_party/`。RK 验证可使用 `rk3576 --verify-only`，并设置 `RK3576_HOST`。本次只完成主机日志封装验证，不宣称新日志库已上板验收。

省略 `--verify-only` 会按既有脚本行为更新受控 SDK 的库、头文件及 manifest；仅验证时必须带此参数。

## 本次结果

主机封装编译链接通过；直接链接新库的 C ABI 测试通过。对测试进程临时设置 `LD_LIBRARY_PATH` 后，确认实际加载新产物，log_abi、rpc、logging、transport 四项均通过。没有修改系统库搜索路径、服务器配置、私有源码或已交付 SDK。
