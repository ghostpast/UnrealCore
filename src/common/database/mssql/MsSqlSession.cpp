/*
* Copyright (C) 2026 Unreal Core
* Условия использования указаны в файле LICENSE.md в корне проекта.
*/

#include "MsSqlSession.h"

#include "logging/Log.h"
#include "logging/LogCategory.h"

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <format>
#include <limits>
#include <optional>
#include <utility>
#include <vector>

// В cspublic.h FreeTDS имя cs_dt_crack подменяется макросом на cs_dt_crack_v2,
// однако Windows-библиотека ct.lib экспортирует только cs_dt_crack
// (см. src/deps/freetds/src/ctlib/ctlib.def). Возвращаем исходное имя;
// большие типы дат разбираются ниже самостоятельно.
#ifdef cs_dt_crack
#undef cs_dt_crack
#endif

namespace UnrealCore::Database
{
    namespace
    {
        constexpr std::uint16_t DefaultPort = 1433;

        // Буфер для типов, которые конвертируются в текст (числа, money, GUID, bit).
        constexpr CS_INT TextBufferSize = 256;

        // Строковые колонки длиннее этого значения (а также varchar(max), text, xml)
        // читаются порциями через ct_get_data, без предварительной привязки буфера.
        constexpr CS_INT MaxBoundCharLength = 64 * 1024;

        constexpr std::size_t RawChunkSize = 64 * 1024;

        // Настройки сессии, которые ODBC-драйверы выставляют автоматически,
        // а CT-Library — нет. Без них не работают индексы по вычисляемым колонкам
        // и индексированные представления. TEXTSIZE снимает обрезку (n)varchar(max).
        constexpr std::string_view SessionSetupSql =
            "SET ANSI_NULLS ON;"
            "SET ANSI_PADDING ON;"
            "SET ANSI_WARNINGS ON;"
            "SET ARITHABORT ON;"
            "SET CONCAT_NULL_YIELDS_NULL ON;"
            "SET QUOTED_IDENTIFIER ON;"
            "SET ANSI_NULL_DFLT_ON ON;"
            "SET TEXTSIZE 2147483647;";

        // Сообщения сервера с уровнем <= 10 — информационные (PRINT, смена БД и т.п.).
        constexpr CS_INT MaxInformationalSeverity = 10;

        enum class ColumnKind
        {
            Text,     // привязка с конвертацией в CS_CHAR
            DateTime, // привязка в родном типе и форматирование в ISO 8601
            Raw       // чтение байтов через ct_get_data
        };

        struct ColumnBinding
        {
            ColumnKind kind{ColumnKind::Text};
            CS_INT dataType{CS_CHAR_TYPE};
            std::vector<char> buffer;
            CS_INT copied{0};
            CS_SMALLINT indicator{0};
        };

        // RAII-обёртка над CS_COMMAND.
        class CommandHandle final
        {
        public:
            explicit CommandHandle(CS_CONNECTION* connection) noexcept
            {
                if (ct_cmd_alloc(connection, &_command) != CS_SUCCEED)
                    _command = nullptr;
            }

            ~CommandHandle()
            {
                if (_command != nullptr)
                    ct_cmd_drop(_command);
            }

            CommandHandle(const CommandHandle&) = delete;
            CommandHandle& operator=(const CommandHandle&) = delete;

            CS_COMMAND* Get() const noexcept { return _command; }
            explicit operator bool() const noexcept { return _command != nullptr; }

        private:
            CS_COMMAND* _command{nullptr};
        };

        bool IsCharacterType(CS_INT type) noexcept
        {
            return type == CS_CHAR_TYPE || type == CS_VARCHAR_TYPE;
        }

        bool IsBinaryType(CS_INT type) noexcept
        {
            return type == CS_BINARY_TYPE || type == CS_VARBINARY_TYPE
                || type == CS_LONGBINARY_TYPE || type == CS_IMAGE_TYPE;
        }

        bool IsLargeTextType(CS_INT type) noexcept
        {
            // xml приходит как CS_LONGCHAR_TYPE, ntext — как CS_TEXT_TYPE.
            return type == CS_TEXT_TYPE || type == CS_LONGCHAR_TYPE || type == CS_XML_TYPE;
        }

