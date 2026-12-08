# rtc-talk 服务端

RTC 对讲项目的服务端工程，基于 **Node.js 22+、TypeScript、mediasoup 和 coturn**，为 Windows 与 RK 客户端提供认证、信令、房间、媒体模式协调及 SFU 音视频转发。

本文对应服务端工作树（当前分支 `main`）。Windows、RK 客户端各自维护代码；三端共用 [rtc-talk-docs](https://github.com/feng9201/rtc-talk-docs) 文档库，以本工程的 `docs/` Git 子模块接入。

## 当前能力与状态

- JWT 认证、WebSocket 信令、房间进出、成员状态、会话恢复、呼叫流程。
- SFU：Opus 音频、单层 H.264 视频；摄像头与屏幕共享按来源独立管理。
- P2P 控制与 SDP/ICE 转发、自动模式及 P2P → SFU 切换；PTT、主持人策略、发言权管理。
- 音量、主讲人推送，`/healthz` 健康检查、`/metrics` 监控，以及打包、部署和回滚脚本。

**2026-12-08 更新：**

| 提交 | 内容 |
| --- | --- |
| `253b806` | 修复消费者异步创建时并发复用同一旧 MID，导致重入后摄像头黑屏；增加取消、重订阅、失败及迟到结果隔离 |
| `9986c68` | 纳入既有可选 HTTP 下载代理、配套下载服务及计划记录 |
| `efe9e5e` | 接入 `docs` 共享文档子模块，并为原有文档增加迁移入口 |

MID 修复已完成类型检查、构建、ESLint 及 **15 个文件、91 项服务端测试**，包含真实 mediasoup worker 的并发订阅检查；已部署测试服务端并获用户双机复测确认。该结果不代表完整弱网、TURN、长稳或生产准入矩阵全部通过。

异常断线后默认保留会话 **60 秒** 供恢复，期间成员可能仍在房间；这与显式 `room.leave` 的行为不同，本次未调整该策略。详情见 [问题 Wiki](docs/wiki/server/wiki.md)。

## 共享文档子模块

| 入口 | 内容 |
| --- | --- |
| [文档库说明](docs/README.md) | 三端目录约定与维护方式 |
| [服务端计划](docs/plan/server/README.md) | 当前进度、后续顺序及方案索引 |
| [服务端交接](docs/handoff/server/handoff.md) | 代码基线、测试、部署、回滚及接续事项 |
| [服务端 Wiki](docs/wiki/server/wiki.md) | 问题现象、根因、修复与验收记录 |
| [信令协议](docs/plan/server/talk-protocol.md) | 客户端对接契约 |
| [服务端开发与部署方案](docs/plan/server/rtc-server-dev-plan.md) | 环境、架构及历史阶段记录 |

首次检出：

```bash
git clone --recurse-submodules https://github.com/feng9201/rtc-talk.git
cd rtc-talk
```

已有工作区初始化，或拉取父仓库后同步其固定的文档版本：

```bash
git submodule update --init --recursive
```

`docs` 是独立仓库，父仓库只记录其提交指针。修改共享文档时，先在 `docs` 内提交并推送，再在父仓库提交、推送更新后的指针；普通 `git pull` 不保证自动更新子模块工作区。需要主动跟进文档库最新版本时，在确认 `docs` 工作区干净后执行：

```bash
git -C docs pull --ff-only origin main
git add docs
git commit -m "docs: update shared documentation revision"
```

后续服务端文档维护在 `docs/plan/server/`、`docs/handoff/server/` 和 `docs/wiki/server/`。原 `plan/` 内容保留历史兼容，不再作为最新状态入口；历史文档里的阶段状态以最新计划和交接为准。环境口令、私钥及 Token 不写入文档或仓库。

## 目录

```text
server/             TypeScript 服务端源码与测试
  src/              认证、信令、会话、房间、媒体与 HTTP
  test/             单元、并发、信令及真实媒体集成测试
tools/bot/          联调机器人
scripts/            mediasoup worker 获取与校验
deploy/             Node22 开发容器、coturn、打包、部署及 systemd 配置
docs/               三端共享文档 Git 子模块
plan/               迁移前的方案与历史文档
release/            本地生成的发布包，不作为源码交付
```

## 开发与验证

需要 Linux、Node.js 22+、npm，以及与锁文件版本匹配的 mediasoup worker。项目通过 `scripts/fetch-mediasoup-worker.mjs` 获取并校验官方预编译 worker；版本以 `package-lock.json` 为准，本轮验证使用 mediasoup **3.30.1**。

在满足运行条件的 Node22 环境、仓库根目录执行：

```bash
# 避免 mediasoup 安装脚本自行编译，由本项目 postinstall 获取受控 worker。
MEDIASOUP_WORKER_BIN=/dev/null npm ci
export MEDIASOUP_WORKER_BIN="$PWD/.cache/mediasoup-worker/mediasoup-worker"

npm run typecheck
npm test
npm run build

# 本地开发认证模式；生产环境不可照搬此配置。
TALK_ENV=dev npm run dev
```

真实媒体集成测试会启动 worker、监听本地端口，需要相应网络权限。开发环境 Node 版本过旧时使用 [现有 Node22 容器方案](deploy/docker/compose.yaml)，不要直接替换共享开发机的全局 Node。

容器入口为 `deploy/docker/dev.sh`，需要 Docker 与 Compose v2。使用前核对其 `.env`、用户 UID/GID及实际源码挂载目录：现有 `wdz-talk-dev` 可能挂载另一份工作区，不能据此认定已构建当前代码。

## 配置与接口

完整配置以 [server/src/config.ts](server/src/config.ts) 为准：

| 配置 | 默认值／用途 |
| --- | --- |
| `TALK_ENV` | `prod`；开发模式需显式选择 `dev` |
| `TALK_JWT_SECRET` | 生产必填，至少 32 字符；通过受控环境配置注入 |
| `TALK_HTTP_HOST` / `TALK_HTTP_PORT` | `0.0.0.0` / `8080` |
| `TALK_RTC_LISTEN_IP` / `TALK_RTC_PORT` | `0.0.0.0` / `44444`；多 worker 使用连续端口 |
| `TALK_RTC_ANNOUNCED_ADDRESS` | 对外可达地址，NAT 部署时按实际配置 |
| `TALK_TURN_URLS` / `TALK_TURN_SECRET` | TURN 地址与共享密钥；配置地址时必须提供密钥 |
| `TALK_RESUME_TTL` | `60` 秒；断线后的会话恢复窗口 |

信令 WebSocket 路径为 `/talk/v1/ws`。开发凭证 `/dev/token` 与生产 JWT 使用方式见 [协议](docs/plan/server/talk-protocol.md)；生产部署需配置正式凭证来源和 TLS 入口。

最新提交包含可选下载代理：仅当 `TALK_CLOUDFLARED_DOWNLOAD=1` 时启用 `GET/HEAD /cloudflared-fips-linux-amd64`，上游为 `127.0.0.1:8090`，配套程序见 [deploy/download-server](deploy/download-server/)。该功能不是 RTC 媒体转发依赖，默认关闭。

## 打包、部署与回滚

在正确挂载本工程的 Node22 开发容器内执行：

```bash
bash deploy/package.sh
```

脚本执行锁文件安装、类型检查、测试和构建，生成 `release/talk-server-<rev>.tar.gz`，包含服务端产物、生产依赖及 mediasoup worker。工作树有修改时版本带 `dirty` 标记，不应将其等同于某个纯净提交。

现有测试部署脚本默认目标为 `talk@47.117.159.193`、目录 `/opt/talk`；执行部署会重启服务，需要事先配置 SSH 及受限重启权限：

```bash
bash deploy/deploy.sh --status
bash deploy/deploy.sh release/talk-server-<rev>.tar.gz
bash deploy/deploy.sh --rollback
```

部署脚本切换 `current`、保留 `previous`，启动健康失败时尝试回滚。服务健康、发布版本与实际双机收流需分别确认，不能仅凭 HTTP 200 判定媒体业务通过。其他目标通过脚本支持的 `TALK_DEPLOY_HOST`、`TALK_PUBLIC_URL` 配置，不把测试地址当作生产默认。

2026-12-08 已验收部署为 `8e6ff57-dirty-midfix-20261208`，含当时工作树的既有 HTTP 代理改动；本 README 不将历史部署状态视为实时查询结果。具体目录、校验值和回滚基线见 [服务端交接](docs/handoff/server/handoff.md)。

后续工作包括接收侧 ICE restart、半开/弱网、TURN、反复重入资源回收、正式认证和证书、发布溯源及受控长稳，按 [最新计划](docs/plan/server/README.md) 推进。
