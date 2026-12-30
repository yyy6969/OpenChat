#include "mysqlpool.h"

#include <algorithm>
#include <stdexcept>
#include <utility>

#include <mysql/errmsg.h>

#include "ConfigMgr.h"

namespace {

// 解析正整数配置项，非法时抛出带 key 名称的异常。
std::size_t ParsePositiveSize(const std::string& text, const std::string& key,
                              std::size_t max_value) {
    try {
        std::size_t consumed = 0;
        const unsigned long long value = std::stoull(text, &consumed);
        if (consumed != text.size() || value == 0 || value > max_value) {
            throw std::invalid_argument("out of range");
        }
        return static_cast<std::size_t>(value);
    } catch (const std::exception&) {
        throw std::runtime_error("MySQL." + key + " is invalid in config.ini");
    }
}

}  // namespace

MySqlConnection::~MySqlConnection() {
    Release();
}

MySqlConnection::MySqlConnection(MySqlConnection&& other) noexcept
    : _pool(other._pool),
      _handle(other._handle),
      _broken(other._broken),
      _last_error(std::move(other._last_error)) {
    other._pool = nullptr;
    other._handle = nullptr;
    other._broken = false;
}

MySqlConnection& MySqlConnection::operator=(MySqlConnection&& other) noexcept {
    if (this == &other) {
        return *this;
    }
    Release();
    _pool = other._pool;
    _handle = other._handle;
    _broken = other._broken;
    _last_error = std::move(other._last_error);
    other._pool = nullptr;
    other._handle = nullptr;
    other._broken = false;
    return *this;
}

void MySqlConnection::Release() {
    if (_pool != nullptr && _handle != nullptr) {
        _pool->Release(_handle, _broken);
    }
    _pool = nullptr;
    _handle = nullptr;
    _broken = false;
}

bool MySqlConnection::Execute(const std::string& sql) {
    if (_handle == nullptr) {
        _last_error = "connection is null";
        return false;
    }
    if (mysql_real_query(_handle, sql.data(), static_cast<unsigned long>(sql.size())) != 0) {
        _last_error = mysql_error(_handle);
        const unsigned int err = mysql_errno(_handle);
        // 连接断开类错误需要标记为不可复用，普通 SQL 错误（如语法/约束）不影响连接本身。
        if (err == CR_SERVER_GONE_ERROR || err == CR_SERVER_LOST) {
            _broken = true;
        }
        return false;
    }
    _last_error.clear();
    return true;
}

bool MySqlConnection::BeginTransaction() {
    return Execute("START TRANSACTION");
}

bool MySqlConnection::Commit() {
    return Execute("COMMIT");
}

bool MySqlConnection::Rollback() {
    return Execute("ROLLBACK");
}

MySqlPool& MySqlPool::Inst() {
    // C++11 起静态局部变量初始化线程安全；首次调用时建池，失败会抛异常。
    static MySqlPool instance;
    return instance;
}

MySqlPool::MySqlPool() {
    const auto& section = ConfigMgr::Inst().At("MySQL");
    _host = section.At("Host");
    const std::string& port_text = section.At("Port");
    _user = section.At("User");
    _password = section.At("Password");
    _database = section.At("Database");
    const std::string& pool_size_text = section.At("PoolSize");

    if (_host.empty()) {
        throw std::runtime_error("MySQL.Host is empty in config.ini");
    }
    if (_user.empty()) {
        throw std::runtime_error("MySQL.User is empty in config.ini");
    }
    if (_database.empty()) {
        throw std::runtime_error("MySQL.Database is empty in config.ini");
    }

    const std::size_t port = ParsePositiveSize(port_text, "Port", 65535);
    _port = static_cast<unsigned int>(port);
    _pool_size = ParsePositiveSize(pool_size_text, "PoolSize", 100);

    // 构造时一次性建满 PoolSize 条连接；任何一条失败都把已建连接清理掉再抛异常。
    std::vector<MYSQL*> created;
    created.reserve(_pool_size);
    for (std::size_t i = 0; i < _pool_size; ++i) {
        std::string error;
        MYSQL* conn = CreateConnection(error);
        if (conn == nullptr) {
            for (MYSQL* ptr : created) {
                mysql_close(ptr);
            }
            throw std::runtime_error("MySqlPool failed to create connection " +
                                     std::to_string(i + 1) + "/" +
                                     std::to_string(_pool_size) + " (" + _host + ":" +
                                     port_text + "/" + _database + "): " + error);
        }
        created.push_back(conn);
    }

    _idle = std::move(created);
    _total = _idle.size();
}

MySqlPool::~MySqlPool() {
    Stop();
}

MySqlConnection MySqlPool::Acquire() {
    std::unique_lock<std::mutex> lock(_mutex);
    _cv.wait(lock, [this] { return _stopped || !_idle.empty(); });
    if (_stopped || _idle.empty()) {
        return MySqlConnection(this, nullptr);
    }
    MYSQL* conn = _idle.back();
    _idle.pop_back();
    return MySqlConnection(this, conn);
}

void MySqlPool::Stop() {
    std::vector<MYSQL*> to_close;
    {
        std::lock_guard<std::mutex> lock(_mutex);
        if (_stopped) {
            return;
        }
        _stopped = true;
        to_close.swap(_idle);
        _total -= std::min(_total, to_close.size());
    }
    _cv.notify_all();
    for (MYSQL* conn : to_close) {
        mysql_close(conn);
    }
}

MYSQL* MySqlPool::CreateConnection(std::string& error) {
    MYSQL* conn = mysql_init(nullptr);
    if (conn == nullptr) {
        error = "mysql_init failed (out of memory?)";
        return nullptr;
    }

    // 连接超时 5 秒，避免数据库不可达时启动卡死太久。
    unsigned int timeout_seconds = 5;
    mysql_options(conn, MYSQL_OPT_CONNECT_TIMEOUT, &timeout_seconds);
    // 统一使用 utf8mb4，和建库字符集保持一致。
    mysql_options(conn, MYSQL_SET_CHARSET_NAME, "utf8mb4");

    if (mysql_real_connect(conn, _host.c_str(), _user.c_str(), _password.c_str(),
                           _database.c_str(), _port, nullptr, 0) == nullptr) {
        error = mysql_error(conn);
        mysql_close(conn);
        return nullptr;
    }
    return conn;
}

void MySqlPool::Release(MYSQL* conn, bool broken) {
    if (conn == nullptr) {
        return;
    }

    bool should_close = true;
    bool should_rebuild = false;
    {
        std::lock_guard<std::mutex> lock(_mutex);
        if (!_stopped && !broken) {
            // 正常连接放回空闲栈，唤醒一个等待者。
            _idle.push_back(conn);
            _cv.notify_one();
            should_close = false;
        } else {
            if (_total > 0) {
                --_total;
            }
            // 连接损坏且池未关闭时，尝试补建一条，保持池容量稳定。
            should_rebuild = !_stopped && broken;
        }
    }

    if (should_close) {
        mysql_close(conn);
    }

    if (should_rebuild) {
        std::string error;
        MYSQL* replacement = CreateConnection(error);
        if (replacement != nullptr) {
            std::lock_guard<std::mutex> lock(_mutex);
            if (!_stopped) {
                _idle.push_back(replacement);
                ++_total;
                _cv.notify_one();
                return;
            }
        }
        if (replacement != nullptr) {
            mysql_close(replacement);
        }
    }
}