        bool IsDateTimeType(CS_INT type) noexcept
        {
            switch (type)
            {
            case CS_DATETIME_TYPE:
            case CS_DATETIME4_TYPE:
            case CS_DATE_TYPE:
            case CS_TIME_TYPE:
            case CS_BIGDATETIME_TYPE:
            case CS_BIGTIME_TYPE:
                return true;

            default:
                return false;
            }
        }

        CS_INT DateTimeStorageSize(CS_INT type) noexcept
        {
            switch (type)
            {
            case CS_DATETIME_TYPE:
                return static_cast<CS_INT>(sizeof(CS_DATETIME));

            case CS_DATETIME4_TYPE:
                return static_cast<CS_INT>(sizeof(CS_DATETIME4));

            case CS_DATE_TYPE:
                return static_cast<CS_INT>(sizeof(CS_DATE));

            case CS_TIME_TYPE:
                return static_cast<CS_INT>(sizeof(CS_TIME));

            default:
                return static_cast<CS_INT>(sizeof(CS_BIGDATETIME));
            }
        }

        ColumnKind Classify(const CS_DATAFMT& format) noexcept
        {
            if (IsDateTimeType(format.datatype))
                return ColumnKind::DateTime;

            if (IsBinaryType(format.datatype) || IsLargeTextType(format.datatype))
                return ColumnKind::Raw;

            // Колонки (n)varchar(max) описываются как CS_CHAR_TYPE с огромной длиной.
            if (IsCharacterType(format.datatype))
            {
                if (format.maxlength <= 0 || format.maxlength > MaxBoundCharLength)
                    return ColumnKind::Raw;
            }

            return ColumnKind::Text;
        }

        // Разбирает CS_BIGTIME_TYPE и CS_BIGDATETIME_TYPE вручную.
        // Старая cs_dt_crack для них возвращает CS_FAIL, а cs_dt_crack_v2
        // на Windows не экспортируется. Алгоритм повторяет tds_datecrack
        // из FreeTDS (src/tds/convert.c).
        bool CrackBigDateTime(CS_INT type, const void* value, CS_DATEREC& record) noexcept
        {
            static_assert(sizeof(CS_BIGDATETIME) == sizeof(std::uint64_t));
            static_assert(sizeof(CS_BIGTIME) == sizeof(std::uint64_t));

            std::uint64_t raw = 0;
            std::memcpy(&raw, value, sizeof(raw));

            constexpr std::uint64_t BigDateTimeBias = 693961;
            int daysSinceEpoch = 0;
            unsigned int time = 0;
            int decimicroseconds = 0;
            int seconds = 0;

            if (type == CS_BIGTIME_TYPE)
            {
                decimicroseconds = static_cast<int>((raw % 1000000u) * 10u);
                time = static_cast<unsigned int>((raw / 1000000u) % 86400u);
                seconds = static_cast<int>(time % 60u);
                time /= 60u;
            }
            else if (type == CS_BIGDATETIME_TYPE)
            {
                decimicroseconds = static_cast<int>((raw % 1000000u) * 10u);
                raw /= 1000000u;
                seconds = static_cast<int>(raw % 60u);
                raw /= 60u;
                time = static_cast<unsigned int>(raw % (24u * 60u));
                daysSinceEpoch = static_cast<int>(raw / (24u * 60u) - BigDateTimeBias);
            }
            else
            {
                return false;
            }

            int l = daysSinceEpoch + (146038 + 146097 * 4);
            const int weekday = (l + 4) % 7;
            const int century = (4 * l) / 146097;
            l = l - (146097 * century + 3) / 4;
            const int yearInCentury = (4000 * (l + 1)) / 1461001;
            l = l - (1461 * yearInCentury) / 4;
            int dayOfYear = l >= 306 ? l - 305 : l + 60;
            l += 31;
            const int j = (80 * l) / 2447;
            const int day = l - (2447 * j) / 80;
            const int monthIndex = j / 11;
            const int month = j + 1 - 12 * monthIndex;
            const int year = 100 * (century - 1) + yearInCentury + monthIndex;
            if (monthIndex == 0 && (year & 3) == 0 && (year % 100 != 0 || year % 400 == 0))
                ++dayOfYear;

            record.dateyear = year;
            record.datemonth = month;
            record.datedmonth = day;
            record.datedyear = dayOfYear;
            record.datedweek = weekday;
            record.datehour = static_cast<int>(time / 60u);
            record.dateminute = static_cast<int>(time % 60u);
            record.datesecond = seconds;
            record.datemsecond = decimicroseconds / 10000;
            record.datetzone = 0;
            record.datesecfrac = decimicroseconds / 10;
            record.datesecprec = 1000000;
            return true;
        }

