/*
* Copyright (C) 2026 Unreal Core
* Условия использования указаны в файле LICENSE.md в корне проекта.
*/

#include <asio.hpp>
#include <mimalloc.h>
#include <oneapi/tbb/version.h>
#include "database/DatabaseFactory.h"
#include "database/IDatabaseConnection.h"
#include "logging/Log.h"
#include "logging/LogCategory.h"
#include "config/config.h"
#include "revision.h"

#include <memory>
#include <string>

#ifdef _WIN32
#include <windows.h>
#endif

int main() {
    // Обращение к mimalloc удерживает зависимость от библиотеки при линковке.
    mi_version();
    // То же для oneTBB: без обращения компоновщик не добавит зависимость.
    TBB_runtime_version();

#ifdef _WIN32
    SetConsoleOutputCP(CP_UTF8);
    SetConsoleCP(CP_UTF8);
#endif
    
    using namespace UnrealCore::Logging;
    using namespace UnrealCore::Config;
 
    // Загружаем конфигурацию (worldserver.conf рядом с exe); при отсутствии файла
    // используются значения по умолчанию.
    const ConfigLoadResult configResult = LoadConfig();
    if (!Log::Init(configResult.config))
    {
        UC_LOG_ERROR(LogCategory::WorldServer,
                     "Не удалось открыть файл журнала '{}'", configResult.config.filePath);
    }

    UC_LOG_PLAIN(LogCategory::WorldServer, "");
    UC_LOG_PLAIN(LogCategory::WorldServer, "UnrealCore WorldServer");
    UC_LOG_PLAIN(LogCategory::WorldServer, "Revision: {}", REVISION_ID);
    UC_LOG_PLAIN(LogCategory::WorldServer, "Branch:   {}", REVISION_BRANCH);
    UC_LOG_PLAIN(LogCategory::WorldServer, "Date:     {}", REVISION_DATE);
    UC_LOG_PLAIN(LogCategory::WorldServer, "Built:    {}", REVISION_TIME);
    UC_LOG_PLAIN(LogCategory::WorldServer, "");
    UC_LOG_PLAIN(LogCategory::WorldServer, "Submodules:");
    UC_LOG_PLAIN(LogCategory::WorldServer, "  asio                {}", ASIO_SUBMODULE_VERSION);
    UC_LOG_PLAIN(LogCategory::WorldServer, "  fmt                 {}", FMT_SUBMODULE_VERSION);
    UC_LOG_PLAIN(LogCategory::WorldServer, "  openssl             {}", OPENSSL_SUBMODULE_VERSION);
    UC_LOG_PLAIN(LogCategory::WorldServer, "  mariadb-connector-c {}", MARIADB_SUBMODULE_VERSION);
    UC_LOG_PLAIN(LogCategory::WorldServer, "  libpq               {}", LIBPQ_SUBMODULE_VERSION);
    UC_LOG_PLAIN(LogCategory::WorldServer, "  freetds             {}", FREETDS_SUBMODULE_VERSION);
    UC_LOG_PLAIN(LogCategory::WorldServer, "  mimalloc            {}", MIMALLOC_SUBMODULE_VERSION);
    UC_LOG_PLAIN(LogCategory::WorldServer, "  oneTBB              {}", ONETBB_SUBMODULE_VERSION);
    UC_LOG_PLAIN(LogCategory::WorldServer, "  zlib                {}", ZLIB_SUBMODULE_VERSION);
    UC_LOG_PLAIN(LogCategory::WorldServer, "");
    
    for (const std::string& warning : configResult.warnings)
        UC_LOG_WARN(LogCategory::WorldServer, "{}", warning);

    // Подключаемся к СУБД, выбранной в секции [database] конфигурации.
    std::unique_ptr<UnrealCore::Database::IDatabaseConnection> database;

    if (!configResult.database.type.has_value())
    {
        if (configResult.mode == ServerMode::Dev)
        {
            UC_LOG_WARN(LogCategory::WorldServer,
                        "Тип СУБД не выбран: в режиме dev сервер продолжает работу без СУБД");
        }
        else
        {
            UC_LOG_ERROR(LogCategory::WorldServer,
                         "Не выбрана СУБД: в конфигурации не задан ключ type в секции [database] "
                         "(mariadb | postgresql | mssql)");
            Log::Flush();
            Log::Shutdown();
            return 1;
        }
    }
    else
    {
        std::string error;
        database = UnrealCore::Database::DatabaseFactory::CreateAndConnect(
            configResult.database, error);
        if (database == nullptr)
        {
            UC_LOG_ERROR(LogCategory::WorldServer, "Не удалось подключиться к СУБД: {}", error);
            Log::Flush();
            Log::Shutdown();
            return 1;
        }
    }

    asio::io_context io_context;

    // Ждём Ctrl+C или сигнал завершения
    asio::signal_set signals(io_context, SIGINT, SIGTERM);
    signals.async_wait([&](const std::error_code&, int) {
        UC_LOG_INFO(LogCategory::WorldServer, "Завершение работы...");
        io_context.stop();
    });

    UC_LOG_PLAIN(LogCategory::WorldServer, "");
    UC_LOG_PLAIN(LogCategory::WorldServer, "Для остановки нажмите Ctrl+C.");

    io_context.run(); // блокирует поток, пока io_context не остановлен

    if (database != nullptr)
        database->Disconnect();

    Log::Flush();
    Log::Shutdown();

    return 0;
}
