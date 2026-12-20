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
#include <string>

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
    // Цвета определяются отдельно для stdout и stderr: если один из потоков
    // перенаправлен в файл, ANSI-последовательности в него не попадут.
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

        // Минимальный уровень консольного приёмника.
        [[nodiscard]] LogLevel MinLevel() const noexcept override { return m_config.minLevel; }

        // Возвращает true, если цветовой вывод включён хотя бы для одного потока.
        [[nodiscard]] bool ColorsEnabled() const noexcept
        {
            return m_stdoutColors || m_stderrColors;
        }

        // Причина последней ошибки вывода в консоль (пустая строка, если ошибок нет).
        [[nodiscard]] std::string LastError() const;

    private:
        // Проверяет, является ли поток терминалом.
        static bool IsTerminal(std::FILE* stream) noexcept;

        // Включает обработку ANSI-последовательностей в консоли Windows.
        static void EnableVirtualTerminal() noexcept;

        ConsoleAppenderConfig m_config;
        bool m_stdoutColors{false}; // подсветка для stdout
        bool m_stderrColors{false}; // подсветка для stderr
        std::string m_lastError;    // причина последней ошибки вывода
        mutable std::mutex m_mutex; // защищает вывод и m_lastError
    };
}
