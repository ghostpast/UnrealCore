/*
* Copyright (C) 2026 Unreal Core
* Условия использования указаны в файле LICENSE.md в корне проекта.
*/

#include "config/config.h"

#include "logging/LogLevel.h"

#include <array>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <fstream>
#include <sstream>
#include <system_error>

#if defined(_WIN32)
#include <windows.h>
#elif defined(__linux__)
#include <unistd.h>
#endif

namespace UnrealCore::Config
{
    namespace
    {
        // Приводит строку к нижнему регистру ASCII (имена ключей и секций
        // в конфигурации — латиница).
        std::string ToLower(std::string_view text)
        {
            std::string result(text);
            for (char& symbol : result)
            {
                if (symbol >= 'A' && symbol <= 'Z')
                    symbol = static_cast<char>(symbol - 'A' + 'a');
            }
            return result;
        }

        // FNV-1a (64 бита): позволяет сопоставлять строковые ключи через switch/case.
        // Константен, поэтому хеши литералов вычисляются на этапе компиляции.
        constexpr std::uint64_t KeywordHash(std::string_view text) noexcept
        {
            std::uint64_t hash = 14695981039346656037ull;
            for (const char symbol : text)
            {
                hash ^= static_cast<unsigned char>(symbol);
                hash *= 1099511628211ull;
            }
            return hash;
        }

        // Проверка уникальности хэшей всех ключевых слов, используемых в switch.
        // Коллизия FNV-1a должна останавливать сборку, а не уводить в чужую ветку.
        template <std::size_t N>
        constexpr bool HasUniqueKeywordHashes(const std::array<std::uint64_t, N>& hashes) noexcept
        {
            for (std::size_t first = 0; first < N; ++first)
            {
                for (std::size_t second = first + 1; second < N; ++second)
                {
                    if (hashes[first] == hashes[second])
                        return false;
                }
            }
            return true;
        }

        inline constexpr std::array kKeywordHashes{
            KeywordHash("0"),
            KeywordHash("1"),
            KeywordHash("append"),
            KeywordHash("async"),
            KeywordHash("auto_reconnect"),
            KeywordHash("ca_file"),
            KeywordHash("ca_path"),
            KeywordHash("categories"),
            KeywordHash("category"),
            KeywordHash("cert_file"),
            KeywordHash("cipher"),
            KeywordHash("colors"),
            KeywordHash("connect_attempts"),
            KeywordHash("connect_retry_delay_seconds"),
            KeywordHash("connect_timeout_seconds"),
            KeywordHash("console"),
            KeywordHash("crl_file"),
            KeywordHash("database"),
            KeywordHash("database.ssl"),
            KeywordHash("dev"),
            KeywordHash("directory"),
            KeywordHash("disable"),
            KeywordHash("enabled"),
            KeywordHash("extractor"),
            KeywordHash("false"),
            KeywordHash("file"),
            KeywordHash("forever_destination"),
            KeywordHash("forever_source"),
            KeywordHash("general"),
            KeywordHash("host"),
            KeywordHash("key_file"),
            KeywordHash("keys_url"),
            KeywordHash("level"),
            KeywordHash("listfile_url"),
            KeywordHash("mariadb"),
            KeywordHash("max_backups"),
            KeywordHash("max_size_mb"),
            KeywordHash("milliseconds"),
            KeywordHash("mode"),
            KeywordHash("mssql"),
            KeywordHash("name"),
            KeywordHash("no"),
            KeywordHash("off"),
            KeywordHash("on"),
            KeywordHash("password"),
            KeywordHash("pool_size"),
            KeywordHash("port"),
            KeywordHash("postgresql"),
            KeywordHash("prefer"),
            KeywordHash("prod"),
            KeywordHash("require"),
            KeywordHash("retail_destination"),
            KeywordHash("retail_source"),
            KeywordHash("server"),
            KeywordHash("show_level"),
            KeywordHash("source_location"),
            KeywordHash("stderr_for_errors"),
            KeywordHash("thread_id"),
            KeywordHash("timestamp"),
            KeywordHash("true"),
            KeywordHash("type"),
            KeywordHash("user"),
            KeywordHash("verify-ca"),
            KeywordHash("verify-full"),
            KeywordHash("verify_ca"),
            KeywordHash("verify_full"),
            KeywordHash("yes"),
        };