        // Форматирует значение даты/времени в ISO 8601.
        // Смещение часового пояса (datetimeoffset) CT-Library не передаёт.
        std::optional<std::string> FormatDateTime(CS_CONTEXT* context, CS_INT type, void* value)
        {
            CS_DATEREC record{};
            const bool cracked = (type == CS_BIGDATETIME_TYPE || type == CS_BIGTIME_TYPE)
                ? CrackBigDateTime(type, value, record)
                : cs_dt_crack(context, type, value, &record) == CS_SUCCEED;
            if (!cracked)
                return std::nullopt;

            // В CS_DATEREC месяц нумеруется с нуля.
            const int year = record.dateyear;
            const int month = record.datemonth + 1;
            const int day = record.datedmonth;
            const int hour = record.datehour;
            const int minute = record.dateminute;
            const int second = record.datesecond;

            switch (type)
            {
            case CS_DATE_TYPE:
                return std::format("{:04}-{:02}-{:02}", year, month, day);

            case CS_TIME_TYPE:
                return std::format("{:02}:{:02}:{:02}.{:03}", hour, minute, second, record.datemsecond);

            case CS_BIGTIME_TYPE:
                return std::format("{:02}:{:02}:{:02}.{:06}", hour, minute, second, record.datesecfrac);

            case CS_BIGDATETIME_TYPE:
                return std::format("{:04}-{:02}-{:02} {:02}:{:02}:{:02}.{:06}",
                    year, month, day, hour, minute, second, record.datesecfrac);

            default:
                return std::format("{:04}-{:02}-{:02} {:02}:{:02}:{:02}.{:03}",
                    year, month, day, hour, minute, second, record.datemsecond);
            }
        }

        // Читает значение колонки целиком через ct_get_data.
        // Возвращает false при ошибке; value == nullopt означает NULL.
        bool ReadRawColumn(CS_COMMAND* command, CS_INT item, std::vector<char>& chunk, std::optional<std::string>& value)
        {
            std::string data;

            for (;;)
            {
                CS_INT length = 0;
                const CS_RETCODE status = ct_get_data(
                    command, item, chunk.data(), static_cast<CS_INT>(chunk.size()), &length);

                if (status == CS_END_ITEM || status == CS_END_DATA)
                {
                    // При включённом CS_NOTE_EMPTY_DATA NULL обозначается длиной -1.
                    if (length < 0)
                    {
                        value.reset();
                        return true;
                    }

                    data.append(chunk.data(), static_cast<std::size_t>(length));
                    value = std::move(data);
                    return true;
                }

                if (status != CS_SUCCEED)
                    return false;

                data.append(chunk.data(), static_cast<std::size_t>(std::max<CS_INT>(length, 0)));
            }
        }

        // Строка сообщения CT-Library может не завершаться нулём и содержать перевод строки в конце.
        std::string ExtractMessage(const CS_CHAR* text, CS_INT length, std::size_t capacity)
        {
            std::size_t size = (length >= 0)
                ? std::min(static_cast<std::size_t>(length), capacity)
                : ::strnlen(text, capacity);

            while (size > 0 && (text[size - 1] == '\n' || text[size - 1] == '\r' || text[size - 1] == ' '))
                --size;

            return std::string{text, size};
        }
    }

    MsSqlSession::~MsSqlSession()
    {
        ReleaseHandles();
    }

    MsSqlSession* MsSqlSession::FromHandles(CS_CONTEXT* context, CS_CONNECTION* connection)
    {
        MsSqlSession* session = nullptr;

        if (connection != nullptr
            && ct_con_props(connection, CS_GET, CS_USERDATA, &session, static_cast<CS_INT>(sizeof(session)), nullptr) == CS_SUCCEED
            && session != nullptr)
        {
            return session;
        }

        session = nullptr;

        if (context != nullptr
            && cs_config(context, CS_GET, CS_USERDATA, &session, static_cast<CS_INT>(sizeof(session)), nullptr) == CS_SUCCEED)
        {
            return session;
        }

        return nullptr;
    }

