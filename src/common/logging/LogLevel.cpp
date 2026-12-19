/*
* Copyright (C) 2026 Unreal Core
* Условия использования указаны в файле LICENSE.md в корне проекта.
*/

#include "logging/LogLevel.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <optional>
#include <string_view>
#include <utility>

namespace UnrealCore::Logging
{
    namespace
    {
        // Единый источник имён уровней: индекс массива совпадает со значением LogLevel.
        // Используется и для вывода имени, и для разбора строки.
        constexpr std::array<std::string_view, 6> kLevelNames{
            "TRACE", "DEBUG", "INFO", "WARN", "ERROR", "FATAL"
        };

        static_assert(
            static_cast<std::size_t>(std::to_underlying(LogLevel::Fatal)) + 1 == kLevelNames.size(),
            "kLevelNames должен соответствовать значениям LogLevel");

        static_assert(IsValidLogLevel(LogLevel::Trace), "Trace должен быть допустимым уровнем");
        static_assert(IsValidLogLevel(LogLevel::Fatal), "Fatal должен быть допустимым уровнем");
        static_assert(!IsValidLogLevel(static_cast<LogLevel>(-1)),
                      "Отрицательное значение не должно проходить проверку");
        static_assert(!IsValidLogLevel(static_cast<LogLevel>(6)),
                      "Значение выше Fatal не должно проходить проверку");

        // Приводит латинскую букву к нижнему регистру.
        constexpr char ToLowerAscii(char symbol) noexcept
        {
            return (symbol >= 'A' && symbol <= 'Z')
                ? static_cast<char>(symbol - 'A' + 'a')
                : symbol;
        }

        // Сравнение только статических ASCII-имён: предикат не выделяет память
        // и не бросает исключений, поэтому ParseLogLevel можно объявлять noexcept.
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
        if (!IsValidLogLevel(level))
            return "UNKNOWN";

        return kLevelNames[static_cast<std::size_t>(std::to_underlying(level))];
    }

    // Работает только со статической таблицей ASCII-имён, память не выделяет,
    // поэтому noexcept здесь корректен.
    std::optional<LogLevel> ParseLogLevel(std::string_view text) noexcept
    {
        // WARNING — распространённый синоним WARN; другие синонимы намеренно
        // не поддерживаются, чтобы не расширять контракт внутреннего логгера.
        if (EqualsIgnoreCase(text, "WARNING"))
            return LogLevel::Warn;

        for (std::size_t index = 0; index < kLevelNames.size(); ++index)
        {
            if (EqualsIgnoreCase(text, kLevelNames[index]))
                return static_cast<LogLevel>(index);
        }

        return std::nullopt;
    }
}
