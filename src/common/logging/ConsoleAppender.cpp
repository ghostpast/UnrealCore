/*
* Copyright (C) 2026 Unreal Core
* Условия использования указаны в файле LICENSE.md в корне проекта.
*/

#include "logging/ConsoleAppender.h"

#include <fmt/color.h>
#include <fmt/format.h>

#include <cstdio>
#include <string>
#include <utility>

#ifdef _WIN32
#include <io.h>
#include <windows.h>
#else
#include <unistd.h>
#endif

namespace UnrealCore::Logging
{
    namespace
    {
        // Цветовая схема для каждого уровня важности.
        fmt::text_style StyleForLevel(LogLevel level) noexcept
        {
            switch (level)
            {
            case LogLevel::Trace: return fmt::fg(fmt::terminal_color::bright_black);
            case LogLevel::Debug: return fmt::fg(fmt::terminal_color::cyan);
            case LogLevel::Info:  return fmt::text_style{};
            case LogLevel::Warn:  return fmt::fg(fmt::terminal_color::yellow);
            case LogLevel::Error: return fmt::fg(fmt::terminal_color::red);
            case LogLevel::Fatal:
                return fmt::fg(fmt::terminal_color::bright_red) | fmt::emphasis::bold;
            }

            std::unreachable();
        }
    }

    ConsoleAppender::ConsoleAppender(ConsoleAppenderConfig config)
        : m_config(std::move(config)),
          // Цвета имеет смысл включать только при выводе в настоящий терминал.
          m_useColors(m_config.useColors && (IsTerminal(stdout) || IsTerminal(stderr)))
    {
        if (m_useColors)
            EnableVirtualTerminal();
    }

    ConsoleAppender::~ConsoleAppender()
    {
        Flush();
    }

    bool ConsoleAppender::IsTerminal(std::FILE* stream) noexcept
    {
#ifdef _WIN32
        return _isatty(_fileno(stream)) != 0;
#else
        return isatty(fileno(stream)) != 0;
#endif
    }

    void ConsoleAppender::EnableVirtualTerminal() noexcept
    {
#ifdef _WIN32
        // Включаем ENABLE_VIRTUAL_TERMINAL_PROCESSING, чтобы ANSI-цвета
        // работали в консоли Windows 10+.
        const DWORD handles[] = {STD_OUTPUT_HANDLE, STD_ERROR_HANDLE};
        for (const DWORD handleType : handles)
        {
            const HANDLE handle = GetStdHandle(handleType);
            if (handle == nullptr || handle == INVALID_HANDLE_VALUE)
                continue;

            DWORD mode = 0;
            if (GetConsoleMode(handle, &mode) != 0)
                SetConsoleMode(handle, mode | ENABLE_VIRTUAL_TERMINAL_PROCESSING);
        }
#endif
    }

    void ConsoleAppender::Write(const LogMessage& message)
    {
        if (message.level < m_config.minLevel)
            return;

        const std::string line = LogFormatter::Format(message, m_config.format);

        // Ошибки по умолчанию идут в stderr, остальные сообщения — в stdout.
        std::FILE* stream = stdout;
        if (m_config.useStderrForErrors && message.level >= LogLevel::Error)
            stream = stderr;

        std::string output;
        if (m_useColors)
        {
            output = fmt::format(StyleForLevel(message.level), "{}\n", line);
        }
        else
        {
            output = fmt::format("{}\n", line);
        }

        // Пишем одной операцией под мьютексом, чтобы строки разных потоков
        // не перемешивались между собой.
        std::scoped_lock lock(m_mutex);
        std::fwrite(output.data(), 1, output.size(), stream);
        if (message.level >= LogLevel::Error)
            std::fflush(stream);
    }

    void ConsoleAppender::Flush()
    {
        std::scoped_lock lock(m_mutex);
        std::fflush(stdout);
        std::fflush(stderr);
    }
}
