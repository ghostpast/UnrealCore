/*
* Copyright (C) 2026 Unreal Core
* Условия использования указаны в файле LICENSE.md в корне проекта.
*/

#include "logging/Log.h"

#include "logging/ConsoleAppender.h"
#include "logging/FileAppender.h"

#include <fmt/format.h>

#include <atomic>
#include <cstdio>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <exception>
#include <functional>
#include <memory>
#include <mutex>
#include <shared_mutex>
#include <string>
#include <string_view>
#include <thread>
#include <unordered_map>
#include <utility>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#elif defined(__linux__)
#include <sys/syscall.h>
#include <unistd.h>
#endif

namespace UnrealCore::Logging
{
    namespace
    {
        // Прозрачный хэшер для поиска уровней категорий по string_view
        // без создания временной std::string.
        struct TransparentStringHash
        {
            using is_transparent = void;

            [[nodiscard]] std::size_t operator()(std::string_view value) const noexcept
            {
                return std::hash<std::string_view>{}(value);
            }

            [[nodiscard]] std::size_t operator()(const std::string& value) const noexcept
            {
                return std::hash<std::string_view>{}(value);
            }

            [[nodiscard]] std::size_t operator()(const char* value) const noexcept
            {
                if (value == nullptr)
                    return 0;

                return std::hash<std::string_view>{}(value);
            }
        };

        // Внутреннее состояние логгера: уровни, приёмники, очередь
        // сообщений и фоновый поток асинхронной обработки.
        // Экземпляр один на процесс (см. GetState).
        class LogState
        {
        public:
            // По умолчанию: консоль уровня Info и асинхронная запись.
            LogState()
            {
                ApplyConfig(LogConfig{});
            }

            // При завершении процесса гарантирует остановку воркера
            // и сброс оставшихся сообщений.
            ~LogState()
            {
                ShutdownInternal();
            }

            LogState(const LogState&) = delete;
            LogState& operator=(const LogState&) = delete;

            // Перезапускает подсистему с новой конфигурацией.
            // Предыдущая конфигурация предварительно останавливается.
            bool Init(const LogConfig& config)
            {
                std::unique_lock<std::shared_mutex> lock(m_lifecycleMutex);
                ShutdownInternal();
                return ApplyConfig(config);
            }

            // Останавливает воркер и освобождает приёмники.
            void Shutdown()
            {
                std::unique_lock<std::shared_mutex> lock(m_lifecycleMutex);
                ShutdownInternal();
            }

            // В асинхронном режиме выставляет метку flush и ждёт,
            // пока воркер обработает все сообщения до этой метки.
            void Flush()
            {
                std::unique_lock<std::shared_mutex> lifecycleLock(m_lifecycleMutex);
                if (m_async.load(std::memory_order_acquire) && m_worker.joinable())
                {
                    std::unique_lock lock(m_queueMutex);
                    // Счётчик поколений позволяет нескольким вызовам Flush
                    // корректно дождаться своей точки в очереди.
                    const std::uint64_t generation = ++m_flushGeneration;
                    m_flushPending = true;
                    m_queueCv.notify_one();
                    m_flushCv.wait(lock, [this, generation]
                    {
                        return m_flushCompleted >= generation;
                    });
                }
                else
                {
                    FlushAppenders();
                }
            }

            // Добавляет приёмник в конец списка; владение переходит логгеру.
            void AddAppender(std::unique_ptr<ILogAppender> appender)
            {
                if (!appender)
                    return;

                std::scoped_lock lock(m_appenderMutex);
                m_appenders.push_back(std::move(appender));
            }

            // Уровни защищены shared_mutex: IsEnabled читает их часто
            // и может выполняться параллельно из разных потоков.
            void SetLevel(LogLevel level)
            {
                std::unique_lock lock(m_configMutex);
                m_level = level;
            }

            [[nodiscard]] LogLevel GetLevel() const
            {
                std::shared_lock lock(m_configMutex);
                return m_level;
            }

            void SetCategoryLevel(std::string_view category, LogLevel level)
            {
                std::unique_lock lock(m_configMutex);
                m_categoryLevels.insert_or_assign(std::string(category), level);
            }