        static_assert(HasUniqueKeywordHashes(kKeywordHashes),
                      "Коллизия хэшей FNV-1a среди ключевых слов конфигурации");

        // Убирает пробельные символы с обоих концов строки.
        std::string_view Trim(std::string_view text) noexcept
        {
            const auto isSpace = [](char symbol)
            {
                return symbol == ' ' || symbol == '\t' || symbol == '\r' || symbol == '\n';
            };

            while (!text.empty() && isSpace(text.front()))
                text.remove_prefix(1);
            while (!text.empty() && isSpace(text.back()))
                text.remove_suffix(1);
            return text;
        }

        // Убирает окружающие двойные или одинарные кавычки (для путей с пробелами).
        std::string_view Unquote(std::string_view text) noexcept
        {
            if (text.size() >= 2 &&
                ((text.front() == '"' && text.back() == '"') ||
                 (text.front() == '\'' && text.back() == '\'')))
            {
                text.remove_prefix(1);
                text.remove_suffix(1);
            }
            return text;
        }

        // Отсекает хвостовой комментарий («# ...» или «; ...») после значения.
        // Знак комментария учитывается только вне кавычек и отделённый пробелом
        // или табуляцией — чтобы не испортить путь вроде D:/logs#1.
        std::string_view StripInlineComment(std::string_view text) noexcept
        {
            std::size_t index = 0;
            if (!text.empty() && (text.front() == '"' || text.front() == '\''))
            {
                const char quote = text.front();
                const std::size_t closing = text.find(quote, 1);
                if (closing == std::string_view::npos)
                    return text; // незакрытая кавычка — оставляем значение как есть
                index = closing + 1;
            }

            for (; index < text.size(); ++index)
            {
                const char symbol = text[index];
                if (symbol != '#' && symbol != ';')
                    continue;
                if (index > 0 && text[index - 1] != ' ' && text[index - 1] != '\t')
                    continue;
                return text.substr(0, index);
            }
            return text;
        }

        bool ParseBool(std::string_view text, bool& result) noexcept
        {
            const std::string lower = ToLower(text);
            switch (KeywordHash(lower))
            {
            case KeywordHash("true"):
            case KeywordHash("1"):
            case KeywordHash("yes"):
            case KeywordHash("on"):
                result = true;
                return true;
            case KeywordHash("false"):
            case KeywordHash("0"):
            case KeywordHash("no"):
            case KeywordHash("off"):
                result = false;
                return true;
            default:
                return false;
            }
        }

        template <typename T>
        bool ParseUnsigned(std::string_view text, T& result) noexcept
        {
            const std::string_view trimmed = Trim(text);
            if (trimmed.empty())
                return false;

            T value{};
            const char* begin = trimmed.data();
            const char* end = begin + trimmed.size();
            const auto conversion = std::from_chars(begin, end, value);
            if (conversion.ec != std::errc{} || conversion.ptr != end)
                return false;

            result = value;
            return true;
        }

        bool ParseLevel(std::string_view text, Logging::LogLevel& result) noexcept
        {
            const auto parsed = Logging::ParseLogLevel(Trim(text));
            if (!parsed)
                return false;

            result = *parsed;
            return true;
        }

        bool ParseDatabaseType(std::string_view text, Database::DatabaseType& result) noexcept
        {
            const std::string lower = ToLower(Trim(text));
            switch (KeywordHash(lower))
            {
            case KeywordHash("mariadb"):
                result = Database::DatabaseType::MariaDB;
                return true;
            case KeywordHash("postgresql"):
                result = Database::DatabaseType::PostgreSQL;
                return true;
            case KeywordHash("mssql"):
                result = Database::DatabaseType::MSSQL;
                return true;
            default:
                return false;
            }
        }

