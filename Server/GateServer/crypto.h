#pragma once

#include <cstdint>
#include <string>

// 密码哈希与 token 签名工具。
//
// 设计约定（与 docs/任务说明-邀请码注册改造-V2.md §4.4 对应）：
// 1. 密码使用 PBKDF2-HMAC-SHA256 + 随机盐，数据库只保存哈希字符串，不保存明文。
// 2. token 使用 HMAC-SHA256 签名，密钥来自 config.ini 的 [Auth] Secret。
// 3. 本文件不依赖 HTTP 层，GateServer 和 pwdtool 都可以直接复用。

// 密码规则：长度不少于 8，且同时包含至少一个字母和一个数字。
bool isStrongPassword(const std::string& password);

// 生成密码哈希，格式：
//   pbkdf2_sha256$<迭代次数>$<salt_base64>$<hash_base64>
// 每次调用都会使用新的随机盐，因此同一密码每次输出不同。
// OpenSSL 随机数/计算失败时抛出 std::runtime_error。
std::string makePasswordHash(const std::string& password);

// 校验明文密码与数据库里保存的哈希是否匹配。
// 哈希格式非法、Base64 解码失败或密码不匹配时返回 false，不抛异常。
bool verifyPassword(const std::string& password, const std::string& stored);

// 为指定 uid 签发 token，格式：
//   base64url(payload_json).base64url(HMAC-SHA256(secret, payload_base64url))
// payload = {"uid":..., "iat":unix秒, "exp":unix秒}，有效期 7 天。
// 读取 [Auth] Secret 失败时抛出异常。
std::string issueToken(std::uint64_t uid);

// 校验 token 的格式、签名和过期时间。
// 校验通过时返回 true 并通过 out_uid 输出用户 uid；任何失败返回 false。
bool verifyToken(const std::string& token, std::uint64_t& out_uid);
