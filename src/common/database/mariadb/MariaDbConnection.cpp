/*
* Copyright (C) 2026 Unreal Core
* Условия использования указаны в файле LICENSE.md в корне проекта.
*/

#include "MariaDbConnection.h"

#include "MariaDbResult.h"
#include "MariaDbStatement.h"

#include <utility>

namespace UnrealCore::Database
{
    bool MariaDbConnection::SetBoolOption(MYSQL* handle, mysql_option option, bool value)
    {
        const my_bool flag = value ? 1 : 0;
        return mysql_optionsv(handle, option, &flag) == 0;
    }

    bool MariaDbConnection::SetStringOption(MYSQL* handle, mysql_option option, const std::string& value)
    {
        if (value.empty())
            return true;

        return mysql_optionsv(handle, option, value.c_str()) == 0;
    }

    bool MariaDbConnection::ApplySslOptions(MYSQL* handle, const SslConfig& ssl)
    {
        // Prefer/Require: TLS включён, а при недоступности его на сервере
        // коннектор продолжает без шифрования (как sslmode=prefer в libpq).
        // Disable: TLS выключен. Проверка сертификата — только VerifyCA/VerifyFull.
        if (!SetBoolOption(handle, MYSQL_OPT_SSL_ENFORCE, ssl.UsesTls())
            || !SetBoolOption(handle, MYSQL_OPT_SSL_VERIFY_SERVER_CERT, ssl.VerifiesServer()))
        {
            return false;
        }

        if (!ssl.UsesTls())
            return true;

        return SetStringOption(handle, MYSQL_OPT_SSL_CA, ssl.caFile)
            && SetStringOption(handle, MYSQL_OPT_SSL_CAPATH, ssl.caPath)
            && SetStringOption(handle, MYSQL_OPT_SSL_CERT, ssl.certFile)
            && SetStringOption(handle, MYSQL_OPT_SSL_KEY, ssl.keyFile)
            && SetStringOption(handle, MYSQL_OPT_SSL_CIPHER, ssl.cipher)
            && SetStringOption(handle, MYSQL_OPT_SSL_CRL, ssl.crlFile);
    }

    bool MariaDbConnection::FailConnect(std::string error)
    {
        if (m_handle != nullptr)
        {
            mysql_close(m_handle);
            m_handle = nullptr;
        }

        m_connected = false;
        m_lastError = std::move(error);
        return false;
    }

    MariaDbConnection::MariaDbConnection()
        : m_handle(nullptr)
        , m_connected(false)
    {
    }

    MariaDbConnection::~MariaDbConnection()
    {
        Disconnect();
    }

    bool MariaDbConnection::Connect(const DatabaseConfig& config)
    {
        Disconnect();
        m_lastError.clear();

        m_handle = mysql_init(nullptr);
        if (m_handle == nullptr)
        {
            return FailConnect("MariaDbConnection: не удалось выделить дескриптор соединения");
        }

        const unsigned int timeout = config.connectTimeoutSeconds;
        if (mysql_options(m_handle, MYSQL_OPT_CONNECT_TIMEOUT, &timeout) != 0
            || !ApplySslOptions(m_handle, config.ssl))
        {
            return FailConnect("MariaDbConnection: не удалось задать параметры подключения");
        }

        MYSQL* result = mysql_real_connect(
            m_handle,
            config.host.c_str(),
            config.user.c_str(),
            config.password.c_str(),
            config.database.c_str(),
            config.port,
            nullptr,
            0);

        if (result == nullptr)
        {
            return FailConnect(mysql_error(m_handle));
        }

        // Без проверки сертификата коннектор молча откатывается на открытое
        // соединение, если сервер не поддерживает TLS, — для обязательного TLS
        // проверяем результат сами.
        if (config.ssl.RequiresTls() && mysql_get_ssl_cipher(m_handle) == nullptr)
        {
            return FailConnect("MariaDbConnection: сервер не поддерживает TLS-соединение");
        }

        m_connected = true;
        return true;
    }

    void MariaDbConnection::Disconnect()
    {
        if (m_handle != nullptr)
        {
            mysql_close(m_handle);
            m_handle = nullptr;
        }

        m_connected = false;
        m_lastError.clear();
    }

    bool MariaDbConnection::IsConnected() const
    {
        return m_connected;
    }

    std::uint64_t MariaDbConnection::Execute(const std::string& query)
    {
        if (!m_connected)
        {
            return 0;
        }

        if (mysql_real_query(m_handle, query.c_str(), query.size()) != 0)
        {
            return 0;
        }

        return static_cast<std::uint64_t>(mysql_affected_rows(m_handle));
    }

    std::unique_ptr<IDatabaseResult> MariaDbConnection::Query(const std::string& query)
    {
        if (!m_connected)
        {
            return nullptr;
        }

        if (mysql_real_query(m_handle, query.c_str(), query.size()) != 0)
        {
            return nullptr;
        }

        MYSQL_RES* rawResult = mysql_store_result(m_handle);
        if (rawResult == nullptr)
        {
            return nullptr;
        }

        return std::make_unique<MariaDbResult>(rawResult);
    }

    std::unique_ptr<IDatabaseStatement> MariaDbConnection::PrepareStatement(const std::string& query)
    {
        if (!m_connected)
        {
            return nullptr;
        }

        MYSQL_STMT* stmt = mysql_stmt_init(m_handle);
        if (stmt == nullptr)
        {
            return nullptr;
        }

        if (mysql_stmt_prepare(stmt, query.c_str(), query.size()) != 0)
        {
            mysql_stmt_close(stmt);
            return nullptr;
        }

        return std::make_unique<MariaDbStatement>(stmt);
    }

    bool MariaDbConnection::BeginTransaction()
    {
        if (!m_connected)
        {
            return false;
        }

        static const std::string query = "START TRANSACTION";
        return mysql_real_query(m_handle, query.c_str(), query.size()) == 0;
    }

    bool MariaDbConnection::Commit()
    {
        if (!m_connected)
        {
            return false;
        }

        return mysql_commit(m_handle) == 0;
    }

    bool MariaDbConnection::Rollback()
    {
        if (!m_connected)
        {
            return false;
        }

        return mysql_rollback(m_handle) == 0;
    }

    std::string MariaDbConnection::GetLastError() const
    {
        if (!m_lastError.empty())
        {
            return m_lastError;
        }

        if (m_handle == nullptr)
        {
            return "Нет соединения";
        }

        return mysql_error(m_handle);
    }
}
