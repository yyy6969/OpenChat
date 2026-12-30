#pragma once

#include <condition_variable>
#include <cstddef>
#include <mutex>
#include <string>
#include <vector>

#include <mysql/mysql.h>

class MySqlPool;

// 单条数据库连接的 RAII 包装。
//
// 使用方式：
//   auto conn = MySqlPool::Inst().Acquire();
//   if (!conn.Handle()) { ... }
//   conn.BeginTransaction();
//   ...
//   conn.Commit();
//
// 离开作用域时自动把连接归还到连接池；如果连接已损坏，归还时会销毁并尝试补建。
// 注意：同一个 MySqlConnection 不能被多个线程同时使用，借出期间由当前线程独占。
class MySqlConnection {
public:
    MySqlConnection(MySqlPool* pool, MYSQL* handle) : _pool(pool), _handle(handle) {}
    ~MySqlConnection();

    MySqlConnection(const MySqlConnection&) = delete;
    MySqlConnection& operator=(const MySqlConnection&) = delete;
    MySqlConnection(MySqlConnection&& other) noexcept;
    MySqlConnection& operator=(MySqlConnection&& other) noexcept;

    // 获取底层 MYSQL*，用于预处理语句（mysql_stmt_*）等高级用法。
    MYSQL* Handle() const { return _handle; }

    // 执行一条 SQL；失败时把错误信息保存在 LastError() 中并返回 false。
    bool Execute(const std::string& sql);

    bool BeginTransaction();
    bool Commit();
    bool Rollback();

    const std::string& LastError() const { return _last_error; }

    // 标记连接已损坏，归还时不再放回空闲队列，而是关闭并尝试补建。
    void MarkBroken() { _broken = true; }

private:
    friend class MySqlPool;

    void Release();

    MySqlPool* _pool = nullptr;  // 所属连接池
    MYSQL* _handle = nullptr;    // 底层连接句柄
    bool _broken = false;        // 是否已损坏/不可复用
    std::string _last_error;     // 最近一次 SQL 错误信息
};

// MySQL/MariaDB 连接池单例。
//
// 设计要点（与 docs/任务说明-邀请码注册改造-V2.md §4.3 对应）：
// 1. 构造时读取 config.ini 的 [MySQL]，按 PoolSize 一次性建满连接；任意一条失败直接抛异常。
// 2. 借出/归还由互斥锁 + 条件变量保护，连接池空时调用线程等待。
// 3. 每条连接同一时刻只借给一个线程，适配 AsioIOContextPool 的多线程模型。
class MySqlPool {
public:
    // 全局单例；首次调用时加载配置并建立连接，失败抛出 std::runtime_error。
    static MySqlPool& Inst();

    MySqlPool(const MySqlPool&) = delete;
    MySqlPool& operator=(const MySqlPool&) = delete;

    ~MySqlPool();

    // 借出一条连接；如果连接池正在关闭会返回一个 Handle()==nullptr 的对象。
    MySqlConnection Acquire();

    // 停止连接池，唤醒所有等待中的线程并关闭空闲连接（析构时自动调用）。
    void Stop();

private:
    friend class MySqlConnection;

    MySqlPool();

    // 创建一条连接；失败返回 nullptr 并通过 error 输出原因。
    MYSQL* CreateConnection(std::string& error);

    // 归还连接；由 MySqlConnection 析构/移动赋值时调用。
    void Release(MYSQL* conn, bool broken);

    std::mutex _mutex;
    std::condition_variable _cv;
    std::vector<MYSQL*> _idle;   // 空闲连接栈
    std::size_t _total = 0;      // 已创建连接数（空闲 + 使用中）
    bool _stopped = false;       // 是否已停止

    // 从 config.ini 读取的连接配置
    std::string _host;
    unsigned int _port = 3306;
    std::string _user;
    std::string _password;
    std::string _database;
    std::size_t _pool_size = 8;
};
