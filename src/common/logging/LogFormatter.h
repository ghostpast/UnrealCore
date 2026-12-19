/*
* Copyright (C) 2026 Unreal Core
* Условия использования указаны в файле LICENSE.md в корне проекта.
*/

#pragma once

#include "logging/LogMessage.h"

#include <chrono>
#include <string>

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

        // Собирает полную строку журнала по настройкам options.
        [[nodiscard]] static std::string Format(const LogMessage& message,
                                                const LogFormatOptions& options = {});

        // Форматирует время в локальном часовом поясе:
        // YYYY-MM-DD HH:MM:SS[.mmm].
        [[nodiscard]] static std::string FormatTimestamp(std::chrono::system_clock::time_point time,
                                                         bool includeMilliseconds = true);
    };
}
