/*
* Copyright (C) 2026 Unreal Core
* Условия использования указаны в файле LICENSE.md в корне проекта.
*/

#include "MsSqlConnection.h"

#include "MsSqlResult.h"
#include "MsSqlSession.h"
#include "MsSqlStatement.h"

#include "logging/Log.h"
#include "logging/LogCategory.h"

#include <utility>

namespace UnrealCore::Database
{
    MsSqlConnection::~MsSqlConnection()
    {
        Disconnect();
    }

    bool MsSqlConnection::Connect(const DatabaseConfig& config)
    {
        Disconnect();
        RememberConfig(config);

        // CT-Library не принимает TLS-параметры через API: шифрование задаётся
        // в freetds.conf. Чтобы не создать ложное ощущение защиты, режимы,
        // которые мы не можем гарантировать, отклоняем явно.
        if (config.ssl.mode != SslMode::Prefer)
        {
            _lastError = "MsSqlConnection: режим TLS задаётся в freetds.conf; "
                         "для MSSQL допустим только SslMode::Prefer";
            UC_LOG_ERROR(Logging::LogCategory::Database, "MSSQL: {}", _lastError);
            return false;
        }

        const std::uint16_t port = config.port != 0 ? config.port : GetDefaultPort();

        DatabaseConfig effectiveConfig = config;
        effectiveConfig.port = port;

        auto session = std::make_shared<MsSqlSession>();
        if (!session->Open(effectiveConfig))
        {
            _lastError = session->GetLastError();
            return false;
        }

        _session = std::move(session);
        _lastError.clear();
        _inTransaction = false;
        UC_LOG_INFO(Logging::LogCategory::Database,
                    "MSSQL: подключение установлено ({}:{}, база '{}', пользователь '{}')",
                    config.host, port, config.database, config.user);
        return true;
    }

    void MsSqlConnection::Disconnect()
    {
        if (_session != nullptr)
        {
            UC_LOG_DEBUG(Logging::LogCategory::Database, "MSSQL: разрыв подключения");
            // Незавершённую транзакцию сервер откатит при закрытии соединения.
            _session->Close();
            _session.reset();
        }

        _inTransaction = false;
    }

    bool MsSqlConnection::IsConnected() const
    {
        return _session != nullptr && _session->IsAlive();
    }

    std::uint16_t MsSqlConnection::GetDefaultPort() const noexcept
    {
        return 1433;
    }

    bool MsSqlConnection::EnsureConnected()
    {
        if (EnsureUsable())
            return true;

        if (_lastError.empty())
            _lastError = "MsSqlConnection: соединение не установлено";

        UC_LOG_WARN(Logging::LogCategory::Database,
                    "MSSQL: попытка выполнить операцию без подключения: {}", _lastError);
        return false;
    }

    std::uint64_t MsSqlConnection::Execute(const std::string& query)
    {
        if (!EnsureConnected())
            return 0;

        const MsSqlExecution execution = _session->Run(query, {}, false);
        if (!execution.success)
        {
            _lastError = _session->GetLastError();
            return 0;
        }

        _lastError.clear();
        return execution.affectedRows;
    }

    std::unique_ptr<IDatabaseResult> MsSqlConnection::Query(const std::string& query)
    {
        if (!EnsureConnected())
            return nullptr;

        MsSqlExecution execution = _session->Run(query, {}, true);
        if (!execution.success)
        {
            _lastError = _session->GetLastError();
            return nullptr;
        }

        _lastError.clear();
        return std::move(execution.result);
    }

    std::unique_ptr<IDatabaseStatement> MsSqlConnection::PrepareStatement(const std::string& query)
    {
        if (!EnsureConnected())
            return nullptr;

        auto statement = std::make_unique<MsSqlStatement>(_session, query);
        if (!statement->Prepare())
        {
            _lastError = statement->GetLastError();
            return nullptr;
        }

        _lastError.clear();
        return statement;
    }

    bool MsSqlConnection::ExecuteCommand(std::string_view sql)
    {
        if (!EnsureConnected())
            return false;

        const MsSqlExecution execution = _session->Run(sql, {}, false);
        if (!execution.success)
        {
            _lastError = _session->GetLastError();
            return false;
        }

        _lastError.clear();
        return true;
    }

    bool MsSqlConnection::BeginTransaction()
    {
        if (_inTransaction)
        {
            _lastError = "MsSqlConnection: транзакция уже открыта";
            UC_LOG_WARN(Logging::LogCategory::Database, "MSSQL: {}", _lastError);
            return false;
        }

        if (!ExecuteCommand("BEGIN TRANSACTION"))
            return false;

        _inTransaction = true;
        return true;
    }

    bool MsSqlConnection::Commit()
    {
        if (!_inTransaction)
        {
            _lastError = "MsSqlConnection: нет активной транзакции";
            UC_LOG_WARN(Logging::LogCategory::Database, "MSSQL: попытка фиксации без активной транзакции");
            return false;
        }

        const bool ok = ExecuteCommand("COMMIT TRANSACTION");
        _inTransaction = false;
        return ok;
    }

    bool MsSqlConnection::Rollback()
    {
        if (!_inTransaction)
        {
            _lastError = "MsSqlConnection: нет активной транзакции";
            UC_LOG_WARN(Logging::LogCategory::Database, "MSSQL: попытка отката без активной транзакции");
            return false;
        }

        // Сервер мог уже откатить транзакцию сам (например, при XACT_ABORT или серьёзной ошибке).
        const bool ok = ExecuteCommand("IF @@TRANCOUNT > 0 ROLLBACK TRANSACTION");
        _inTransaction = false;
        return ok;
    }

    std::string MsSqlConnection::GetLastError() const
    {
        if (!_lastError.empty())
            return _lastError;

        if (_session != nullptr)
            return _session->GetLastError();

        return {};
    }
}
