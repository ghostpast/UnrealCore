/*
* Copyright (C) 2026 Unreal Core
* Условия использования указаны в файле LICENSE.md в корне проекта.
*/

#pragma once

#include "logging/LogLevel.h"

#include <chrono>
#include <cstdint>
#include <optional>
#include <source_location>
#include <string>
#include <thread>

namespace UnrealCore::Logging
{
    // Одно сообщение журнала. Хранит собственные строки, поэтому может
    // безопасно передаваться в асинхронную очередь.
    struct LogMessage
    {
        LogLevel level{LogLevel::Info};               // важность сообщения
        std::string category;                         // категория (подсистема)
        std::chrono::system_clock::time_point time{}; // момент создания сообщения
        std::thread::id threadId{};                   // std::thread::id создавшего потока
        std::uint64_t nativeThreadId{0};              // системный TID (Windows/Linux)
        std::source_location location{};              // файл и строка вызова
        std::string text;                             // отформатированный текст
        bool plain{false};                            // без даты и времени, «[УРОВЕНЬ] [категория] [tid:...]», мимо фильтров уровня

        // Кэш последней отформатированной строки журнала. Позволяет нескольким
        // приёмникам с одинаковыми LogFormatOptions переиспользовать результат
        // и не собирать строку заново для каждого приёмника.
        mutable std::optional<std::string> formattedText;
        mutable std::uint16_t formattedOptionsKey{0};
    };
}
