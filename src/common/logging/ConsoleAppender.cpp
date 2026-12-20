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
          // Цвета включаем отдельно для каждого потока, только если он является терминалом.
          m_stdoutColors(m_config.useColors && IsTerminal(stdout)),
          m_stderrColors(m_config.useColors && IsTerminal(stderr))
    {
        if (m_stdoutColors || m_stderrColors)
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

    std::string ConsoleAppender::LastError() const
    {
        std::scoped_lock lock(m_mutex);
        return m_lastError;
    }

    void ConsoleAppender::Write(const LogMessage& message)
    {
        // Простые (plain) сообщения — стартовый баннер — выводятся всегда.
        if (!message.plain && message.level < m_config.minLevel)
            return;

        const std::string_view line = LogFormatter::FormatCached(message, m_config.format);

        // Ошибки по умолчанию идут в stderr, остальные сообщения — в stdout.
        std::FILE* stream = stdout;
        if (m_config.useStderrForErrors && message.level >= LogLevel::Error)
            stream = stderr;

        const bool useColors = (stream == stdout) ? m_stdoutColors : m_stderrColors;

        std::string output;
        if (useColors)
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
        const std::size_t written = std::fwrite(output.data(), 1, output.size(), stream);
        if (written != output.size())
        {
            m_lastError = "ошибка записи в консоль";
            std::clearerr(stream);
        }

        if (message.level >= LogLevel::Error && std::fflush(stream) != 0)
        {
            m_lastError = "ошибка сброса буфера консоли";
            std::clearerr(stream);
        }
    }

    void ConsoleAppender::Flush()
    {
        std::scoped_lock lock(m_mutex);
        if (std::fflush(stdout) != 0)
        {
            m_lastError = "ошибка сброса буфера stdout";
            std::clearerr(stdout);
        }
        if (std::fflush(stderr) != 0)
        {
            m_lastError = "ошибка сброса буфера stderr";
            std::clearerr(stderr);
        }
    }
}
