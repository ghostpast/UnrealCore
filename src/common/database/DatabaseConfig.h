/*
* Copyright (C) 2026 Unreal Core
* Условия использования указаны в файле LICENSE.md в корне проекта.
*/

#pragma once

#include <cstdint>
#include <optional>
#include <string>

namespace UnrealCore::Database
{
    enum class DatabaseType
    {
        MariaDB,
        PostgreSQL,
        MSSQL
    };

    // Режим защиты транспортного соединения (TLS/OpenSSL).
    // Смысл режимов одинаков для всех СУБД; драйверы лишь переводят его
    // в опции своей клиентской библиотеки (см. методы SslConfig).
    enum class SslMode
    {
        Disable,    // без TLS
        Prefer,     // TLS, если сервер его поддерживает (по умолчанию)
        Require,    // TLS обязателен, сертификат сервера не проверяется
        VerifyCA,   // TLS обязателен, проверяется цепочка сертификатов
        VerifyFull  // TLS обязателен, проверяется цепочка и имя хоста
    };

    struct SslConfig
    {
        SslMode mode{SslMode::Prefer};

        std::string caFile;    // корневой сертификат (CA)
        std::string caPath;    // каталог с сертификатами CA
        std::string certFile;  // клиентский сертификат
        std::string keyFile;   // закрытый ключ клиента
        std::string cipher;    // список шифров OpenSSL
        std::string crlFile;   // список отзыва сертификатов (CRL)

        // Пытаться ли вообще использовать TLS.
        bool UsesTls() const noexcept { return mode != SslMode::Disable; }

        // Нужно ли отказаться от соединения, если TLS установить не удалось.
        bool RequiresTls() const noexcept
        {
            return mode == SslMode::Require || mode == SslMode::VerifyCA || mode == SslMode::VerifyFull;
        }

        // Нужно ли проверять сертификат сервера.
        bool VerifiesServer() const noexcept
        {
            return mode == SslMode::VerifyCA || mode == SslMode::VerifyFull;
        }
    };

    struct DatabaseConfig
    {
        std::optional<DatabaseType> type;  // задаётся в конфигурации; пусто — СУБД не выбрана

        std::string host{"localhost"};
        std::uint16_t port{0};  // 0 — стандартный порт для выбранного типа

        std::string user;
        std::string password;
        std::string database;

        std::uint32_t poolSize{1};
        std::uint32_t connectTimeoutSeconds{10};
        std::uint32_t connectAttempts{1};  // общее число попыток подключения (>= 1)
        std::uint32_t connectRetryDelaySeconds{1};  // пауза между попытками подключения, с
        bool autoReconnect{true};                   // восстанавливать соединение при его потере

        // MSSQL (FreeTDS CT-Library) не принимает TLS-параметры через API:
        // шифрование там задаётся в freetds.conf, поэтому MsSqlConnection
        // допускает только SslMode::Prefer, а остальные режимы отклоняет.
        SslConfig ssl;
    };
}