    CS_RETCODE MsSqlSession::ClientMessageCallback(CS_CONTEXT* context, CS_CONNECTION* connection, CS_CLIENTMSG* message)
    {
        MsSqlSession* session = FromHandles(context, connection);
        if (session == nullptr || message == nullptr || message->severity == CS_SV_INFORM)
            return CS_SUCCEED;

        std::string text = "FreeTDS: " + ExtractMessage(message->msgstring, message->msgstringlen, sizeof(message->msgstring));

        if (message->osstringlen > 0)
        {
            text += " (";
            text += ExtractMessage(message->osstring, message->osstringlen, sizeof(message->osstring));
            text += ')';
        }

        session->AddMessage(std::move(text));
        return CS_SUCCEED;
    }

    CS_RETCODE MsSqlSession::ServerMessageCallback(CS_CONTEXT* context, CS_CONNECTION* connection, CS_SERVERMSG* message)
    {
        MsSqlSession* session = FromHandles(context, connection);
        if (session == nullptr || message == nullptr || message->severity <= MaxInformationalSeverity)
            return CS_SUCCEED;

        session->_serverError = true;
        session->AddMessage(std::format("SQL Server [Msg {}, Level {}, State {}, Line {}]: {}",
            message->msgnumber,
            message->severity,
            message->state,
            message->line,
            ExtractMessage(message->text, message->textlen, sizeof(message->text))));

        return CS_SUCCEED;
    }

    void MsSqlSession::ResetDiagnostics()
    {
        _diagnostics.clear();
        _serverError = false;
    }

    void MsSqlSession::AddMessage(std::string message)
    {
        if (message.empty())
            return;

        if (!_diagnostics.empty())
            _diagnostics.push_back('\n');

        _diagnostics += message;
    }

    void MsSqlSession::SetFailure(std::string_view fallback)
    {
        if (!_diagnostics.empty())
            _lastError = _diagnostics;
        else
            _lastError = std::format("MsSqlSession: {}", fallback);

        UC_LOG_ERROR(Logging::LogCategory::Database, "MSSQL: {}", _lastError);
    }

    bool MsSqlSession::InitializeContext(const DatabaseConfig& config)
    {
        if (cs_ctx_alloc(CS_VERSION_100, &_context) != CS_SUCCEED)
        {
            _context = nullptr;
            SetFailure("не удалось выделить контекст CT-Library");
            return false;
        }

        // Указатель на сессию нужен callback'ам, чтобы сохранять сообщения.
        MsSqlSession* self = this;
        if (cs_config(_context, CS_SET, CS_USERDATA, &self, static_cast<CS_INT>(sizeof(self)), nullptr) != CS_SUCCEED)
        {
            SetFailure("не удалось сохранить пользовательские данные контекста");
            return false;
        }

        if (ct_init(_context, CS_VERSION_100) != CS_SUCCEED)
        {
            SetFailure("не удалось инициализировать CT-Library");
            return false;
        }

        _libraryInitialized = true;

        if (ct_callback(_context, nullptr, CS_SET, CS_CLIENTMSG_CB,
                reinterpret_cast<CS_VOID*>(&MsSqlSession::ClientMessageCallback)) != CS_SUCCEED
            || ct_callback(_context, nullptr, CS_SET, CS_SERVERMSG_CB,
                reinterpret_cast<CS_VOID*>(&MsSqlSession::ServerMessageCallback)) != CS_SUCCEED)
        {
            SetFailure("не удалось установить обработчики сообщений");
            return false;
        }

        // NULL в ct_get_data возвращается как длина -1, а не как пустое значение.
        CS_INT noteEmptyData = CS_TRUE;
        if (ct_config(_context, CS_SET, CS_NOTE_EMPTY_DATA, &noteEmptyData, CS_UNUSED, nullptr) != CS_SUCCEED)
        {
            SetFailure("не удалось включить CS_NOTE_EMPTY_DATA");
            return false;
        }

        if (config.connectTimeoutSeconds > 0)
        {
            CS_INT timeout = static_cast<CS_INT>(std::min<std::uint32_t>(
                config.connectTimeoutSeconds, static_cast<std::uint32_t>(std::numeric_limits<CS_INT>::max())));

            if (ct_config(_context, CS_SET, CS_LOGIN_TIMEOUT, &timeout, CS_UNUSED, nullptr) != CS_SUCCEED)
            {
                SetFailure("не удалось задать таймаут подключения");
                return false;
            }
        }

        return true;
    }