        bool ParseSslMode(std::string_view text, Database::SslMode& result) noexcept
        {
            const std::string lower = ToLower(Trim(text));
            switch (KeywordHash(lower))
            {
            case KeywordHash("disable"):
                result = Database::SslMode::Disable;
                return true;
            case KeywordHash("prefer"):
                result = Database::SslMode::Prefer;
                return true;
            case KeywordHash("require"):
                result = Database::SslMode::Require;
                return true;
            case KeywordHash("verify_ca"):
            case KeywordHash("verify-ca"):
                result = Database::SslMode::VerifyCA;
                return true;
            case KeywordHash("verify_full"):
            case KeywordHash("verify-full"):
                result = Database::SslMode::VerifyFull;
                return true;
            default:
                return false;
            }
        }

        bool ParseServerMode(std::string_view text, ServerMode& result) noexcept
        {
            const std::string lower = ToLower(Trim(text));
            switch (KeywordHash(lower))
            {
            case KeywordHash("dev"):
                result = ServerMode::Dev;
                return true;
            case KeywordHash("prod"):
                result = ServerMode::Prod;
                return true;
            default:
                return false;
            }
        }

        // Аккумулятор разобранных строковых значений секции [file],
        // из которых после разбора собирается итоговый путь к журналу.
        struct FileSection
        {
            bool enabled = true;
            std::string directory;
            std::string name;
        };
    }

    namespace
    {
        // Полный путь к исполняемому файлу текущего процесса.
        std::filesystem::path ExecutablePath()
        {
#if defined(_WIN32)
            std::wstring buffer(MAX_PATH, L'\0');
            for (;;)
            {
                const DWORD length = ::GetModuleFileNameW(nullptr, buffer.data(),
                                                          static_cast<DWORD>(buffer.size()));
                if (length == 0)
                    return {};
                if (length < buffer.size())
                {
                    buffer.resize(length);
                    break;
                }
                buffer.resize(buffer.size() * 2);
            }
            return std::filesystem::path(buffer);
#elif defined(__linux__)
            std::error_code ec;
            const std::filesystem::path exe = std::filesystem::read_symlink("/proc/self/exe", ec);
            if (ec)
                return {};
            return exe;
#else
            return {};
#endif
        }
    }

    std::filesystem::path ExecutableDirectory()
    {
        const std::filesystem::path executable = ExecutablePath();
        return executable.empty() ? std::filesystem::path{} : executable.parent_path();
    }

