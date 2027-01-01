/*
* Copyright (C) 2026 Unreal Core
* Условия использования указаны в файле LICENSE.md в корне проекта.
*/

#pragma once

#include <string_view>

// Стандартные имена категорий для фильтрации сообщений по подсистемам.
namespace UnrealCore::Logging::LogCategory
{
    inline constexpr std::string_view General = "general";        // общие сообщения
    inline constexpr std::string_view Server = "server";          // общие сообщения сервера
    inline constexpr std::string_view AuthServer = "auth";        // authserver
    inline constexpr std::string_view WorldServer = "world";      // worldserver
    inline constexpr std::string_view Extractor = "extractor";    // extractor
    inline constexpr std::string_view Database = "database";      // работа с БД
    inline constexpr std::string_view Network = "network";        // сетевой обмен
    inline constexpr std::string_view Script = "script";          // скрипты
    inline constexpr std::string_view System = "system";          // системные сообщения
}
