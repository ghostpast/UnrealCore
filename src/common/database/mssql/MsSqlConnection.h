/*
* Copyright (C) 2026 Unreal Core
* Условия использования указаны в файле LICENSE.md в корне проекта.
*/

#pragma once

#include "../IDatabaseConnection.h"

#include <memory>
#include <string>
#include <string_view>

namespace UnrealCore::Database
{
    class MsSqlSession;

    // Соединение с Microsoft SQL Server через FreeTDS (CT-Library).
    class MsSqlConnection final : public IDatabaseConnection
    {
    public:
        MsSqlConnection() = default;
        ~MsSqlConnection() override;

        MsSqlConnection(const MsSqlConnection&) = delete;
        MsSqlConnection& operator=(const MsSqlConnection&) = delete;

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
        // Выполняет служебную команду (BEGIN/COMMIT/ROLLBACK TRANSACTION).
        bool ExecuteCommand(std::string_view sql);

        // Проверяет соединение и заполняет _lastError, если его нет.
        bool EnsureConnected();

        std::shared_ptr<MsSqlSession> _session;
        std::string _lastError;
        bool _inTransaction{false};
    };
}
