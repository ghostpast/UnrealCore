/*
* Copyright (C) 2026 Unreal Core
* Условия использования указаны в файле LICENSE.md в корне проекта.
*/

#include "DatabaseFactory.h"

#include "mariadb/MariaDbConnection.h"
#include "mssql/MsSqlConnection.h"
#include "postgresql/PostgreSqlConnection.h"

#include "logging/Log.h"
#include "logging/LogCategory.h"

namespace UnrealCore::Database
{
    std::unique_ptr<IDatabaseConnection> DatabaseFactory::Create(DatabaseType type)
    {
        switch (type)
        {
        case DatabaseType::MariaDB:
            return std::make_unique<MariaDbConnection>();

        case DatabaseType::PostgreSQL:
            return std::make_unique<PostgreSqlConnection>();

        case DatabaseType::MSSQL:
            return std::make_unique<MsSqlConnection>();
        }

        UC_LOG_ERROR(Logging::LogCategory::Database,
                     "Неизвестный тип СУБД: {}", static_cast<int>(type));
        return nullptr;
    }

    std::unique_ptr<IDatabaseConnection> DatabaseFactory::CreateAndConnect(
        const DatabaseConfig& config, std::string& lastError)
    {
        if (!config.type.has_value())
        {
            lastError = "тип СУБД не выбран";
            return nullptr;
        }

        auto connection = Create(*config.type);
        if (connection == nullptr)
        {
            lastError = "неизвестный тип СУБД";
            return nullptr;
        }

        if (connection->ConnectWithRetries(config))
        {
            lastError.clear();
            return connection;
        }

        lastError = connection->GetLastError();
        return nullptr;
    }
}