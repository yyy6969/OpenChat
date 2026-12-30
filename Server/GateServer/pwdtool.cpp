#include <exception>
#include <iostream>
#include <string>

#include "crypto.h"

// 命令行密码哈希生成工具。
// 用法：./build/pwdtool <password>
// 输出：一行 pbkdf2_sha256$... 字符串，可直接写入数据库或 init.sql。
int main(int argc, char** argv) {
    if (argc != 2) {
        std::cerr << "Usage: " << (argc > 0 ? argv[0] : "pwdtool") << " <password>\n";
        return 1;
    }

    try {
        std::cout << makePasswordHash(argv[1]) << '\n';
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "pwdtool failed: " << e.what() << '\n';
        return 1;
    }
}