    bool MsSqlSession::InitializeConnection(const DatabaseConfig& config)
    {
        if (ct_con_alloc(_context, &_connection) != CS_SUCCEED)
        {
            _connection = nullptr;
            SetFailure("не удалось выделить дескриптор соединения");
            return false;
        }

        MsSqlSession* self = this;
        if (ct_con_props(_connection, CS_SET, CS_USERDATA, &self, static_cast<CS_INT>(sizeof(self)), nullptr) != CS_SUCCEED)
        {
            SetFailure("не удалось сохранить пользовательские данные соединения");
            return false;
        }

        const auto setString = [this](CS_INT property, const std::string& value)
        {
            return ct_con_props(_connection, CS_SET, property,
                const_cast<char*>(value.c_str()), CS_NULLTERM, nullptr) == CS_SUCCEED;
        };

        // Формат CS_SERVERADDR во FreeTDS: "<хост> <порт>".
        const std::string host = config.host.empty() ? std::string{"localhost"} : config.host;
        const std::uint16_t port = config.port != 0 ? config.port : DefaultPort;
        const std::string serverAddress = std::format("{} {}", host, port);

        if (!setString(CS_USERNAME, config.user)
            || !setString(CS_PASSWORD, config.password)
            || !setString(CS_APPNAME, std::string{"UnrealCore"})
            || !setString(CS_CLIENTCHARSET, std::string{"UTF-8"})
            || !setString(CS_SERVERADDR, serverAddress))
        {
            SetFailure("не удалось задать параметры подключения");
            return false;
        }

        if (!config.database.empty() && !setString(CS_DATABASE, config.database))
        {
            SetFailure("не удалось задать имя базы данных");
            return false;
        }

        if (ct_connect(_connection, nullptr, 0) != CS_SUCCEED)
        {
            SetFailure(std::format("не удалось подключиться к {}", serverAddress));
            return false;
        }

        _connected = true;
        return true;
    }

    bool MsSqlSession::Open(const DatabaseConfig& config)
    {
        Close();
        ResetDiagnostics();

        if (!InitializeContext(config) || !InitializeConnection(config))
        {
            std::string error = std::move(_lastError);
            ReleaseHandles();
            _lastError = std::move(error);
            return false;
        }

        const MsSqlExecution setup = Run(SessionSetupSql, {}, false);
        if (!setup.success)
        {
            std::string error = std::move(_lastError);
            ReleaseHandles();
            _lastError = std::move(error);
            return false;
        }

        _lastError.clear();
        return true;
    }

    void MsSqlSession::Close()
    {
        ReleaseHandles();
    }

    void MsSqlSession::ReleaseHandles()
    {
        if (_connection != nullptr)
        {
            if (_connected && ct_close(_connection, CS_UNUSED) != CS_SUCCEED)
                ct_close(_connection, CS_FORCE_EXIT);

            ct_con_drop(_connection);
            _connection = nullptr;
        }

        _connected = false;

        if (_context != nullptr)
        {
            if (_libraryInitialized && ct_exit(_context, CS_UNUSED) != CS_SUCCEED)
                ct_exit(_context, CS_FORCE_EXIT);

            cs_ctx_drop(_context);
            _context = nullptr;
        }

        _libraryInitialized = false;
    }

    bool MsSqlSession::IsAlive() const
    {
        if (!_connected || _connection == nullptr)
            return false;

        CS_INT status = 0;
        if (ct_con_props(_connection, CS_GET, CS_CON_STATUS, &status, CS_UNUSED, nullptr) != CS_SUCCEED)
            return false;

        return (status & CS_CONSTAT_CONNECTED) != 0 && (status & CS_CONSTAT_DEAD) == 0;
    }

