#include "crypto.h"

#include <ctime>
#include <memory>
#include <stdexcept>
#include <string_view>
#include <vector>

#include <json/json.h>
#include <openssl/crypto.h>
#include <openssl/evp.h>
#include <openssl/hmac.h>
#include <openssl/rand.h>

#include "ConfigMgr.h"

namespace {

// 与规格文档保持一致：10 万次 PBKDF2 迭代、16 字节盐、32 字节派生密钥。
constexpr int kPbkdf2Iterations = 100000;
constexpr std::size_t kSaltBytes = 16;
constexpr std::size_t kHashBytes = 32;
constexpr std::int64_t kTokenLifetimeSeconds = 7 * 24 * 60 * 60;

// 标准 Base64 编码（带 = 填充），用于密码哈希中的盐和密钥。
std::string Base64Encode(const unsigned char* data, std::size_t len) {
    if (len == 0) {
        return {};
    }
    std::string out(4 * ((len + 2) / 3), '\0');
    const int n = EVP_EncodeBlock(
        reinterpret_cast<unsigned char*>(out.data()), data, static_cast<int>(len));
    if (n < 0) {
        throw std::runtime_error("base64 encode failed");
    }
    out.resize(static_cast<std::size_t>(n));
    return out;
}

// 标准 Base64 解码，要求长度是 4 的倍数，支持 = 填充。
bool Base64Decode(std::string_view in, std::vector<unsigned char>& out) {
    if (in.empty() || in.size() % 4 != 0) {
        return false;
    }
    out.assign(3 * (in.size() / 4), 0);
    const int n = EVP_DecodeBlock(
        out.data(), reinterpret_cast<const unsigned char*>(in.data()),
        static_cast<int>(in.size()));
    if (n < 0) {
        return false;
    }
    // EVP_DecodeBlock 把 '=' 也按 0 值算进输出长度，这里根据填充裁掉多余字节。
    std::size_t padding = 0;
    if (in[in.size() - 1] == '=') {
        ++padding;
    }
    if (in.size() >= 2 && in[in.size() - 2] == '=') {
        ++padding;
    }
    if (padding > static_cast<std::size_t>(n)) {
        return false;
    }
    out.resize(static_cast<std::size_t>(n) - padding);
    return true;
}

// token 使用 Base64URL（无 = 填充），避免在 URL/日志中出现 + / = 等字符。
std::string Base64UrlEncode(const std::string& raw) {
    std::string out = Base64Encode(
        reinterpret_cast<const unsigned char*>(raw.data()), raw.size());
    for (char& ch : out) {
        if (ch == '+') {
            ch = '-';
        } else if (ch == '/') {
            ch = '_';
        }
    }
    while (!out.empty() && out.back() == '=') {
        out.pop_back();
    }
    return out;
}

bool Base64UrlDecode(std::string in, std::string& out) {
    for (char& ch : in) {
        if (ch == '-') {
            ch = '+';
        } else if (ch == '_') {
            ch = '/';
        }
    }
    // 补齐标准 Base64 所需的 '=' 填充。
    while (in.size() % 4 != 0) {
        in.push_back('=');
    }
    std::vector<unsigned char> bytes;
    if (!Base64Decode(in, bytes)) {
        return false;
    }
    out.assign(bytes.begin(), bytes.end());
    return true;
}

// 计算 HMAC-SHA256，返回原始二进制摘要。
std::string HmacSha256(const std::string& key, const std::string& data) {
    unsigned char digest[EVP_MAX_MD_SIZE];
    unsigned int digest_len = 0;
    if (HMAC(EVP_sha256(),
             key.data(), static_cast<int>(key.size()),
             reinterpret_cast<const unsigned char*>(data.data()), data.size(),
             digest, &digest_len) == nullptr) {
        throw std::runtime_error("HMAC-SHA256 failed");
    }
    return std::string(reinterpret_cast<const char*>(digest), digest_len);
}

// 读取 [Auth] Secret；缺失或为空时抛出异常，避免用空密钥签名。
const std::string& GetAuthSecret() {
    const std::string& secret = ConfigMgr::Inst().At("Auth").At("Secret");
    if (secret.empty()) {
        throw std::runtime_error("Auth.Secret is empty in config.ini");
    }
    return secret;
}

// 常量时间比较两个字符串，避免通过响应时间推测签名/哈希前缀。
bool ConstantTimeEquals(const std::string& a, const std::string& b) {
    if (a.size() != b.size()) {
        return false;
    }
    if (a.empty()) {
        return true;
    }
    return CRYPTO_memcmp(a.data(), b.data(), a.size()) == 0;
}

// 按固定分隔符切分字符串（用于解析密码哈希格式）。
std::vector<std::string> SplitByChar(const std::string& text, char delimiter) {
    std::vector<std::string> parts;
    std::size_t start = 0;
    while (true) {
        const std::size_t pos = text.find(delimiter, start);
        if (pos == std::string::npos) {
            parts.push_back(text.substr(start));
            break;
        }
        parts.push_back(text.substr(start, pos - start));
        start = pos + 1;
    }
    return parts;
}

}  // namespace

