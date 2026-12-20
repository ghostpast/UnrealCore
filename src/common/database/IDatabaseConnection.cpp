/*
* Copyright (C) 2026 Unreal Core
* Условия использования указаны в файле LICENSE.md в корне проекта.
*/

#include "IDatabaseConnection.h"

#include "logging/Log.h"
#include "logging/LogCategory.h"

#include <chrono>
#include <thread>

namespace UnrealCore::Database
{
    bool IDatabaseConnection::ConnectWithRetries(const DatabaseConfig& config)
    {
        const std::uint32_t totalAttempts = config.connectAttempts > 0 ? config.connectAttempts : 1;
        const std::uint32_t delaySeconds = config.connectRetryDelaySeconds;

        for (std::uint32_t attempt = 1; attempt <= totalAttempts; ++attempt)
        {
            if (Connect(config))
                return true;

            if (attempt < totalAttempts)
            {
                UC_LOG_WARN(Logging::LogCategory::Database,
                            "Не удалось подключиться к СУБД (попытка {}/{}): {}; повтор через {} с",
                            attempt, totalAttempts, GetLastError(), delaySeconds);

                if (delaySeconds > 0)
                    std::this_thread::sleep_for(std::chrono::seconds(delaySeconds));
            }
        }

        return false;
    }

    bool IDatabaseConnection::Reconnect()
    {
        if (!m_lastConfig.has_value())
            return false;

        return ConnectWithRetries(*m_lastConfig);
    }

    bool IDatabaseConnection::EnsureUsable()
    {
        if (IsConnected())
            return true;

        if (!m_lastConfig.has_value() || !m_lastConfig->autoReconnect)
            return false;

        UC_LOG_WARN(Logging::LogCategory::Database,
                    "Соединение с СУБД потеряно, выполняется восстановление");

        return Reconnect();
    }
}
