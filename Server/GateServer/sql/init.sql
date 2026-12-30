CREATE DATABASE IF NOT EXISTS openchat
    CHARACTER SET utf8mb4 COLLATE utf8mb4_unicode_ci;

USE openchat;

CREATE TABLE IF NOT EXISTS `user` (
    id            BIGINT UNSIGNED NOT NULL AUTO_INCREMENT,
    emp_no        VARCHAR(64) NOT NULL,
    name          VARCHAR(64) NOT NULL,
    dept          VARCHAR(64) NOT NULL,
    password_hash VARCHAR(255) NOT NULL DEFAULT '',
    role          TINYINT NOT NULL DEFAULT 0 COMMENT '0=员工 1=管理员',
    status        TINYINT NOT NULL DEFAULT 0 COMMENT '0=未激活 1=可用 2=停用',
    created_at    DATETIME NOT NULL DEFAULT CURRENT_TIMESTAMP,
    updated_at    DATETIME NOT NULL DEFAULT CURRENT_TIMESTAMP ON UPDATE CURRENT_TIMESTAMP,
    activated_at  DATETIME NULL DEFAULT NULL,
    PRIMARY KEY (id),
    UNIQUE KEY uk_emp_no (emp_no)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_unicode_ci;

CREATE TABLE IF NOT EXISTS invite_code (
    id         BIGINT UNSIGNED NOT NULL AUTO_INCREMENT,
    code       CHAR(8) NOT NULL,
    user_id    BIGINT UNSIGNED NOT NULL,
    created_by BIGINT UNSIGNED NOT NULL,
    status     TINYINT NOT NULL DEFAULT 0 COMMENT '0=有效未使用 1=已使用 2=已作废',
    expire_at  DATETIME NOT NULL,
    used_at    DATETIME NULL DEFAULT NULL,
    created_at DATETIME NOT NULL DEFAULT CURRENT_TIMESTAMP,
    updated_at DATETIME NOT NULL DEFAULT CURRENT_TIMESTAMP ON UPDATE CURRENT_TIMESTAMP,
    PRIMARY KEY (id),
    UNIQUE KEY uk_code (code),
    KEY idx_invite_user_status (user_id, status),
    KEY idx_invite_expire_at (expire_at),
    CONSTRAINT fk_invite_user FOREIGN KEY (user_id) REFERENCES `user` (id),
    CONSTRAINT fk_invite_creator FOREIGN KEY (created_by) REFERENCES `user` (id)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_unicode_ci;

INSERT INTO `user` (emp_no, name, dept, password_hash, role, status)
VALUES ('admin', '系统管理员', '行政', 'pbkdf2_sha256$100000$j5rL6oGr/aHDfVfMnghDjg==$HEvG08VP7GosF4q2tWs0ReVFzyQRr+/3LEq4qsDqzFc=', 1, 1)
ON DUPLICATE KEY UPDATE emp_no = emp_no;