bool isStrongPassword(const std::string& password) {
    if (password.size() < 8) {
        return false;
    }
    bool has_letter = false;
    bool has_digit = false;
    for (unsigned char ch : password) {
        if ((ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z')) {
            has_letter = true;
        } else if (ch >= '0' && ch <= '9') {
            has_digit = true;
        }
    }
    return has_letter && has_digit;
}

std::string makePasswordHash(const std::string& password) {
    unsigned char salt[kSaltBytes];
    if (RAND_bytes(salt, static_cast<int>(sizeof(salt))) != 1) {
        throw std::runtime_error("failed to generate random salt");
    }

    unsigned char derived[kHashBytes];
    if (PKCS5_PBKDF2_HMAC(password.data(), static_cast<int>(password.size()),
                          salt, static_cast<int>(sizeof(salt)),
                          kPbkdf2Iterations, EVP_sha256(),
                          static_cast<int>(sizeof(derived)), derived) != 1) {
        throw std::runtime_error("PKCS5_PBKDF2_HMAC failed");
    }

    return "pbkdf2_sha256$" + std::to_string(kPbkdf2Iterations) + "$" +
           Base64Encode(salt, sizeof(salt)) + "$" +
           Base64Encode(derived, sizeof(derived));
}

bool verifyPassword(const std::string& password, const std::string& stored) {
    const auto parts = SplitByChar(stored, '$');
    if (parts.size() != 4 || parts[0] != "pbkdf2_sha256") {
        return false;
    }

    int iterations = 0;
    try {
        std::size_t consumed = 0;
        iterations = std::stoi(parts[1], &consumed);
        if (consumed != parts[1].size() || iterations <= 0) {
            return false;
        }
    } catch (const std::exception&) {
        return false;
    }

    std::vector<unsigned char> salt;
    std::vector<unsigned char> expected_hash;
    if (!Base64Decode(parts[2], salt) || !Base64Decode(parts[3], expected_hash) ||
        salt.empty() || expected_hash.empty()) {
        return false;
    }

    std::vector<unsigned char> actual_hash(expected_hash.size());
    if (PKCS5_PBKDF2_HMAC(password.data(), static_cast<int>(password.size()),
                          salt.data(), static_cast<int>(salt.size()),
                          iterations, EVP_sha256(),
                          static_cast<int>(actual_hash.size()), actual_hash.data()) != 1) {
        return false;
    }

    return CRYPTO_memcmp(actual_hash.data(), expected_hash.data(),
                         expected_hash.size()) == 0;
}

std::string issueToken(std::uint64_t uid) {
    const std::int64_t now = static_cast<std::int64_t>(std::time(nullptr));

    Json::Value payload;
    payload["uid"] = static_cast<Json::UInt64>(uid);
    payload["iat"] = static_cast<Json::Int64>(now);
    payload["exp"] = static_cast<Json::Int64>(now + kTokenLifetimeSeconds);

    Json::StreamWriterBuilder writer;
    writer["indentation"] = "";
    const std::string payload_json = Json::writeString(writer, payload);
    const std::string payload_part = Base64UrlEncode(payload_json);

    const std::string signature = HmacSha256(GetAuthSecret(), payload_part);
    const std::string signature_part = Base64UrlEncode(signature);

    return payload_part + "." + signature_part;
}

bool verifyToken(const std::string& token, std::uint64_t& out_uid) {
    const std::size_t dot = token.find('.');
    // token 必须恰好包含一个 '.'，且前后两段都非空。
    if (dot == std::string::npos || dot == 0 || dot + 1 >= token.size() ||
        token.find('.', dot + 1) != std::string::npos) {
        return false;
    }

    const std::string payload_part = token.substr(0, dot);
    const std::string signature_part = token.substr(dot + 1);

    try {
        const std::string expected_signature = Base64UrlEncode(
            HmacSha256(GetAuthSecret(), payload_part));
        if (!ConstantTimeEquals(signature_part, expected_signature)) {
            return false;
        }
    } catch (const std::exception&) {
        return false;
    }

    std::string payload_json;
    if (!Base64UrlDecode(payload_part, payload_json)) {
        return false;
    }

    Json::Value payload;
    Json::CharReaderBuilder builder;
    std::unique_ptr<Json::CharReader> reader(builder.newCharReader());
    std::string errs;
    if (!reader->parse(payload_json.data(), payload_json.data() + payload_json.size(),
                       &payload, &errs) ||
        !payload.isObject()) {
        return false;
    }

    if (!payload.isMember("uid") || !payload["uid"].isUInt64() ||
        !payload.isMember("exp") || !payload["exp"].isInt64()) {
        return false;
    }

    const std::int64_t now = static_cast<std::int64_t>(std::time(nullptr));
    if (payload["exp"].asInt64() <= now) {
        return false;
    }

    out_uid = payload["uid"].asUInt64();
    return true;
}
