/*
* Copyright (C) 2026 Unreal Core
* Условия использования указаны в файле LICENSE.md в корне проекта.
*/

#pragma once

#include "database/IDatabaseConnection.h"
#include "logging/Log.h"

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace UnrealCore::Config
{
    // Режим работы сервера.
    enum class ServerMode
    {
        Dev,   // при незаполненном типе СУБД сервер продолжает работу без СУБД
        Prod   // отсутствие выбранного типа СУБД — ошибка запуска
    };

    // Пара папок распаковки одной версии игры.
    struct ExtractorPaths
    {
        std::filesystem::path source;       // папка с хранилищем CASC
        std::filesystem::path destination;  // папка для распакованных файлов
    };

    // Параметры распаковки CASC (секция [extractor], см. extractor.conf).
    // Относительные пути отсчитываются от каталога файла конфигурации.
    struct ExtractorConfig
    {
        ExtractorPaths forever;  // ключи forever_source и forever_destination
        ExtractorPaths retail;   // ключи retail_source и retail_destination
        // Ключ keys_url: откуда скачать ключи расшифровки, если их нет рядом с exe.
        // Пустое значение отключает загрузку.
        std::string keysUrl =
            "https://raw.githubusercontent.com/wowdev/TACTKeys/master/WoW.txt";
        // Ключ listfile_url: откуда скачать список имён, если его нет рядом с exe.
        // Пустое значение отключает загрузку.
        std::string listfileUrl =
            "https://github.com/wowdev/wow-listfile/releases/latest/download/community-listfile-withcapitals.csv";
    };

    // Результат загрузки конфигурации бинарника из файла (логирование и СУБД).
    struct ConfigLoadResult
    {
        Logging::LogConfig config;          // конфигурация логирования (умолчания + файл)
        Database::DatabaseConfig database;  // параметры подключения к выбранной СУБД
        ServerMode mode{ServerMode::Prod};  // режим работы (секция [server], ключ mode)
        ExtractorConfig extractor;          // параметры распаковки CASC
        std::vector<std::string> warnings;  // предупреждения о некорректных строках/ключах
        std::filesystem::path configPath;   // путь к используемому файлу (пусто, если не найден)
        std::filesystem::path logFilePath;  // итоговый путь к файлу журнала (пусто, если файл выключен)
        bool loaded = false;                // true, если файл конфигурации найден и прочитан
    };

    // Каталог, в котором находится исполняемый файл (exe) или разделяемая
    // библиотека (для Linux — каталог процесса). Пустой путь, если определить не удалось.
    [[nodiscard]] std::filesystem::path ExecutableDirectory();

    // Разбирает текст конфигурации (формат INI-подобный, см. authserver.conf/worldserver.conf).
    // Помимо секций системы логирования учитываются секции [server], [database] и
    // [database.ssl] с параметрами подключения к СУБД.
    // baseDirectory — каталог, от которого отсчитывается относительный
    // file.directory; empty — использовать каталог исполняемого файла.
    // defaultLogFileName — имя файла журнала, если ключ file.name пуст.
    [[nodiscard]] ConfigLoadResult ParseConfig(
        std::string_view text,
        const std::filesystem::path& baseDirectory = {},
        std::string_view defaultLogFileName = {});

    // Ищет и читает файл конфигурации.
    // Если path не задан, имя файла совпадает с именем бинарника
    // (<имя_бинарника>.conf: authserver.conf, worldserver.conf и т.д.) и он
    // ищется по очереди:
    //   1) каталог исполняемого файла;
    //   2) текущий рабочий каталог;
    //   3) родительский каталог текущего рабочего каталога
    //      (запуск из каталога цели сборки, например build/src/authserver).
    // Отсутствие файла не ошибка: используются значения по умолчанию,
    // предупреждение добавляется в warnings.
    // Если defaultLogFileName пуст, файл журнала по умолчанию называется
    // <имя_бинарника>.log.
    [[nodiscard]] ConfigLoadResult LoadConfig(
        const std::filesystem::path& path = {},
        std::string_view defaultLogFileName = {},
        const std::filesystem::path& relativeLogBase = {});
}
