/*
* Copyright (C) 2026 Unreal Core
* Условия использования указаны в файле LICENSE.md в корне проекта.
*/

#include "logging/LogLevel.h"

#include <algorithm>
#include <array>
#include <ranges>
#include <utility>

namespace UnrealCore::Logging
{
    namespace
    {
        // Таблица соответствия строковых имён и значений уровней.
        constexpr std::array<std::pair<std::string_view, LogLevel>, 6> kLevelNames{{
            {"TRACE", LogLevel::Trace},
            {"DEBUG", LogLevel::Debug},
            {"INFO", LogLevel::Info},
            {"WARN", LogLevel::Warn},
            {"ERROR", LogLevel::Error},
            {"FATAL", LogLevel::Fatal}
        }};

        // Приводит латинскую букву к нижнему регистру.
        constexpr char ToLowerAscii(char symbol) noexcept
        {
            return (symbol >= 'A' && symbol <= 'Z')
                ? static_cast<char>(symbol - 'A' + 'a')
                : symbol;
        }

        // Сравнение строк без учёта регистра (только ASCII-имена уровней).
        bool EqualsIgnoreCase(std::string_view lhs, std::string_view rhs) noexcept
        {
            return std::ranges::equal(lhs, rhs, [](char left, char right)
            {
                return ToLowerAscii(left) == ToLowerAscii(right);
            });
        }
    }

    std::string_view ToString(LogLevel level) noexcept
    {
        switch (level)
        {
        case LogLevel::Trace: return "TRACE";
        case LogLevel::Debug: return "DEBUG";
        case LogLevel::Info:  return "INFO";
        case LogLevel::Warn:  return "WARN";
        case LogLevel::Error: return "ERROR";
        case LogLevel::Fatal: return "FATAL";
        }

        std::unreachable();
    }

    std::optional<LogLevel> ParseLogLevel(std::string_view text) noexcept
    {
        // WARNING — распространённый синоним WARN.
        if (EqualsIgnoreCase(text, "WARNING"))
            return LogLevel::Warn;

        const auto it = std::ranges::find_if(kLevelNames, [text](const auto& entry)
        {
            return EqualsIgnoreCase(text, entry.first);
        });

        if (it == kLevelNames.end())
            return std::nullopt;

        return it->second;
    }
}
