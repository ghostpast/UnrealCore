/*
* Copyright (C) 2026 Unreal Core
* Условия использования указаны в файле LICENSE.md в корне проекта.
*/

#pragma once

#include "logging/ILogAppender.h"
#include "logging/LogFormatter.h"
#include "logging/LogLevel.h"

#include <cstdint>
#include <fstream>
#include <mutex>
#include <string>

namespace UnrealCore::Logging
{
    // Настройки файлового приёмника.
    struct FileAppenderConfig
    {
        std::string path;                       // путь к файлу журнала
        LogLevel minLevel = LogLevel::Trace;    // сообщения ниже этого уровня не пишутся
        bool append = true;                     // дописывать в конец существующего файла
        std::uintmax_t maxFileSize = 0;         // предел размера файла; 0 — без ротации
        std::uint32_t maxBackupFiles = 0;       // количество резервных копий при ротации
        LogFormatOptions format;                // формат строки журнала
    };

    // Запись сообщений в файл с необязательной ротацией по размеру.
    //
    // При превышении maxFileSize существующий файл переименовывается в
    // path.1, старые резервные копии сдвигаются path.N -> path.N+1,
    // а лишние удаляются. При maxBackupFiles == 0 старый файл удаляется
    // и создаётся новый. Все операции защищены внутренним мьютексом.
    class FileAppender final : public ILogAppender
    {
    public:
        explicit FileAppender(FileAppenderConfig config);
        ~FileAppender() override;

        FileAppender(const FileAppender&) = delete;
        FileAppender& operator=(const FileAppender&) = delete;

        // Форматирует и записывает сообщение; при необходимости выполняет ротацию.
        void Write(const LogMessage& message) override;

        // Сбрасывает буфер ofstream на диск.
        void Flush() override;

        // Минимальный уровень файлового приёмника.
        [[nodiscard]] LogLevel MinLevel() const noexcept override { return m_config.minLevel; }

        // Возвращает true, если файл журнала успешно открыт.
        [[nodiscard]] bool IsOpen() const;

        // Причина последней ошибки открытия/ротации/записи (пустая строка, если ошибок нет).
        [[nodiscard]] std::string LastError() const;

        // Путь к файлу журнала из конфигурации.
        [[nodiscard]] const std::string& Path() const noexcept { return m_config.path; }

    private:
        // Обе функции вызываются при удерживаемом m_mutex.
        // Открывает (или переоткрывает) файл и запоминает его текущий размер.
        bool OpenStream();

        // Выполняет ротацию файлов и открывает новый файл журнала.
        bool Rotate();

        FileAppenderConfig m_config;
        std::ofstream m_stream;
        std::uintmax_t m_currentSize{0}; // текущий размер файла в байтах
        std::string m_lastError;
        mutable std::mutex m_mutex;
    };
}
