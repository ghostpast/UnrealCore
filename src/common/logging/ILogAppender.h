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
    };
}