    bool MsSqlSession::BuildCommand(CS_COMMAND* command, std::string_view sql, std::span<const MsSqlParameter> parameters)
    {
        if (sql.size() > static_cast<std::size_t>(std::numeric_limits<CS_INT>::max()))
        {
            AddMessage("MsSqlSession: слишком длинный текст запроса");
            return false;
        }

        if (ct_command(command, CS_LANG_CMD, sql.data(), static_cast<CS_INT>(sql.size()), CS_UNUSED) != CS_SUCCEED)
            return false;

        for (const MsSqlParameter& parameter : parameters)
        {
            if (parameter.data.size() > static_cast<std::size_t>(std::numeric_limits<CS_INT>::max()))
            {
                AddMessage("MsSqlSession: слишком большое значение параметра");
                return false;
            }

            const auto length = static_cast<CS_INT>(parameter.data.size());

            // Имя не задаётся: FreeTDS сам сопоставит параметры плейсхолдерам '?' как @P1, @P2, ...
            CS_DATAFMT format{};
            format.datatype = parameter.dataType;
            format.status = CS_INPUTVALUE;
            format.maxlength = std::max<CS_INT>(length, 1);

            CS_VOID* data = parameter.isNull ? nullptr : const_cast<char*>(parameter.data.data());
            const CS_INT dataLength = parameter.isNull ? 0 : length;
            const CS_SMALLINT indicator = parameter.isNull ? -1 : 0;

            // ct_param копирует значение, поэтому буфер может быть временным.
            if (ct_param(command, &format, data, dataLength, indicator) != CS_SUCCEED)
                return false;
        }

        return true;
    }

    bool MsSqlSession::DiscardCurrentResult(CS_COMMAND* command)
    {
        return ct_cancel(nullptr, command, CS_CANCEL_CURRENT) == CS_SUCCEED;
    }

    bool MsSqlSession::FetchRows(CS_COMMAND* command, std::unique_ptr<MsSqlResult>& output)
    {
        CS_INT columnCount = 0;
        if (ct_res_info(command, CS_NUMDATA, &columnCount, CS_UNUSED, nullptr) != CS_SUCCEED || columnCount < 0)
        {
            DiscardCurrentResult(command);
            return false;
        }

        // Размер вектора фиксируется до привязки: CT-Library хранит адреса буферов.
        std::vector<ColumnBinding> columns(static_cast<std::size_t>(columnCount));

        for (CS_INT item = 1; item <= columnCount; ++item)
        {
            ColumnBinding& column = columns[static_cast<std::size_t>(item - 1)];

            CS_DATAFMT format{};
            if (ct_describe(command, item, &format) != CS_SUCCEED)
            {
                DiscardCurrentResult(command);
                return false;
            }

            column.kind = Classify(format);
            column.dataType = format.datatype;

            if (column.kind == ColumnKind::Raw)
                continue;

            CS_DATAFMT target{};
            target.format = CS_FMT_UNUSED;
            target.count = 1;

            if (column.kind == ColumnKind::DateTime)
            {
                target.datatype = format.datatype;
                target.maxlength = DateTimeStorageSize(format.datatype);
            }
            else
            {
                // Для строк ct_describe уже учитывает перекодировку в UTF-8.
                target.datatype = CS_CHAR_TYPE;
                target.maxlength = IsCharacterType(format.datatype) ? format.maxlength + 1 : TextBufferSize;
            }

            column.buffer.resize(static_cast<std::size_t>(target.maxlength));

            if (ct_bind(command, item, &target, column.buffer.data(), &column.copied, &column.indicator) != CS_SUCCEED)
            {
                DiscardCurrentResult(command);
                return false;
            }
        }

        auto result = std::make_unique<MsSqlResult>(static_cast<std::uint32_t>(columnCount));

        std::vector<char> chunk;
        bool ok = true;

        CS_INT rowsRead = 0;
        CS_RETCODE status = CS_SUCCEED;

        while ((status = ct_fetch(command, CS_UNUSED, CS_UNUSED, CS_UNUSED, &rowsRead)) == CS_SUCCEED
            || status == CS_ROW_FAIL)
        {
            if (status == CS_ROW_FAIL)
            {
                AddMessage("MsSqlSession: не удалось преобразовать данные строки результата");
                ok = false;
                continue;
            }

            std::vector<MsSqlResult::Cell> row(columns.size());

            for (std::size_t index = 0; index < columns.size(); ++index)
            {
                ColumnBinding& column = columns[index];

                switch (column.kind)
                {
                case ColumnKind::Raw:
                    if (chunk.empty())
                        chunk.resize(RawChunkSize);

                    if (!ReadRawColumn(command, static_cast<CS_INT>(index + 1), chunk, row[index]))
                    {
                        AddMessage("MsSqlSession: не удалось прочитать значение колонки");
                        ok = false;
                    }
                    break;

                case ColumnKind::DateTime:
                    if (column.indicator != -1)
                        row[index] = FormatDateTime(_context, column.dataType, column.buffer.data());
                    break;

                case ColumnKind::Text:
                    if (column.indicator != -1)
                    {
                        const auto length = std::clamp<CS_INT>(column.copied, 0, static_cast<CS_INT>(column.buffer.size()));
                        row[index].emplace(column.buffer.data(), static_cast<std::size_t>(length));
                    }
                    break;
                }
            }

            result->AppendRow(std::move(row));
        }

        if (status != CS_END_DATA)
        {
            DiscardCurrentResult(command);
            ok = false;
        }

        output = std::move(result);
        return ok;
    }

