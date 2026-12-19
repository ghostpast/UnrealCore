/*
* Copyright (C) 2026 Unreal Core
* Условия использования указаны в файле LICENSE.md в корне проекта.
*/

#pragma once

#include <cstdint>
#include <optional>
#include <string_view>
#include <utility>

namespace UnrealCore::Logging
{
    // Уровни важности сообщений.
    // Значения упорядочены от самого подробного к критическому — сравнение
    // уровней (>=) используется для фильтрации по порогу.
    enum class LogLevel : std::uint8_t
    {
        Trace = 0, // подробная трассировка
        Debug,     // отладочная информация
        Info,      // обычные информационные сообщения
        Warn,      // предупреждения
        Error,     // ошибки
        Fatal      // критические ошибки
    };

    // Строковое имя уровня для вывода в журнал.
    [[nodiscard]] std::string_view ToString(LogLevel level) noexcept;

    // Разбор имени уровня без учёта регистра (trace/debug/info/warn/error/fatal).
    // Дополнительно принимается синоним warning для Warn.
    // Функция работает только со статической таблицей ASCII-имён и не бросает исключений.
    [[nodiscard]] std::optional<LogLevel> ParseLogLevel(std::string_view text) noexcept;

    // Проверяет, что значение относится к известным уровням
    // (защита от некорректного приведения целого числа к LogLevel).
    // Определена в заголовке, чтобы оставаться constexpr; используется в ToString.
    [[nodiscard]] constexpr bool IsValidLogLevel(LogLevel level) noexcept
    {
        const auto value = std::to_underlying(level);
        return value >= std::to_underlying(LogLevel::Trace)
            && value <= std::to_underlying(LogLevel::Fatal);
    }
}