            void RemoveCategoryLevel(std::string_view category)
            {
                std::unique_lock lock(m_configMutex);
                m_categoryLevels.erase(std::string(category));
            }

            // Возвращает true, если сообщение данного уровня и категории
            // должно быть обработано. Уровень категории имеет приоритет
            // над общим уровнем.
            [[nodiscard]] bool IsEnabled(LogLevel level, std::string_view category) const
            {
                std::shared_lock lock(m_configMutex);

                LogLevel threshold = m_level;
                if (!category.empty())
                {
                    const auto it = m_categoryLevels.find(category);
                    if (it != m_categoryLevels.end())
                        threshold = it->second;
                }

                return level >= threshold;
            }

            // В асинхронном режиме сообщение попадает в очередь и будит воркер.
            // В синхронном — сразу передаётся приёмникам в вызывающем потоке.
            // shared_lock не даёт Shutdown/Init дренировать очередь или очищать
            // приёмники, пока запись выполняется.
            void Write(LogMessage message)
            {
                std::shared_lock<std::shared_mutex> lifecycleLock(m_lifecycleMutex);

                if (m_async.load(std::memory_order_acquire))
                {
                    {
                        std::scoped_lock lock(m_queueMutex);
                        m_queue.push_back(std::move(message));
                    }
                    m_queueCv.notify_one();
                }
                else
                {
                    WriteToAppenders(message);
                    // Сразу сбрасываем буферы, чтобы сообщение появилось
                    // в файле во время работы, а не при остановке.
                    FlushAppenders();
                }
            }

        private:
            // Создаёт приёмники и применяет уровни. Приёмники сначала
            // собираются во временный вектор, чтобы не ломать текущую
            // конфигурацию при ошибке открытия файла.
            bool ApplyConfig(const LogConfig& config)
            {
                bool success = true;
                std::vector<std::unique_ptr<ILogAppender>> appenders;

                // Консольный приёмник создаётся по настройкам конфигурации.
                if (config.consoleEnabled)
                {
                    ConsoleAppenderConfig consoleConfig;
                    consoleConfig.minLevel = config.consoleLevel;
                    consoleConfig.useColors = config.consoleColors;
                    consoleConfig.useStderrForErrors = config.consoleUseStderrForErrors;
                    consoleConfig.format = config.consoleFormat;
                    appenders.push_back(std::make_unique<ConsoleAppender>(consoleConfig));
                }

                // Файловый приёмник создаётся только при заданном пути
                // и включённой записи в файл.
                if (config.fileEnabled && !config.filePath.empty())
                {
                    FileAppenderConfig fileConfig;
                    fileConfig.path = config.filePath;
                    fileConfig.minLevel = config.fileLevel;
                    fileConfig.maxFileSize = config.maxFileSize;
                    fileConfig.maxBackupFiles = config.maxBackupFiles;
                    fileConfig.format = config.fileFormat;

                    auto fileAppender = std::make_unique<FileAppender>(fileConfig);
                    if (fileAppender->IsOpen())
                    {
                        // Файл открыт, но прежний журнал переименовать не удалось.
                        if (const std::string error = fileAppender->LastError(); !error.empty())
                            fmt::print(stderr, "{}\n", error);

                        appenders.push_back(std::move(fileAppender));
                    }
                    else
                    {
                        success = false;
                        fmt::print(stderr, "не удалось открыть файл журнала '{}': {}\n",
                                   config.filePath, fileAppender->LastError());
                    }
                }

                // Публикуем новые уровни и список приёмников под мьютексами.
                {
                    std::unique_lock lock(m_configMutex);
                    m_level = config.level;
                    m_categoryLevels.clear();
                    m_categoryLevels.reserve(config.categoryLevels.size());
                    for (const auto& [category, level] : config.categoryLevels)
                        m_categoryLevels.emplace(category, level);
                }

                {
                    std::scoped_lock lock(m_appenderMutex);
                    m_appenders = std::move(appenders);
                }

                // Очищаем старую очередь и готовим состояние для нового воркера.
                {
                    std::scoped_lock lock(m_queueMutex);
                    m_queue.clear();
                    m_flushGeneration = 0;
                    m_flushCompleted = 0;
                    m_flushPending = false;
                    m_stopping = false;
                }

                // При асинхронном режиме запускаем фоновый поток обработки.
                if (config.async)
                {
                    m_worker = std::jthread([this](std::stop_token stopToken)
                    {
                        WorkerLoop(stopToken);
                    });
                    m_async.store(true, std::memory_order_release);
                }
                else
                {
                    m_async.store(false, std::memory_order_release);
                }

                return success;
            }

