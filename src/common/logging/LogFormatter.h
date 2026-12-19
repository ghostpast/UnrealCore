/*
* Copyright (C) 2026 Unreal Core
* Условия использования указаны в файле LICENSE.md в корне проекта.
*/

#pragma once

#include "logging/LogMessage.h"

#include <chrono>
#include <cstdint>
#include <string>
#include <string_view>

namespace UnrealCore::Logging
{
    // Настройки формата строки журнала.
    struct LogFormatOptions
    {
        bool includeTimestamp = true;        // выводить дату и время
        bool includeMilliseconds = true;     // добавлять миллисекунды к времени
        bool includeLevel = true;            // выводить уровень важности
        bool includeCategory = true;         // выводить категорию
        bool includeThreadId = false;        // выводить идентификатор потока
        bool includeSourceLocation = false;  // выводить файл и строку вызова

        // Битовая маска опций для кэша отформатированных строк.
        [[nodiscard]] constexpr std::uint16_t Key() const noexcept
        {
            return static_cast<std::uint16_t>(
                (includeTimestamp ? 1u : 0u) |
                (includeMilliseconds ? 2u : 0u) |
                (includeLevel ? 4u : 0u) |
                (includeCategory ? 8u : 0u) |
                (includeThreadId ? 16u : 0u) |
                (includeSourceLocation ? 32u : 0u));
        }
    };

    // Преобразует сообщение в строку вида:
    // [2026-12-19 17:30:00.123] [INFO] [database] текст сообщения
    //
    // Класс не хранит состояния и безопасен для вызова из разных потоков.
    // Возвращаемая строка не содержит завершающего перевода строки.
    class LogFormatter
    {
    public:
        LogFormatter() = delete;

        // Собирает полную строку журнала по настройкам options без кэширования.
        [[nodiscard]] static std::string Format(const LogMessage& message,
                                                const LogFormatOptions& options = {});

        // Возвращает отформатированную строку, переиспользуя кэш в LogMessage
        // при совпадении настроек. Возвращённый string_view действителен,
        // пока живёт message и пока не запрошен формат с другими опциями.
        [[nodiscard]] static std::string_view FormatCached(const LogMessage& message,
                                                           const LogFormatOptions& options);

        // Форматирует время в локальном часовом поясе:
        // YYYY-MM-DD HH:MM:SS[.mmm].
        [[nodiscard]] static std::string FormatTimestamp(std::chrono::system_clock::time_point time,
                                                         bool includeMilliseconds = true);
    };
}