    bool MsSqlSession::ProcessResults(CS_COMMAND* command, bool captureRows, MsSqlExecution& execution)
    {
        bool failed = false;
        bool afterRowResult = false;

        bool hasDmlCount = false;
        std::uint64_t dmlRows = 0;
        std::uint64_t selectedRows = 0;

        CS_INT resultType = 0;
        CS_RETCODE status = CS_SUCCEED;

        while ((status = ct_results(command, &resultType)) == CS_SUCCEED)
        {
            switch (resultType)
            {
            case CS_ROW_RESULT:
                if (captureRows && !execution.result)
                {
                    if (!FetchRows(command, execution.result))
                        failed = true;
                }
                else if (!DiscardCurrentResult(command))
                {
                    failed = true;
                }

                afterRowResult = true;
                break;

            case CS_CMD_DONE:
            {
                // -1 — количество строк неизвестно (например, при SET NOCOUNT ON).
                CS_INT rowCount = -1;
                if (ct_res_info(command, CS_ROW_COUNT, &rowCount, CS_UNUSED, nullptr) == CS_SUCCEED && rowCount >= 0)
                {
                    if (afterRowResult)
                    {
                        selectedRows += static_cast<std::uint64_t>(rowCount);
                    }
                    else
                    {
                        dmlRows += static_cast<std::uint64_t>(rowCount);
                        hasDmlCount = true;
                    }
                }

                afterRowResult = false;
                break;
            }

            case CS_CMD_FAIL:
                failed = true;
                afterRowResult = false;
                break;

            case CS_CMD_SUCCEED:
                break;

            default:
                // CS_STATUS_RESULT, CS_PARAM_RESULT, CS_COMPUTE_RESULT и т.п. — не используются.
                if (!DiscardCurrentResult(command))
                    failed = true;
                break;
            }
        }

        if (status != CS_END_RESULTS)
        {
            ct_cancel(nullptr, command, CS_CANCEL_ALL);
            failed = true;
        }

        // Для пакетов только из SELECT возвращаем количество выбранных строк (как в PostgreSqlConnection).
        execution.affectedRows = hasDmlCount ? dmlRows : selectedRows;

        return !failed && !_serverError;
    }

    MsSqlExecution MsSqlSession::Run(std::string_view sql, std::span<const MsSqlParameter> parameters, bool captureRows)
    {
        MsSqlExecution execution;
        ResetDiagnostics();

        if (!IsAlive())
        {
            _lastError = "MsSqlSession: соединение не установлено";
            UC_LOG_ERROR(Logging::LogCategory::Database, "MSSQL: {}", _lastError);
            return execution;
        }

        CommandHandle command(_connection);
        if (!command)
        {
            SetFailure("не удалось выделить команду");
            return execution;
        }

        if (!BuildCommand(command.Get(), sql, parameters))
        {
            SetFailure("не удалось подготовить команду");
            return execution;
        }

        if (ct_send(command.Get()) != CS_SUCCEED)
        {
            ct_cancel(nullptr, command.Get(), CS_CANCEL_ALL);
            SetFailure("не удалось отправить команду на сервер");
            return execution;
        }

        if (!ProcessResults(command.Get(), captureRows, execution))
        {
            SetFailure("выполнение команды завершилось ошибкой");
            execution.result.reset();
            execution.affectedRows = 0;
            return execution;
        }

        // Пакет без наборов строк (например, только INSERT) даёт пустой результат.
        if (captureRows && !execution.result)
            execution.result = std::make_unique<MsSqlResult>(0);

        _lastError.clear();
        execution.success = true;
        return execution;
    }
}
