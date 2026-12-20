/*
* Copyright (C) 2026 Unreal Core
* Условия использования указаны в файле LICENSE.md в корне проекта.
*/

#pragma once

#include "DatabaseConfig.h"
#include "IDatabaseResult.h"
#include "IDatabaseStatement.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>

namespace UnrealCore::Database
{
    class IDatabaseConnection
    {
    public:
        virtual ~IDatabaseConnection() = default;

        virtual bool Connect(const DatabaseConfig& config) = 0;

        // Выполняет Connect с учётом config.connectAttempts и connectRetryDelaySeconds.
        bool ConnectWithRetries(const DatabaseConfig& config);
        virtual void Disconnect() = 0;
        virtual bool IsConnected() const = 0;

        // Восстанавливает соединение с параметрами последнего Connect().
        bool Reconnect();

        // Стандартный порт СУБД, используемый, если в конфигурации port == 0.
        virtual std::uint16_t GetDefaultPort() const noexcept = 0;

        // Выполнение запроса без возврата данных (INSERT/UPDATE/DELETE/DDL).
        // Возвращает количество затронутых строк.
        virtual std::uint64_t Execute(const std::string& query) = 0;

        // Выполнение запроса с возвратом данных (SELECT).
        virtual std::unique_ptr<IDatabaseResult> Query(const std::string& query) = 0;

        // Подготовка параметризированного запроса.
        virtual std::unique_ptr<IDatabaseStatement> PrepareStatement(const std::string& query) = 0;

        virtual bool BeginTransaction() = 0;
        virtual bool Commit() = 0;
        virtual bool Rollback() = 0;

        virtual std::string GetLastError() const = 0;

    protected:
        // Запоминает параметры подключения для последующего Reconnect().
        void RememberConfig(const DatabaseConfig& config) { m_lastConfig = config; }

        // Проверяет соединение и при включённом autoReconnect пытается восстановить его.
        bool EnsureUsable();

    private:
        std::optional<DatabaseConfig> m_lastConfig;
    };
}
