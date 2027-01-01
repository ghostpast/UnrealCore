/*
* Copyright (C) 2026 Unreal Core
* Условия использования указаны в файле LICENSE.md в корне проекта.
*/

#pragma once

#include "logging/ILogAppender.h"
#include "logging/LogCategory.h"
#include "logging/LogFormatter.h"
#include "logging/LogLevel.h"
#include "logging/LogMessage.h"

#include <fmt/format.h>

#include <chrono>
#include <cstdint>
#include <memory>
#include <source_location>
#include <string>
#include <string_view>
#include <thread>
#include <unordered_map>
#include <utility>

namespace UnrealCore::Logging
{
    // Конфигурация системы логирования целиком.
    struct LogConfig
    {
        // Общий минимальный уровень. Сообщения ниже него отбрасываются.
        LogLevel level = LogLevel::Info;

        // Переопределение уровня для отдельных категорий (например, "sql").
        // Для категорий без переопределения действует общий level.
        std::unordered_map<std::string, LogLevel> categoryLevels;

        // --- Консольный приёмник ---
        bool consoleEnabled = true;
        LogLevel consoleLevel = LogLevel::Info;
        bool consoleColors = true;
        bool consoleUseStderrForErrors = true;
        // В консоли категория («[auth]», «[world]», «[extractor]») по умолчанию не выводится.
        LogFormatOptions consoleFormat{.includeCategory = false};

        // --- Файловый приёмник ---
        // Включение записи в файл (см. секцию [file], ключ enabled).
        // Пустой filePath также отключает запись в файл.
        bool fileEnabled = true;
        std::string filePath;
        LogLevel fileLevel = LogLevel::Debug;
        std::uintmax_t maxFileSize = 0;    // 0 — без ротации по размеру
        std::uint32_t maxBackupFiles = 5;  // 0 — резервные копии не хранятся
        LogFormatOptions fileFormat;

        // Асинхронная обработка через фоновый поток.
        // true  — сообщения складываются в очередь и пишутся воркером;
        // false — запись выполняется синхронно в вызывающем потоке.
        bool async = true;
    };

    // Возвращает системный идентификатор текущего потока (TID ОС):
    // Windows — GetCurrentThreadId, Linux — gettid.
    [[nodiscard]] std::uint64_t CurrentThreadId() noexcept;

    // Глобальная точка входа в систему логирования (статический фасад).
    // Всё состояние хранится в едином LogState; методы фасада потокобезопасны.
    //
    // Пример:
    //   Log::Init({ .level = LogLevel::Debug, .filePath = "logs/server.log" });
    //   UC_LOG_INFO(LogCategory::Server, "Сервер запущен на порту {}", port);
    class Log
    {
    public:
        Log() = delete;

        // Настраивает логирование. Повторный вызов останавливает предыдущую
        // конфигурацию и запускает подсистему заново.
        // Возвращает false, если не удалось открыть файл журнала
        // (консольный приёмник при этом продолжает работать).
        static bool Init(const LogConfig& config = {});

        // Останавливает фоновый поток, дописывает оставшиеся сообщения
        // и очищает приёмники. Повторный вызов безопасен.
        static void Shutdown();

        // В асинхронном режиме дожидается обработки всех сообщений, уже
        // поставленных в очередь, и сбрасывает буферы приёмников.
        // В синхронном режиме просто сбрасывает буферы приёмников.
        static void Flush();

        // Добавляет дополнительный приёмник (например, внешний обработчик).
        // Приёмник получает все сообщения наравне с настроенными в Init.
        static void AddAppender(std::unique_ptr<ILogAppender> appender);

        // Устанавливает/возвращает общий минимальный уровень.
        static void SetLevel(LogLevel level);
        [[nodiscard]] static LogLevel GetLevel();

        // Устанавливает уровень для конкретной категории.
        // Он имеет приоритет над общим уровнем.
        static void SetCategoryLevel(std::string_view category, LogLevel level);