    ConfigLoadResult ParseConfig(std::string_view text,
                                       const std::filesystem::path& baseDirectory,
                                       std::string_view defaultLogFileName)
    {
        ConfigLoadResult result;
        result.config = Logging::LogConfig{};
        result.config.fileEnabled = true;

        FileSection file;
        std::string section; // текущая секция в нижнем регистре
        bool databaseSectionSeen = false;
        bool databaseTypeSpecified = false;

        const auto warn = [&result](int lineNumber, const std::string& message)
        {
            result.warnings.push_back("конфигурация, строка " + std::to_string(lineNumber) +
                                      ": " + message);
        };

        std::size_t lineNumber = 0;
        std::size_t position = 0;
        while (position <= text.size())
        {
            const std::size_t end = text.find('\n', position);
            const std::string_view rawLine = (end == std::string_view::npos)
                ? text.substr(position)
                : text.substr(position, end - position);
            position = (end == std::string_view::npos) ? text.size() + 1 : end + 1;
            ++lineNumber;

            const std::string_view line = Trim(rawLine);
            if (line.empty() || line.front() == '#' || line.front() == ';')
                continue;

            // Секция: [имя].
            if (line.front() == '[' && line.back() == ']')
            {
                section = ToLower(Trim(line.substr(1, line.size() - 2)));
                continue;
            }

            const std::size_t separator = line.find('=');
            if (separator == std::string_view::npos)
            {
                warn(static_cast<int>(lineNumber), "ожидается «ключ = значение»");
                continue;
            }

            const std::string key = ToLower(Trim(line.substr(0, separator)));
            const std::string_view value =
                Unquote(Trim(StripInlineComment(Trim(line.substr(separator + 1)))));

            auto applyBool = [&](bool& target)
            {
                if (ParseBool(value, target))
                    return true;
                warn(static_cast<int>(lineNumber),
                     "некорректное логическое значение для ключа '" + key + "': '" +
                         std::string(value) + "' (ожидается true/false)");
                return false;
            };

            auto applyLevel = [&](Logging::LogLevel& target)
            {
                if (ParseLevel(value, target))
                    return true;
                warn(static_cast<int>(lineNumber),
                     "некорректный уровень для ключа '" + key + "': '" +
                         std::string(value) + "' (ожидается trace/debug/info/warn/error/fatal)");
                return false;
            };

            switch (KeywordHash(section))
            {
            // Секция [categories]: ключ — имя категории, значение — её уровень.
            case KeywordHash("categories"):
            {
                Logging::LogLevel level = Logging::LogLevel::Info;
                if (applyLevel(level))
                    result.config.categoryLevels.emplace(std::string(Trim(line.substr(0, separator))), level);
                break;
            }

            // Секция [server]: режим работы сервера.
            case KeywordHash("server"):
            {
                switch (KeywordHash(key))
                {
                case KeywordHash("mode"):
                {
                    ServerMode serverMode{};
                    if (ParseServerMode(value, serverMode))
                        result.mode = serverMode;
                    else
                        warn(static_cast<int>(lineNumber),
                             "некорректное значение для ключа '" + key + "': '" + std::string(value) +
                                 "' (ожидается dev/prod)");
                    break;
                }
                default:
                    warn(static_cast<int>(lineNumber), "неизвестный ключ в секции [server]: '" + key + "'");
                    break;
                }
                break;
            }

            // Секция [extractor]: папки распаковки CASC.
            case KeywordHash("extractor"):
            {
                // Файл конфигурации в UTF-8: путь создаётся из u8string, чтобы
                // не-ASCII символы не искажались кодовой страницей Windows.
                const std::u8string path(value.begin(), value.end());
                switch (KeywordHash(key))
                {
                case KeywordHash("forever_source"):
                    result.extractor.forever.source = std::filesystem::path(path);
                    break;
                case KeywordHash("forever_destination"):
                    result.extractor.forever.destination = std::filesystem::path(path);
                    break;
                case KeywordHash("retail_source"):
                    result.extractor.retail.source = std::filesystem::path(path);
                    break;
                case KeywordHash("retail_destination"):
                    result.extractor.retail.destination = std::filesystem::path(path);
                    break;
                case KeywordHash("keys_url"):
                    result.extractor.keysUrl = std::string(value);
                    break;
                case KeywordHash("listfile_url"):
                    result.extractor.listfileUrl = std::string(value);
                    break;
                default:
                    warn(static_cast<int>(lineNumber), "неизвестный ключ в секции [extractor]: '" + key + "'");
                    break;
                }
                break;
            }

            // Секции [database] и [database.ssl]: параметры подключения к СУБД.
            case KeywordHash("database"):
            {
                databaseSectionSeen = true;

                switch (KeywordHash(key))
                {
                case KeywordHash("type"):
                {
                    if (value.empty())
                    {
                        result.database.type.reset();
                        databaseTypeSpecified = false;
                    }
                    else
                    {
                        Database::DatabaseType type{};
                        if (ParseDatabaseType(value, type))
                        {
                            result.database.type = type;
                            databaseTypeSpecified = true;
                        }
                        else
                        {
                            warn(static_cast<int>(lineNumber),
                                 "некорректный тип СУБД для ключа 'type': '" + std::string(value) +
                                     "' (ожидается mariadb/postgresql/mssql)");
                        }
                    }
                    break;
                }
                case KeywordHash("host"):
                    result.database.host = std::string(value);
                    break;
                case KeywordHash("port"):
                {
                    std::uint16_t port = 0;
                    if (ParseUnsigned(value, port))
                        result.database.port = port;
                    else
                        warn(static_cast<int>(lineNumber),
                             "некорректный порт для ключа 'port': '" + std::string(value) +
                                 "' (ожидается число 0..65535, 0 — стандартный порт)");
                    break;
                }
                case KeywordHash("user"):
                    result.database.user = std::string(value);
                    break;
                case KeywordHash("password"):
                    result.database.password = std::string(value);
                    break;
                case KeywordHash("database"):
                    result.database.database = std::string(value);
                    break;
                case KeywordHash("connect_attempts"):
                {
                    std::uint32_t attempts = 0;
                    if (ParseUnsigned(value, attempts) && attempts > 0)
                        result.database.connectAttempts = attempts;
                    else
                        warn(static_cast<int>(lineNumber),
                             "некорректное число для ключа 'connect_attempts': '" + std::string(value) +
                                 "' (ожидается 1 и выше)");
                    break;
                }
                case KeywordHash("connect_retry_delay_seconds"):
                {
                    if (!ParseUnsigned(value, result.database.connectRetryDelaySeconds))
                        warn(static_cast<int>(lineNumber),
                             "некорректное число для ключа 'connect_retry_delay_seconds': '" +
                                 std::string(value) + "'");
                    break;
                }
                case KeywordHash("auto_reconnect"):
                {
                    if (!ParseBool(value, result.database.autoReconnect))
                        warn(static_cast<int>(lineNumber),
                             "некорректное логическое значение для ключа 'auto_reconnect': '" +
                                 std::string(value) + "' (ожидается true/false)");
                    break;
                }
                case KeywordHash("pool_size"):
                {
                    if (!ParseUnsigned(value, result.database.poolSize))
                        warn(static_cast<int>(lineNumber),
                             "некорректное число для ключа 'pool_size': '" + std::string(value) + "'");
                    break;
                }
                case KeywordHash("connect_timeout_seconds"):
                {
                    if (!ParseUnsigned(value, result.database.connectTimeoutSeconds))
                        warn(static_cast<int>(lineNumber),
                             "некорректное число для ключа 'connect_timeout_seconds': '" +
                                 std::string(value) + "'");
                    break;
                }
                default:
                    warn(static_cast<int>(lineNumber), "неизвестный ключ в секции [database]: '" + key + "'");
                    break;
                }
                break;
            }

            case KeywordHash("database.ssl"):
            {
                databaseSectionSeen = true;

                switch (KeywordHash(key))
                {
                case KeywordHash("mode"):
                {
                    Database::SslMode mode{};
                    if (ParseSslMode(value, mode))
                        result.database.ssl.mode = mode;
                    else
                        warn(static_cast<int>(lineNumber),
                             "некорректный режим TLS для ключа 'mode': '" + std::string(value) +
                                 "' (ожидается disable/prefer/require/verify_ca/verify_full)");
                    break;
                }
                case KeywordHash("ca_file"):
                    result.database.ssl.caFile = std::string(value);
                    break;
                case KeywordHash("ca_path"):
                    result.database.ssl.caPath = std::string(value);
                    break;
                case KeywordHash("cert_file"):
                    result.database.ssl.certFile = std::string(value);
                    break;
                case KeywordHash("key_file"):
                    result.database.ssl.keyFile = std::string(value);
                    break;
                case KeywordHash("cipher"):
                    result.database.ssl.cipher = std::string(value);
                    break;
                case KeywordHash("crl_file"):
                    result.database.ssl.crlFile = std::string(value);
                    break;
                default:
                    warn(static_cast<int>(lineNumber), "неизвестный ключ в секции [database.ssl]: '" + key + "'");
                    break;
                }
                break;
            }

            case KeywordHash("general"):
            {
                switch (KeywordHash(key))
                {
                case KeywordHash("level"):
                    applyLevel(result.config.level);
                    break;
                case KeywordHash("async"):
                    applyBool(result.config.async);
                    break;
                default:
                    warn(static_cast<int>(lineNumber), "неизвестный ключ в секции [general]: '" + key + "'");
                    break;
                }
                break;
            }
            case KeywordHash("console"):
            {
                switch (KeywordHash(key))
                {
                case KeywordHash("enabled"):
                    applyBool(result.config.consoleEnabled);
                    break;
                case KeywordHash("level"):
                    applyLevel(result.config.consoleLevel);
                    break;
                case KeywordHash("colors"):
                    applyBool(result.config.consoleColors);
                    break;
                case KeywordHash("stderr_for_errors"):
                    applyBool(result.config.consoleUseStderrForErrors);
                    break;
                case KeywordHash("timestamp"):
                    applyBool(result.config.consoleFormat.includeTimestamp);
                    break;
                case KeywordHash("milliseconds"):
                    applyBool(result.config.consoleFormat.includeMilliseconds);
                    break;
                case KeywordHash("show_level"):
                    applyBool(result.config.consoleFormat.includeLevel);
                    break;
                case KeywordHash("category"):
                    applyBool(result.config.consoleFormat.includeCategory);
                    break;
                case KeywordHash("thread_id"):
                    applyBool(result.config.consoleFormat.includeThreadId);
                    break;
                case KeywordHash("source_location"):
                    applyBool(result.config.consoleFormat.includeSourceLocation);
                    break;
                default:
                    warn(static_cast<int>(lineNumber), "неизвестный ключ в секции [console]: '" + key + "'");
                    break;
                }
                break;
            }
            case KeywordHash("file"):
            {
                switch (KeywordHash(key))
                {
                case KeywordHash("enabled"):
                    applyBool(file.enabled);
                    break;
                case KeywordHash("directory"):
                    file.directory = std::string(value);
                    break;
                case KeywordHash("name"):
                    file.name = std::string(value);
                    break;
                case KeywordHash("level"):
                    applyLevel(result.config.fileLevel);
                    break;
                case KeywordHash("append"):
                    // Устаревший ключ из прежних конфигураций: игнорируется,
                    // при каждом запуске начинается новый файл.
                    break;
                case KeywordHash("max_size_mb"):
                {
                    std::uintmax_t megabytes = 0;
                    if (ParseUnsigned(value, megabytes))
                        result.config.maxFileSize = megabytes * 1024u * 1024u;
                    else
                        warn(static_cast<int>(lineNumber),
                             "некорректное число для ключа 'max_size_mb': '" + std::string(value) + "'");
                    break;
                }
                case KeywordHash("max_backups"):
                {
                    if (!ParseUnsigned(value, result.config.maxBackupFiles))
                        warn(static_cast<int>(lineNumber),
                             "некорректное число для ключа 'max_backups': '" + std::string(value) + "'");
                    break;
                }
                case KeywordHash("timestamp"):
                    applyBool(result.config.fileFormat.includeTimestamp);
                    break;
                case KeywordHash("milliseconds"):
                    applyBool(result.config.fileFormat.includeMilliseconds);
                    break;
                case KeywordHash("show_level"):
                    applyBool(result.config.fileFormat.includeLevel);
                    break;
                case KeywordHash("category"):
                    applyBool(result.config.fileFormat.includeCategory);
                    break;
                case KeywordHash("thread_id"):
                    applyBool(result.config.fileFormat.includeThreadId);
                    break;
                case KeywordHash("source_location"):
                    applyBool(result.config.fileFormat.includeSourceLocation);
                    break;
                default:
                    warn(static_cast<int>(lineNumber), "неизвестный ключ в секции [file]: '" + key + "'");
                    break;
                }
                break;
            }
            default:
                warn(static_cast<int>(lineNumber),
                     "ключ вне известной секции ([" + section + "]): '" + key + "'");
                break;
            }
        }

        if (databaseSectionSeen && !databaseTypeSpecified)
        {
            result.warnings.push_back(
                "конфигурация СУБД: тип СУБД не выбран (type = mariadb | postgresql | mssql)");
        }

        if (databaseTypeSpecified)
        {
            if (result.database.type == Database::DatabaseType::MSSQL
                && result.database.ssl.mode != Database::SslMode::Prefer)
            {
                result.warnings.push_back(
                    "конфигурация СУБД: для MSSQL допустим только режим TLS 'prefer' "
                    "(шифрование задаётся в freetds.conf)");
            }
        }

        // Относительные пути [extractor] отсчитываются так же, как file.directory.
        for (std::filesystem::path* path :
             {&result.extractor.forever.source, &result.extractor.forever.destination,
              &result.extractor.retail.source, &result.extractor.retail.destination})
        {
            if (!path->empty() && path->is_relative())
            {
                const std::filesystem::path base =
                    baseDirectory.empty() ? ExecutableDirectory() : baseDirectory;
                if (!base.empty())
                    *path = base / *path;
            }
        }

        // Собираем итоговый путь к файлу журнала.
        result.config.fileEnabled = file.enabled;
        if (file.enabled)
        {
            std::filesystem::path directory;
            if (file.directory.empty())
                    directory = "logs";
            else
                    directory = std::filesystem::path(file.directory);

            if (directory.is_relative())
            {
                std::filesystem::path base = baseDirectory;
                if (base.empty())
                    base = ExecutableDirectory();
                if (!base.empty())
                    directory = base / directory;
            }

            std::string name = file.name;
            if (name.empty())
                name = std::string(defaultLogFileName);
            if (name.empty())
                name = "unrealcore.log";

            result.logFilePath = directory / name;
            result.config.filePath = result.logFilePath.string();
        }
        else
        {
            result.config.filePath.clear();
            result.logFilePath.clear();
        }

        // Если приёмник console выключен, файл тоже выключен и консоль выключена —
        // сообщения всё равно должны куда-то попасть; не навязываем, оставляем как есть.

        return result;
    }

