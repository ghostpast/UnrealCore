/*
* Copyright (C) 2026 Unreal Core
* Условия использования указаны в файле LICENSE.md в корне проекта.
*/

#include "logging/FileAppender.h"

#include <fmt/format.h>

#include <filesystem>
#include <system_error>
#include <utility>

namespace UnrealCore::Logging
{
    namespace
    {
        // Имя резервной копии: <path>.<index>.
        std::string BackupPath(const std::string& path, std::uint32_t index)
        {
            return fmt::format("{}.{}", path, index);
        }
    }

    FileAppender::FileAppender(FileAppenderConfig config)
        : m_config(std::move(config))
    {
        // Открываем файл сразу; при ошибке причина сохраняется в m_lastError
        // и доступна через LastError(). Журнал предыдущего запуска уходит
        // в резервную копию, чтобы каждый запуск начинал новый файл.
        std::scoped_lock lock(m_mutex);
        std::error_code ec;
        if (!m_config.path.empty() && std::filesystem::exists(m_config.path, ec))
            Rotate();
        else
            OpenStream();
    }

    FileAppender::~FileAppender()
    {
        std::scoped_lock lock(m_mutex);
        if (m_stream.is_open())
        {
            m_stream.flush();
            m_stream.close();
        }
    }

    bool FileAppender::IsOpen() const
    {
        std::scoped_lock lock(m_mutex);
        return m_stream.is_open();
    }

    std::string FileAppender::LastError() const
    {
        std::scoped_lock lock(m_mutex);
        return m_lastError;
    }

    bool FileAppender::OpenStream()
    {
        if (m_stream.is_open())
        {
            m_stream.flush();
            m_stream.close();
        }

        // Сбрасываем возможные failbit/badbit от предыдущей ошибки записи
        // или закрытия: без clear() повторный open() на потоке в ошибочном
        // состоянии может не открыть файл даже после устранения причины.
        m_stream.clear();

        m_lastError.clear();
        m_currentSize = 0;

        if (m_config.path.empty())
        {
            m_lastError = "путь к файлу журнала не задан";
            return false;
        }

        const std::filesystem::path filePath(m_config.path);
        if (filePath.has_parent_path())
        {
            // Создаём родительский каталог, если его ещё нет.
            std::error_code ec;
            std::filesystem::create_directories(filePath.parent_path(), ec);
            if (ec)
            {
                m_lastError = fmt::format("не удалось создать каталог '{}': {}",
                                          filePath.parent_path().string(), ec.message());
                return false;
            }
        }

        // Всегда открываем файл в бинарном режиме. На Windows
        // текстовый режим превращает '\n' в "\r\n", из-за чего реальный
        // размер файла растёт быстрее m_currentSize, а байты вне текущей
        // кодовой страницы могут искажаться.
        // Дозапись, а не усечение: если переименовать прежний файл не удалось
        // (например, он занят другим процессом), его содержимое сохранится.
        m_stream.open(filePath, std::ios::out | std::ios::binary | std::ios::app);
        if (!m_stream.is_open())
        {
            m_lastError = fmt::format("не удалось открыть файл журнала '{}'", m_config.path);
            return false;
        }

        // Учитываем текущий размер файла для ротации.
        std::error_code ec;
        const auto size = std::filesystem::file_size(filePath, ec);
        if (!ec)
            m_currentSize = size;

        return true;
    }

    bool FileAppender::Rotate()
    {
        std::string rotationError;

        m_stream.flush();
        m_stream.close();

        if (m_config.maxBackupFiles == 0)
        {
            // Резервные копии не храним — удаляем старый файл.
            std::error_code ec;
            std::filesystem::remove(m_config.path, ec);
        }
        else
        {
            // Удаляем самую старую копию, чтобы освободить номер maxBackupFiles.
            {
                std::error_code ec;
                std::filesystem::remove(BackupPath(m_config.path, m_config.maxBackupFiles), ec);
            }

            // Сдвигаем резервные копии: path.(N-1) -> path.N ... path.1 -> path.2.
            for (std::uint32_t index = m_config.maxBackupFiles - 1; index > 0; --index)
            {
                const std::string source = BackupPath(m_config.path, index);
                const std::string target = BackupPath(m_config.path, index + 1);

                std::error_code existsError;
                if (!std::filesystem::exists(source, existsError))
                    continue;

                std::error_code removeError;
                std::filesystem::remove(target, removeError);

                std::error_code renameError;
                std::filesystem::rename(source, target, renameError);
                if (renameError)
                {
                    rotationError = fmt::format("не удалось переименовать '{}' в '{}': {}",
                                                source, target, renameError.message());
                }
            }

            // Текущий файл становится первой резервной копией path.1.
            {
                std::error_code existsError;
                if (std::filesystem::exists(m_config.path, existsError))
                {
                    const std::string first = BackupPath(m_config.path, 1);
                    std::error_code removeError;
                    std::filesystem::remove(first, removeError);

                    std::error_code renameError;
                    std::filesystem::rename(m_config.path, first, renameError);
                    if (renameError)
                    {
                        rotationError = fmt::format("не удалось переименовать '{}' в '{}': {}",
                                                    m_config.path, first, renameError.message());
                    }
                }
            }
        }

        m_currentSize = 0;
        const bool opened = OpenStream();
        if (opened && !rotationError.empty())
            m_lastError = std::move(rotationError);
        return opened;
    }

    void FileAppender::Write(const LogMessage& message)
    {
        if (!ShouldWrite(message))
            return;

        const std::string_view line = LogFormatter::FormatCached(message, m_config.format);
        const std::uintmax_t needed = static_cast<std::uintmax_t>(line.size()) + 1;

        std::scoped_lock lock(m_mutex);
        if (!m_stream.is_open())
            return;

        // Ротация выполняется до записи. Если файл пуст, не ротируем его,
        // чтобы сообщение больше лимита не приводило к бесконечной ротации.
        if (m_config.maxFileSize > 0 && m_currentSize > 0 &&
            (needed > m_config.maxFileSize || m_currentSize > m_config.maxFileSize - needed))
        {
            if (!Rotate())
                return;
        }

        m_stream.write(line.data(), static_cast<std::streamsize>(line.size()));
        m_stream.put('\n');
        if (!m_stream)
        {
            // Ошибка записи (например, диск переполнен). Сохраняем причину
            // в m_lastError и сбрасываем failbit/badbit, чтобы следующая
            // попытка могла восстановиться после устранения проблемы.
            m_lastError = fmt::format("ошибка записи в файл журнала '{}'", m_config.path);
            m_stream.clear();
            return;
        }

        m_currentSize += needed;
    }

    void FileAppender::Flush()
    {
        std::scoped_lock lock(m_mutex);
        if (!m_stream.is_open())
            return;

        m_stream.flush();
        if (!m_stream)
        {
            m_lastError = fmt::format("ошибка записи в файл журнала '{}'", m_config.path);
            m_stream.clear();
        }
    }
}
