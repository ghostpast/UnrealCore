/*
* Copyright (C) 2026 Unreal Core
* Условия использования указаны в файле LICENSE.md в корне проекта.
*/

#include "MsSqlStatement.h"

#include "logging/Log.h"
#include "logging/LogCategory.h"

#include <charconv>
#include <format>
#include <limits>
#include <utility>

namespace UnrealCore::Database
{
    namespace
    {
        // Длиннее этого строки уходят как varchar(max) (CS_TEXT_TYPE, TDS 7.2+),
        // короче — как varchar(n) (CS_LONGCHAR_TYPE).
        constexpr std::size_t MaxShortStringLength = 8000;

        // Позиция сразу после закрывающей кавычки ('...', "...", [...]).
        // Удвоенная закрывающая кавычка считается экранированной.
        std::size_t SkipQuoted(std::string_view text, std::size_t position) noexcept
        {
            const char quote = text[position] == '[' ? ']' : text[position];

            for (++position; position < text.size(); ++position)
            {
                if (text[position] != quote)
                    continue;

                if (position + 1 >= text.size() || text[position + 1] != quote)
                    return position + 1;

                ++position;
            }

            return text.size();
        }

        // Позиция сразу после комментария (-- ... \n или /* ... */).
        // Если комментария нет, возвращает следующую позицию.
        std::size_t SkipComment(std::string_view text, std::size_t position) noexcept
        {
            const char next = position + 1 < text.size() ? text[position + 1] : '\0';

            if (text[position] == '-' && next == '-')
            {
                const std::size_t end = text.find('\n', position + 2);
                return end == std::string_view::npos ? text.size() : end + 1;
            }

            if (text[position] == '/' && next == '*')
            {
                const std::size_t end = text.find("*/", position + 2);
                return end == std::string_view::npos ? text.size() : end + 2;
            }

            return position + 1;
        }
    }

    MsSqlStatement::MsSqlStatement(std::weak_ptr<MsSqlSession> session, std::string query)
        : _session(std::move(session))
        , _query(std::move(query))
    {
    }

    std::size_t MsSqlStatement::CountPlaceholders(std::string_view query) noexcept
    {
        std::size_t count = 0;
        std::size_t position = 0;

        while (position < query.size())
        {
            switch (query[position])
            {
            case '\'':
            case '"':
            case '[':
                position = SkipQuoted(query, position);
                break;

            case '-':
            case '/':
                position = SkipComment(query, position);
                break;

            case '?':
                ++count;
                ++position;
                break;

            default:
                ++position;
                break;
            }
        }

        return count;
    }

    bool MsSqlStatement::Prepare()
    {
        if (_prepared)
            return true;

        const auto session = _session.lock();
        if (session == nullptr || !session->IsAlive())
        {
            _lastError = "MsSqlStatement: соединение отсутствует";
            UC_LOG_ERROR(Logging::LogCategory::Database, "MSSQL: {}", _lastError);
            return false;
        }

        if (_query.empty())
        {
            _lastError = "MsSqlStatement: пустой текст запроса";
            UC_LOG_ERROR(Logging::LogCategory::Database, "MSSQL: {}", _lastError);
            return false;
        }

        _placeholderCount = CountPlaceholders(_query);

        // Непривязанные параметры передаются как NULL (как в PostgreSqlStatement).
        _parameters.assign(_placeholderCount, MsSqlParameter{});

        _lastError.clear();
        _prepared = true;
        return true;
    }

    void MsSqlStatement::EnsureCapacity(std::uint32_t paramIndex)
    {
        const std::size_t required = static_cast<std::size_t>(paramIndex) + 1;
        if (_parameters.size() < required)
            _parameters.resize(required);
    }

    void MsSqlStatement::SetValue(std::uint32_t paramIndex, CS_INT dataType, std::string data)
    {
        EnsureCapacity(paramIndex);

        MsSqlParameter& parameter = _parameters[paramIndex];
        parameter.dataType = dataType;
        parameter.data = std::move(data);
        parameter.isNull = false;
    }

    void MsSqlStatement::BindNull(std::uint32_t paramIndex)
    {
        EnsureCapacity(paramIndex);
        _parameters[paramIndex] = MsSqlParameter{};
    }