            // Останавливает воркер, дописывает оставшиеся в очереди сообщения
            // синхронно и очищает приёмники.
            void ShutdownInternal()
            {
                // Сначала сообщаем воркеру об остановке.
                {
                    std::scoped_lock lock(m_queueMutex);
                    m_stopping = true;
                    m_queueCv.notify_all();
                }

                if (m_worker.joinable())
                {
                    m_worker.request_stop();
                    m_worker.join();
                }

                m_async.store(false, std::memory_order_release);

                // Забираем остаток очереди и пишем его напрямую,
                // чтобы не потерять сообщения при остановке.
                std::deque<LogMessage> remaining;
                {
                    std::scoped_lock lock(m_queueMutex);
                    remaining.swap(m_queue);
                    m_flushPending = false;
                    m_flushGeneration = 0;
                    m_flushCompleted = 0;
                }

                if (!remaining.empty())
                    WriteBatch(remaining);

                FlushAppenders();

                // После сброса можно безопасно освободить приёмники.
                {
                    std::scoped_lock lock(m_appenderMutex);
                    m_appenders.clear();
                }
            }

            // Фоновый цикл асинхронной обработки.
            // Сообщения забираются пачкой под мьютексом, а запись в приёмники
            // выполняется уже без удержания m_queueMutex.
            void WorkerLoop(std::stop_token stopToken)
            {
                std::unique_lock lock(m_queueMutex);

                for (;;)
                {
                    m_queueCv.wait(lock, stopToken, [this]
                    {
                        return !m_queue.empty() || m_flushPending || m_stopping;
                    });

                    if (!m_queue.empty())
                    {
                        // Забираем всё, что накопилось в очереди, одной пачкой.
                        std::deque<LogMessage> batch;
                        batch.swap(m_queue);
                        lock.unlock();
                        WriteBatch(batch);
                        // Один сброс на пачку: файл обновляется по ходу работы
                        // без обращения к диску на каждое сообщение.
                        FlushAppenders();
                        lock.lock();
                        continue;
                    }

                    if (m_flushPending)
                    {
                        // Запрос Flush: фиксируем поколение до сброса буферов и
                        // снимаем флаг текущего запроса. Если во время FlushAppenders
                        // поступит новый Flush, он снова выставит m_flushPending и
                        // увеличит поколение — его воркер обработает отдельно.
                        const std::uint64_t generation = m_flushGeneration;
                        m_flushPending = false;
                        lock.unlock();
                        FlushAppenders();
                        lock.lock();
                        if (generation > m_flushCompleted)
                            m_flushCompleted = generation;
                        m_flushCv.notify_all();
                        continue;
                    }

                    // Остановка без новых сообщений завершает цикл.
                    if (m_stopping || stopToken.stop_requested())
                        break;
                }
            }

            // Передаёт сообщение всем приёмникам. Мьютекс удерживается на всё
            // время рассылки, чтобы сохранить порядок сообщений между потоками.
            void WriteToAppenders(const LogMessage& message)
            {
                std::scoped_lock lock(m_appenderMutex);
                for (auto& appender : m_appenders)
                {
                    if (appender->ShouldWrite(message))
                        appender->Write(message);
                }
            }

            // Рассылает пачку сообщений, сохраняя их исходный порядок.
            void WriteBatch(const std::deque<LogMessage>& batch)
            {
                if (batch.empty())
                    return;

                std::scoped_lock lock(m_appenderMutex);
                for (const auto& message : batch)
                {
                    for (auto& appender : m_appenders)
                    {
                        if (appender->ShouldWrite(message))
                            appender->Write(message);
                    }
                }
            }

            // Сбрасывает буферы всех приёмников.
            void FlushAppenders()
            {
                std::scoped_lock lock(m_appenderMutex);
                for (auto& appender : m_appenders)
                    appender->Flush();
            }

