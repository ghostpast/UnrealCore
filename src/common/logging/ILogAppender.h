/*
* Copyright (C) 2026 Unreal Core
* Условия использования указаны в файле LICENSE.md в корне проекта.
*/

#pragma once

#include "logging/LogMessage.h"

namespace UnrealCore::Logging
{
    // Абстрактный приёмник готовых сообщений журнала.
    // Конкретные реализации (ConsoleAppender, FileAppender, внешние
    // обработчики) переопределяют Write и Flush.
    //
    // Методы могут вызываться из фонового потока асинхронного воркера,
    // поэтому реализация должна быть потокобезопасной.
    class ILogAppender
    {
    public:
        // Виртуальный деструктор нужен для удаления наследников
        // через указатель на базовый класс.
        virtual ~ILogAppender() = default;

        // Принять одно сообщение журнала.
        virtual void Write(const LogMessage& message) = 0;

        // Сбросить внутренние буферы приёмника на устройство вывода.
        virtual void Flush() = 0;

        // Минимальный уровень сообщений, принимаемых приёмником.
        // Внешним приёмникам достаточно переопределить его (или оставить Trace,
        // чтобы получать все сообщения); правило про plain учитывается в ShouldWrite.
        [[nodiscard]] virtual LogLevel MinLevel() const noexcept
        {
            return LogLevel::Trace;
        }

        // Единое правило фильтрации для всех приёмников: простые (plain)
        // сообщения — стартовый баннер — пишутся всегда, остальные — только
        // если их уровень не ниже порога приёмника. Вызывается диспетчером
        // до Write, поэтому наследникам не нужно дублировать это условие.
        [[nodiscard]] bool ShouldWrite(const LogMessage& message) const noexcept
        {
            return message.plain || message.level >= MinLevel();
        }
    };
}
