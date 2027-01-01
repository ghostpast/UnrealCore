/*
* Copyright (C) 2026 Unreal Core
* Условия использования указаны в файле LICENSE.md в корне проекта.
*/

#include "logging/LogFormatter.h"

#include "logging/LogLevel.h"

#include <fmt/chrono.h>
#include <fmt/format.h>

#include <ctime>
#include <functional>
#include <iterator>
#include <string_view>
#include <thread>
#include <utility>

namespace UnrealCore::Logging
{
    namespace
    {
        // Потокобезопасное преобразование time_t в локальное время.
        // На Windows используется localtime_s, на POSIX — localtime_r.
        std::tm ToLocalTime(std::time_t time) noexcept
        {
            std::tm result{};
#ifdef _WIN32
            localtime_s(&result, &time);
#else
            localtime_r(&time, &result);
#endif
            return result;
        }

        // Оставляет только имя файла из пути source_location,
        // чтобы не выводить длинный абсолютный путь.
        std::string_view FileNameOnly(std::string_view path) noexcept
        {
            const auto separator = path.find_last_of("/\\");
            return separator == std::string_view::npos ? path : path.substr(separator + 1);
        }

        // Короткий идентификатор потока для вывода в строку журнала.
        std::size_t ThreadIdHash(std::thread::id id) noexcept
        {
            return std::hash<std::thread::id>{}(id);
        }
    }

    std::string LogFormatter::FormatTimestamp(std::chrono::system_clock::time_point time,
                                              bool includeMilliseconds)
    {
        const auto timeT = std::chrono::system_clock::to_time_t(time);
        const std::tm local = ToLocalTime(timeT);

        std::string result = fmt::format("{:%Y-%m-%d %H:%M:%S}", local);

        if (includeMilliseconds)
        {
            // Миллисекунды берём из остатка времени с начала эпохи.
            // Для отрицательных значений (время до 1970 года) приводим к диапазону 0..999.
            auto milliseconds = std::chrono::duration_cast<std::chrono::milliseconds>(
                time.time_since_epoch()).count() % 1000;
            if (milliseconds < 0)
                milliseconds += 1000;

            fmt::format_to(std::back_inserter(result), ".{:03}", milliseconds);
        }

        return result;
    }

    std::string LogFormatter::Format(const LogMessage& message, const LogFormatOptions& options)
    {
        std::string result;
        result.reserve(128 + message.text.size());

        // Префикс собирается по частям в зависимости от настроек формата.
        if (options.includeTimestamp && !message.plain)
        {
            fmt::format_to(std::back_inserter(result), "[{}] ",
                           FormatTimestamp(message.time, options.includeMilliseconds));
        }

        // Для «простых» сообщений (plain) дата, время, уровень и категория не выводятся.
        if (!message.plain)
        {
            if (options.includeLevel)
            {
                fmt::format_to(std::back_inserter(result), "[{}] ", ToString(message.level));
            }

            if (options.includeCategory && !message.category.empty())
            {
                fmt::format_to(std::back_inserter(result), "[{}] ", message.category);
            }
        }

        if (options.includeThreadId && !message.plain)
        {
            // Выводим системный TID потока, если он известен (Windows/Linux).
            // Для вручную созданных сообщений без TID используем хэш std::thread::id.
            if (message.nativeThreadId != 0)
                fmt::format_to(std::back_inserter(result), "[tid:{}] ", message.nativeThreadId);
            else
                fmt::format_to(std::back_inserter(result), "[tid:{:x}] ", ThreadIdHash(message.threadId));
        }

        if (options.includeSourceLocation)
        {
            const std::string_view file = FileNameOnly(message.location.file_name());
            fmt::format_to(std::back_inserter(result), "[{}:{}] ",
                           file, message.location.line());
        }

        result.append(message.text);
        return result;
    }

    std::string_view LogFormatter::FormatCached(const LogMessage& message,
                                                const LogFormatOptions& options)
    {
        const std::uint16_t key = options.Key();
        if (message.formattedText && message.formattedOptionsKey == key)
            return *message.formattedText;

        // Форматируем один раз для данного набора опций; результат сохраняется
        // в сообщении и переиспользуется следующими приёмниками.
        message.formattedText = Format(message, options);
        message.formattedOptionsKey = key;
        return *message.formattedText;
    }
}
