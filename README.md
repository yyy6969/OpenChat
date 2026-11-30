# OpenChat

面向 50–100 人小公司的内部即时通讯系统。目标是用一套可自部署、可维护的桌面客户端，把工作沟通留在公司自己的服务器上，而不是散落在个人微信/QQ。

> 当前处于开发阶段。`main` 保存项目说明，功能代码在 `feature/*` 分支，逐步合入 `develop`；需求文档在 `docs/requirements` 分支。

## 技术栈

| 层次 | 技术 | 说明 |
| --- | --- | --- |
| 客户端 | Qt 6 / QML | Windows 桌面端，登录、注册及后续会话界面 |
| 接入层 | C++23 + Boost.Beast/Asio + jsoncpp | GateServer，HTTP + JSON |
| 验证码服务 | Node.js 20+ + Express + Nodemailer | VerifyServer，HTTP + JSON，支持 mock 邮件 |
| 数据层 | MySQL + Redis（规划中） | 用户、联系人、消息与验证码/在线状态 |
| 消息通道 | TCP 长连接（规划中） | 登录后的在线消息与离线补投 |

## 为什么用 HTTP + JSON，而不是 gRPC

- 项目规模小、单机部署、无专职运维，HTTP + JSON 的调试和排障成本更低；
- 客户端（Qt Network）、GateServer（Beast）和 VerifyServer（Express）都原生支持 HTTP/JSON，不需要引入 IDL、代码生成和额外运行时；
- 当前接口以请求—响应为主，JSON 足以表达；长连接消息通道后续单独设计，不把 RPC 框架和消息协议绑在一起；
- 如果未来服务间调用增多、需要强类型契约，再评估 gRPC，不作为一期前置依赖。

## 架构（目标形态）

```mermaid
flowchart LR
    C[Qt 6 QML 客户端] -- HTTP/JSON --> G[GateServer<br/>C++23 + Beast]
    G -- HTTP/JSON --> V[VerifyServer<br/>Node.js + Express]
    G -. 规划中 .-> S[ChatServer<br/>TCP 长连接]
    G -. 规划中 .-> DB[(MySQL)]
    G -. 规划中 .-> R[(Redis)]
```

## 当前实现状态

以下状态按分支统计，尚未全部合入 `develop`：

| 模块 | 状态 |
| --- | --- |
| 客户端登录/注册界面、HttpMgr、config.ini | 已实现（`feature/login`） |
| GateServer HTTP 框架、路由、配置、连接池 | 已实现（`feature/gateserver`） |
| VerifyServer 验证码生成、邮件发送、mock 模式 | 已实现（`feature/verifyserver`） |
| 注册/登录服务端接口、用户存储、token、TCP 长连接 | 开发中 |
| 联系人、单聊、离线补投、历史消息 | 规划中 |
| 管理端、备份恢复、使用简报 | 规划中 |

## 分支与文档

- `main`：项目说明与稳定基线；
- `develop`：集成分支（当前尚未合并功能分支）；
- `feature/login`、`feature/gateserver`、`feature/verifyserver`：当前功能分支；
- `docs/requirements`：需求文档与用况模型。

开发约定：分支和 PR 标题尽量带上用况/需求编号（如 `UC-01`、`FR-01`）；合并前更新实现状态和验收记录，保证代码、测试与需求文档能对上。

## 构建与运行

功能分支尚未合并到 `develop`，一键构建脚本和启动说明将在集成后补全。当前可分别查看各分支的 `CMakeLists.txt`、`config.ini`、`.env.example` 和 `package.json`。

## 许可

MIT