    void MsSqlStatement::BindString(std::uint32_t paramIndex, const std::string& value)
    {
        // Строка передаётся в UTF-8 и перекодируется FreeTDS в кодировку сервера (varchar).
        const CS_INT dataType = value.size() > MaxShortStringLength ? CS_TEXT_TYPE : CS_LONGCHAR_TYPE;
        SetValue(paramIndex, dataType, value);
    }

    void MsSqlStatement::BindInt32(std::uint32_t paramIndex, std::int32_t value)
    {
        SetBinary(paramIndex, CS_INT_TYPE, static_cast<CS_INT>(value));
    }

    void MsSqlStatement::BindInt64(std::uint32_t paramIndex, std::int64_t value)
    {
        SetBinary(paramIndex, CS_BIGINT_TYPE, static_cast<CS_BIGINT>(value));
    }

    void MsSqlStatement::BindUInt32(std::uint32_t paramIndex, std::uint32_t value)
    {
        // В SQL Server нет беззнаковых типов: uint32 целиком помещается в bigint.
        SetBinary(paramIndex, CS_BIGINT_TYPE, static_cast<CS_BIGINT>(value));
    }

    void MsSqlStatement::BindUInt64(std::uint32_t paramIndex, std::uint64_t value)
    {
        if (value <= static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max()))
        {
            SetBinary(paramIndex, CS_BIGINT_TYPE, static_cast<CS_BIGINT>(value));
            return;
        }

        // Значение за пределами bigint передаётся текстом; сервер неявно приведёт его,
        // например, к decimal(20, 0).
        char buffer[32]{};
        const auto result = std::to_chars(buffer, buffer + sizeof(buffer), value);
        SetValue(paramIndex, CS_LONGCHAR_TYPE, std::string{buffer, result.ptr});
    }

    void MsSqlStatement::BindFloat(std::uint32_t paramIndex, float value)
    {
        SetBinary(paramIndex, CS_REAL_TYPE, static_cast<CS_REAL>(value));
    }

    void MsSqlStatement::BindDouble(std::uint32_t paramIndex, double value)
    {
        SetBinary(paramIndex, CS_FLOAT_TYPE, static_cast<CS_FLOAT>(value));
    }

    void MsSqlStatement::BindBool(std::uint32_t paramIndex, bool value)
    {
        SetBinary(paramIndex, CS_BIT_TYPE, static_cast<CS_BIT>(value ? 1 : 0));
    }

    std::shared_ptr<MsSqlSession> MsSqlStatement::AcquireSession()
    {
        if (!_prepared)
        {
            _lastError = "MsSqlStatement: запрос не подготовлен";
            UC_LOG_ERROR(Logging::LogCategory::Database, "MSSQL: {}", _lastError);
            return nullptr;
        }

        auto session = _session.lock();
        if (session == nullptr || !session->IsAlive())
        {
            _lastError = "MsSqlStatement: соединение закрыто";
            UC_LOG_ERROR(Logging::LogCategory::Database, "MSSQL: {}", _lastError);
            return nullptr;
        }

        if (_parameters.size() != _placeholderCount)
        {
            _lastError = std::format(
                "MsSqlStatement: привязан параметр с индексом {}, а в запросе плейсхолдеров '?': {}",
                _parameters.size() - 1, _placeholderCount);
            UC_LOG_ERROR(Logging::LogCategory::Database, "MSSQL: {}", _lastError);
            return nullptr;
        }

        return session;
    }

    MsSqlExecution MsSqlStatement::Run(bool captureRows)
    {
        const auto session = AcquireSession();
        if (session == nullptr)
            return {};

        MsSqlExecution execution = session->Run(_query, _parameters, captureRows);

        if (execution.success)
            _lastError.clear();
        else
            _lastError = session->GetLastError();

        return execution;
    }

    std::uint64_t MsSqlStatement::Execute()
    {
        const MsSqlExecution execution = Run(false);
        return execution.success ? execution.affectedRows : 0;
    }

    std::unique_ptr<IDatabaseResult> MsSqlStatement::ExecuteQuery()
    {
        MsSqlExecution execution = Run(true);
        if (!execution.success)
            return nullptr;

        return std::move(execution.result);
    }
}