        // Удаляет переопределение уровня категории — снова действует общий уровень.
        static void RemoveCategoryLevel(std::string_view category);

        // Проверяет, будет ли сообщение данного уровня и категории обработано.
        // Позволяет не выполнять дорогое форматирование, если уровень отфильтрован.
        [[nodiscard]] static bool IsEnabled(LogLevel level, std::string_view category = {});

        // Форматирование с проверкой строки формата на этапе компиляции.
        // Перед форматированием проверяется порог уровня.
        template <typename... Args>
        static void Write(LogLevel level,
                          std::string_view category,
                          std::source_location location,
                          fmt::format_string<Args...> format,
                          Args&&... args)
        {
            if (!IsEnabled(level, category))
                return;

            LogMessage message;
            message.level = level;
            message.category = std::string(category);
            message.time = std::chrono::system_clock::now();
            message.threadId = std::this_thread::get_id();
            message.nativeThreadId = CurrentThreadId();
            message.location = location;
            message.text = fmt::format(format, std::forward<Args>(args)...);
            WriteMessage(std::move(message));
        }

        // Записывает информационное сообщение без «[УРОВЕНЬ] [категория] [tid:...]»
        // в префиксе (для стартового баннера и подобных строк). Время и источник —
        // по настройкам приёмника. Такие сообщения выводятся всегда, независимо
        // от общего уровня и порогов приёмников: баннер с ревизией нужен и при
        // диагностическом уровне Warn/Error.
        template <typename... Args>
        static void WritePlain(std::string_view category,
                               std::source_location location,
                               fmt::format_string<Args...> format,
                               Args&&... args)
        {
            LogMessage message;
            message.level = LogLevel::Info;
            message.category = std::string(category);
            message.time = std::chrono::system_clock::now();
            message.threadId = std::this_thread::get_id();
            message.nativeThreadId = CurrentThreadId();
            message.location = location;
            message.plain = true;
            message.text = fmt::format(format, std::forward<Args>(args)...);
            WriteMessage(std::move(message));
        }

        // Форматирование строкой, известной только во время выполнения
        // (без проверки на этапе компиляции).
        static void WriteRuntime(LogLevel level,
                                 std::string_view category,
                                 std::source_location location,
                                 fmt::string_view format,
                                 fmt::format_args args);

    private:
        // Передаёт готовое сообщение в единое состояние логгера.
        static void WriteMessage(LogMessage message);
    };
}

// Макросы логирования.
// Первый аргумент — категория, далее строка формата fmt и аргументы.
// source_location автоматически фиксирует файл и строку места вызова.
#define UC_LOG(level, category, ...) \
    ::UnrealCore::Logging::Log::Write((level), (category), ::std::source_location::current(), __VA_ARGS__)

#define UC_LOG_TRACE(category, ...) \
    UC_LOG(::UnrealCore::Logging::LogLevel::Trace, (category), __VA_ARGS__)

#define UC_LOG_DEBUG(category, ...) \
    UC_LOG(::UnrealCore::Logging::LogLevel::Debug, (category), __VA_ARGS__)

#define UC_LOG_INFO(category, ...) \
    UC_LOG(::UnrealCore::Logging::LogLevel::Info, (category), __VA_ARGS__)

#define UC_LOG_WARN(category, ...) \
    UC_LOG(::UnrealCore::Logging::LogLevel::Warn, (category), __VA_ARGS__)

#define UC_LOG_ERROR(category, ...) \
    UC_LOG(::UnrealCore::Logging::LogLevel::Error, (category), __VA_ARGS__)

#define UC_LOG_FATAL(category, ...) \
    UC_LOG(::UnrealCore::Logging::LogLevel::Fatal, (category), __VA_ARGS__)

// Информационная строка без даты, времени и «[INFO] [категория]» в префиксе.
#define UC_LOG_PLAIN(category, ...) \
    ::UnrealCore::Logging::Log::WritePlain((category), ::std::source_location::current(), __VA_ARGS__)
