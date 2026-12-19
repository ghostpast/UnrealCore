/*
* Copyright (C) 2026 Unreal Core
* Условия использования указаны в файле LICENSE.md в корне проекта.
*/

#pragma once

#include "logging/ILogAppender.h"
#include "logging/LogFormatter.h"
#include "logging/LogLevel.h"

#include <cstdio>
#include <mutex>

namespace UnrealCore::Logging
{
    // Настройки консольного приёмника.
    struct ConsoleAppenderConfig
    {
        LogLevel minLevel = LogLevel::Trace; // сообщения ниже этого уровня не выводятся
        bool useColors = true;               // использовать цветовую подсветку в терминале
        bool useStderrForErrors = true;      // Error/Fatal выводить в stderr
        LogFormatOptions format;             // формат строки журнала
    };

    // Вывод сообщений в консоль с цветовой подсветкой уровня.
    // Реализация ILogAppender; потокобезопасна за счёт внутреннего мьютекса.
    // Цвета включаются только если stdout или stderr является терминалом.
    class ConsoleAppender final : public ILogAppender
    {
    public:
        explicit ConsoleAppender(ConsoleAppenderConfig config = {});
        ~ConsoleAppender() override;

        ConsoleAppender(const ConsoleAppender&) = delete;
        ConsoleAppender& operator=(const ConsoleAppender&) = delete;

        // Форматирует и пишет сообщение в stdout (или stderr для ошибок).
        void Write(const LogMessage& message) override;

        // Сбрасывает буферы stdout и stderr.
        void Flush() override;

        // Возвращает true, если цветовой вывод фактически включён.
        [[nodiscard]] bool ColorsEnabled() const noexcept { return m_useColors; }

    private:
        // Проверяет, является ли поток терминалом.
        static bool IsTerminal(std::FILE* stream) noexcept;

        // Включает обработку ANSI-последовательностей в консоли Windows.
        static void EnableVirtualTerminal() noexcept;

        ConsoleAppenderConfig m_config;
        bool m_useColors{false}; // рассчитанное значение с учётом терминала
        std::mutex m_mutex;      // защищает запись в stdout/stderr
    };
}
