/*
* Copyright (C) 2026 Unreal Core
* Условия использования указаны в файле LICENSE.md в корне проекта.
*/

#pragma once

#include "logging/LogConfig.h"

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace UnrealCore::Logging
{
    // Результат загрузки конфигурации логирования из файла.
    struct LogConfigLoadResult
    {
        LogConfig config;                   // итоговая конфигурация (умолчания + файл)
        std::vector<std::string> warnings;  // предупреждения о некорректных строках/ключах
        std::filesystem::path configPath;   // путь к используемому файлу (пусто, если не найден)
        std::filesystem::path logFilePath;  // итоговый путь к файлу журнала (пусто, если файл выключен)
        bool loaded = false;                // true, если файл конфигурации найден и прочитан
    };

    // Каталог, в котором находится исполняемый файл (exe) или разделяемая
    // библиотека (для Linux — каталог процесса). Пустой путь, если определить не удалось.
    [[nodiscard]] std::filesystem::path ExecutableDirectory();

    // Разбирает текст конфигурации (формат INI-подобный, см. authserver.conf/worldserver.conf).
    // baseDirectory — каталог, от которого отсчитывается относительный
    // file.directory; empty — использовать каталог исполняемого файла.
    // defaultLogFileName — имя файла журнала, если ключ file.name пуст.
    [[nodiscard]] LogConfigLoadResult ParseLogConfig(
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
    [[nodiscard]] LogConfigLoadResult LoadLogConfig(
        const std::filesystem::path& path = {},
        std::string_view defaultLogFileName = {},
        const std::filesystem::path& relativeLogBase = {});
}
