/*
* Copyright (C) 2026 Unreal Core
* Условия использования указаны в файле LICENSE.md в корне проекта.
*/

#pragma once

#include "../IDatabaseConnection.h"
#include "MsSqlResult.h"

#include <ctpublic.h>

#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <string_view>

namespace UnrealCore::Database
{
    // Значение параметра запроса в представлении CT-Library.
    struct MsSqlParameter
    {
        CS_INT dataType{CS_LONGCHAR_TYPE};

        // Для чисел — байты значения (memcpy), для строк — текст в UTF-8.
        std::string data;

        bool isNull{true};
    };

    // Итог выполнения пакета команд.
    struct MsSqlExecution
    {
        bool success{false};
        std::uint64_t affectedRows{0};

        // Заполняется только при captureRows == true (первый набор строк пакета).
        std::unique_ptr<MsSqlResult> result;
    };

    // Владеет контекстом и соединением CT-Library (FreeTDS), выполняет команды
    // и собирает диагностические сообщения клиента и сервера.
    // Разделяется между MsSqlConnection (shared_ptr) и MsSqlStatement (weak_ptr),
    // поэтому подготовленные запросы не переживают закрытое соединение.
    class MsSqlSession final
    {
    public:
        MsSqlSession() = default;
        ~MsSqlSession();

        MsSqlSession(const MsSqlSession&) = delete;
        MsSqlSession& operator=(const MsSqlSession&) = delete;

        bool Open(const DatabaseConfig& config);
        void Close();
        bool IsAlive() const;

        // Выполняет пакет T-SQL. Параметры подставляются вместо плейсхолдеров '?'
        // (FreeTDS отправляет такой запрос через sp_executesql).
        MsSqlExecution Run(std::string_view sql, std::span<const MsSqlParameter> parameters, bool captureRows);

        const std::string& GetLastError() const noexcept { return _lastError; }

    private:
        static CS_RETCODE ClientMessageCallback(CS_CONTEXT* context, CS_CONNECTION* connection, CS_CLIENTMSG* message);
        static CS_RETCODE ServerMessageCallback(CS_CONTEXT* context, CS_CONNECTION* connection, CS_SERVERMSG* message);
        static MsSqlSession* FromHandles(CS_CONTEXT* context, CS_CONNECTION* connection);

        bool InitializeContext(const DatabaseConfig& config);
        bool InitializeConnection(const DatabaseConfig& config);

        bool BuildCommand(CS_COMMAND* command, std::string_view sql, std::span<const MsSqlParameter> parameters);
        bool ProcessResults(CS_COMMAND* command, bool captureRows, MsSqlExecution& execution);
        bool FetchRows(CS_COMMAND* command, std::unique_ptr<MsSqlResult>& output);
        static bool DiscardCurrentResult(CS_COMMAND* command);

        void ResetDiagnostics();
        void AddMessage(std::string message);

        // Переносит накопленную диагностику в _lastError (или fallback, если сообщений нет).
        void SetFailure(std::string_view fallback);

        void ReleaseHandles();

        CS_CONTEXT* _context{nullptr};
        CS_CONNECTION* _connection{nullptr};

        bool _libraryInitialized{false};
        bool _connected{false};

        // Сообщения, накопленные callback'ами за текущую операцию.
        std::string _diagnostics;
        bool _serverError{false};

        std::string _lastError;
    };
}