            // Эксклюзивно сериализует Init/Shutdown/Flush и блокирует Write
            // на время переконфигурации или остановки логгера.
            std::shared_mutex m_lifecycleMutex;

            // Уровни логирования: чтение в IsEnabled идёт под shared_lock,
            // изменение — под unique_lock.
            mutable std::shared_mutex m_configMutex;
            LogLevel m_level{LogLevel::Info};
            std::unordered_map<std::string, LogLevel, TransparentStringHash, std::equal_to<>>
                m_categoryLevels;

            // Защищает список приёмников и рассылку сообщений по ним.
            std::mutex m_appenderMutex;
            std::vector<std::unique_ptr<ILogAppender>> m_appenders;

            // Флаг режима: true — сообщения обрабатывает фоновый поток.
            std::atomic<bool> m_async{false};

            // Очередь сообщений и условие пробуждения воркера.
            std::mutex m_queueMutex;
            std::condition_variable_any m_queueCv;
            std::deque<LogMessage> m_queue;
            std::jthread m_worker;

            // Синхронизация Flush с воркером через номер поколения.
            std::condition_variable m_flushCv;
            std::uint64_t m_flushGeneration{0};
            std::uint64_t m_flushCompleted{0};
            bool m_flushPending{false};
            bool m_stopping{false};
        };

        // Единый экземпляр состояния на процесс. Создаётся при первом
        // обращении и уничтожается при завершении программы.
        LogState& GetState()
        {
            static LogState state;
            return state;
        }
    }

    std::uint64_t CurrentThreadId() noexcept
    {
#ifdef _WIN32
        return static_cast<std::uint64_t>(::GetCurrentThreadId());
#elif defined(__linux__)
        return static_cast<std::uint64_t>(::syscall(SYS_gettid));
#else
        return static_cast<std::uint64_t>(
            std::hash<std::thread::id>{}(std::this_thread::get_id()));
#endif
    }

    // Публичные методы фасада делегируют вызовы единому LogState.
    bool Log::Init(const LogConfig& config)
    {
        return GetState().Init(config);
    }

    void Log::Shutdown()
    {
        GetState().Shutdown();
    }

    void Log::Flush()
    {
        GetState().Flush();
    }

    void Log::AddAppender(std::unique_ptr<ILogAppender> appender)
    {
        GetState().AddAppender(std::move(appender));
    }

    void Log::SetLevel(LogLevel level)
    {
        GetState().SetLevel(level);
    }

    LogLevel Log::GetLevel()
    {
        return GetState().GetLevel();
    }

    void Log::SetCategoryLevel(std::string_view category, LogLevel level)
    {
        GetState().SetCategoryLevel(category, level);
    }

    void Log::RemoveCategoryLevel(std::string_view category)
    {
        GetState().RemoveCategoryLevel(category);
    }

    bool Log::IsEnabled(LogLevel level, std::string_view category)
    {
        return GetState().IsEnabled(level, category);
    }

    // Форматирование строкой, известной только во время выполнения;
    // аргументы уже упакованы в fmt::format_args.
    void Log::WriteRuntime(LogLevel level,
                           std::string_view category,
                           std::source_location location,
                           fmt::string_view format,
                           fmt::format_args args)
    {
        if (!IsEnabled(level, category))
            return;

        LogMessage message;
        message.level = level;
        message.category = std::string(category);
        message.time = std::chrono::system_clock::now();
        message.threadId = std::this_thread::get_id();
        message.nativeThreadId = CurrentThreadId();
        message.location = location;

        try
        {
            message.text = fmt::vformat(format, args);
        }
        catch (const fmt::format_error& error)
        {
            // Ошибка в строке формата не должна ронять приложение.
            message.text = "[ошибка формата журнала: ";
            message.text += error.what();
            message.text += "]";
        }
        catch (const std::exception& error)
        {
            message.text = "[ошибка форматирования журнала: ";
            message.text += error.what();
            message.text += "]";
        }
        catch (...)
        {
            message.text = "[ошибка форматирования журнала: неизвестное исключение]";
        }

        WriteMessage(std::move(message));
    }

    void Log::WriteMessage(LogMessage message)
    {
        GetState().Write(std::move(message));
    }
}
