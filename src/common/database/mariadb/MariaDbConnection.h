/*
* Copyright (C) 2026 Unreal Core
* Условия использования указаны в файле LICENSE.md в корне проекта.
*/

#pragma once

#include "database/IDatabaseConnection.h"

#include <mysql.h>

namespace UnrealCore::Database
{
    class MariaDbConnection final : public IDatabaseConnection
    {
    public:
        MariaDbConnection();
        ~MariaDbConnection() override;

        MariaDbConnection(const MariaDbConnection&) = delete;
        MariaDbConnection& operator=(const MariaDbConnection&) = delete;

        bool Connect(const DatabaseConfig& config) override;
        void Disconnect() override;
        bool IsConnected() const override;
        std::uint16_t GetDefaultPort() const noexcept override;

        std::uint64_t Execute(const std::string& query) override;
        std::unique_ptr<IDatabaseResult> Query(const std::string& query) override;
        std::unique_ptr<IDatabaseStatement> PrepareStatement(const std::string& query) override;

        bool BeginTransaction() override;
        bool Commit() override;
        bool Rollback() override;

        std::string GetLastError() const override;

    private:
        static bool SetBoolOption(MYSQL* handle, mysql_option option, bool value);
        static bool SetStringOption(MYSQL* handle, mysql_option option, const std::string& value);
        static bool ApplySslOptions(MYSQL* handle, const SslConfig& ssl);

        // Закрывает дескриптор после неудачного Connect и запоминает причину.
        bool FailConnect(std::string error);

        // Проверяет соединение и при необходимости восстанавливает его.
        bool EnsureConnected();

        // Помечает соединение потерянным при сетевой ошибке клиента.
        void UpdateConnectionStateAfterError() noexcept;

        MYSQL* m_handle;
        bool m_connected;
        std::string m_lastError;
    };
}
