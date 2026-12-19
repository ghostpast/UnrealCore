/*
* Copyright (C) 2026 Unreal Core
* Условия использования указаны в файле LICENSE.md в корне проекта.
*/

#pragma once

#include "logging/LogFormatter.h"
#include "logging/LogLevel.h"

#include <cstdint>
#include <string>
#include <unordered_map>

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
        LogFormatOptions consoleFormat;

        // --- Файловый приёмник ---
        // Включение записи в файл (см. секцию [file], ключ enabled).
        // Пустой filePath также отключает запись в файл.
        bool fileEnabled = true;
        std::string filePath;
        LogLevel fileLevel = LogLevel::Debug;
        bool fileAppend = true;
        std::uintmax_t maxFileSize = 0;    // 0 — без ротации по размеру
        std::uint32_t maxBackupFiles = 0;  // 0 — резервные копии не хранятся
        LogFormatOptions fileFormat;

        // Асинхронная обработка через фоновый поток.
        // true  — сообщения складываются в очередь и пишутся воркером;
        // false — запись выполняется синхронно в вызывающем потоке.
        bool async = true;
    };
}
