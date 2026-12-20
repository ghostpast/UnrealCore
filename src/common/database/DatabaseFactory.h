/*
* Copyright (C) 2026 Unreal Core
* Условия использования указаны в файле LICENSE.md в корне проекта.
*/

#pragma once

#include "DatabaseConfig.h"
#include "IDatabaseConnection.h"

#include <memory>
#include <string>

namespace UnrealCore::Database
{
    class DatabaseFactory
    {
    public:
        DatabaseFactory() = delete;

        static std::unique_ptr<IDatabaseConnection> Create(DatabaseType type);

        // Создаёт подключение к СУБД и пытается подключиться с учётом
        // config.connectAttempts. При неудаче возвращает nullptr и текст ошибки.
        static std::unique_ptr<IDatabaseConnection> CreateAndConnect(
            const DatabaseConfig& config, std::string& lastError);
    };
}