    ConfigLoadResult LoadConfig(const std::filesystem::path& path,
                                      std::string_view defaultLogFileName,
                                      const std::filesystem::path& relativeLogBase)
    {
        const std::filesystem::path executablePath = ExecutablePath();
        const std::string executableStem = executablePath.stem().string();

        // Имя файла конфигурации совпадает с именем бинарника: authserver.conf,
        // worldserver.conf и т.д. Если имя определить не удалось — server.conf.
        const std::string configFileName = executableStem.empty()
            ? std::string{"server.conf"}
            : executableStem + ".conf";

        // Имя файла журнала по умолчанию, если ключ file.name пуст.
        const std::string resolvedLogFileName = defaultLogFileName.empty()
            ? (executableStem.empty() ? std::string{"unrealcore.log"} : executableStem + ".log")
            : std::string(defaultLogFileName);

        std::filesystem::path resolved;
        std::vector<std::filesystem::path> candidates;

        if (!path.empty())
        {
            candidates.push_back(path);
        }
        else
        {
            const std::filesystem::path exeDir = ExecutableDirectory();
            if (!exeDir.empty())
                candidates.push_back(exeDir / configFileName);

            std::error_code ec;
            const std::filesystem::path cwd = std::filesystem::current_path(ec);
            if (!ec)
            {
                candidates.push_back(cwd / configFileName);
                candidates.push_back(cwd.parent_path() / configFileName);
            }
        }

        for (const auto& candidate : candidates)
        {
            std::error_code ec;
            if (std::filesystem::is_regular_file(candidate, ec))
            {
                resolved = candidate;
                break;
            }
        }

        if (resolved.empty())
        {
            ConfigLoadResult result;
            result.config = Logging::LogConfig{};
            result.config.fileEnabled = true;
            result.configPath = path; // если путь задан явно — он и не найден
            result.warnings.push_back(path.empty()
                ? "файл конфигурации " + configFileName + " не найден, используются значения по умолчанию"
                : "файл конфигурации не найден: " + path.string());
            return result;
        }

        std::ifstream stream(resolved, std::ios::binary);
        if (!stream.is_open())
        {
            ConfigLoadResult result;
            result.config = Logging::LogConfig{};
            result.config.fileEnabled = true;
            result.configPath = resolved;
            result.warnings.push_back("не удалось открыть файл конфигурации: " + resolved.string());
            return result;
        }

        std::ostringstream content;
        content << stream.rdbuf();

        const std::filesystem::path base = relativeLogBase.empty()
            ? resolved.parent_path()
            : relativeLogBase;

        ConfigLoadResult result = ParseConfig(content.str(), base, resolvedLogFileName);
        result.configPath = resolved;
        result.loaded = true;
        return result;
    }
}
