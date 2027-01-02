/*
* Copyright (C) 2026 Unreal Core
* Условия использования указаны в файле LICENSE.md в корне проекта.
*/

// Распаковывает локальные хранилища CASC из папок-источников в папки-приемники:
// сначала версию Forever, затем Retail.
// Коды возврата: 0 — успех, 1 — распаковка не выполнена или прервана,
// 2 — часть файлов извлечь не удалось.

#include "config/config.h"
#include "download.h"
#include "logging/Log.h"
#include "logging/LogCategory.h"
#include "revision.h"

#include <CascLib.h>
#include <mimalloc.h>
#include <oneapi/tbb/enumerable_thread_specific.h>
#include <oneapi/tbb/parallel_pipeline.h>
#include <oneapi/tbb/task_arena.h>

#include <algorithm>
#include <csignal>
#include <cstddef>
#include <exception>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <iterator>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <system_error>
#include <unordered_set>
#include <vector>

namespace
{
    namespace fs = std::filesystem;
    namespace LogCategory = UnrealCore::Logging::LogCategory;

    // Список имён «FileDataID;путь»; лежит рядом с exe, при отсутствии скачивается.
    constexpr std::string_view ListFileName = "community-listfile-withcapitals.csv";

    // Ключи расшифровки «имя ключа  ключ»; лежат рядом с exe, при отсутствии скачиваются.
    constexpr std::string_view KeyFileName = "tactkeys-wow.txt";

    volatile std::sig_atomic_t stopRequested = 0;

    extern "C" void RequestStop(int)
    {
        stopRequested = 1;
    }

    struct StorageCloser
    {
        void operator()(void* handle) const { CascCloseStorage(handle); }
    };

    struct FileCloser
    {
        void operator()(void* handle) const { CascCloseFile(handle); }
    };

    struct FindCloser
    {
        void operator()(void* handle) const { CascFindClose(handle); }
    };

    struct Statistics
    {
        std::size_t extracted = 0;  // записано на диск
        std::size_t missing = 0;    // отсутствуют в локальном хранилище
        std::size_t encrypted = 0;  // нет ключа расшифровки
        std::size_t failed = 0;     // прочие ошибки
    };

    // Путь в UTF-8 для журнала.
    std::string ToUtf8(const fs::path& path)
    {
        const std::u8string text = path.u8string();
        return std::string(text.begin(), text.end());
    }

    // Имена устройств Windows (CON, NUL, COM1...) нельзя использовать как имена файлов.
    bool IsReservedName(std::string_view part)
    {
        std::string stem(part.substr(0, part.find('.')));
        for (char& symbol : stem)
        {
            if (symbol >= 'a' && symbol <= 'z')
                symbol = static_cast<char>(symbol - 'a' + 'A');
        }

        if (stem == "CON" || stem == "PRN" || stem == "AUX" || stem == "NUL")
            return true;

        return stem.size() == 4 && (stem.starts_with("COM") || stem.starts_with("LPT"))
               && stem[3] >= '1' && stem[3] <= '9';
    }

    // Превращает имя из хранилища в безопасный относительный путь: результат
    // не может выйти за пределы папки-приемника. ':' (разделитель вложенных
    // архивов в именах CASC) считается разделителем папок.
    fs::path ToRelativePath(std::string_view name)
    {
        fs::path result;
        std::size_t begin = 0;
        while (begin <= name.size())
        {
            std::size_t end = name.find_first_of("/\\:", begin);
            if (end == std::string_view::npos)
                end = name.size();

            std::string part(name.substr(begin, end - begin));
            begin = end + 1;

            for (char& symbol : part)
            {
                if (static_cast<unsigned char>(symbol) < 0x20
                    || std::string_view("<>\"|?*").find(symbol) != std::string_view::npos)
                    symbol = '_';
            }

            // Windows отбрасывает точки и пробелы в конце имени; заодно
            // исчезают элементы "." и "..".
            while (!part.empty() && (part.back() == '.' || part.back() == ' '))
                part.pop_back();

            if (part.empty())
                continue;
            if (IsReservedName(part))
                part.insert(part.begin(), '_');

            result /= fs::path(std::u8string(part.begin(), part.end()));
        }
        return result;
    }

    // Расширение блочного файла мира: начинается с MVER (12 байт), тип задаёт
    // следующий блок. Идентификаторы блоков записаны задом наперёд (MVER -> "REVM").
    std::string_view DetectChunkedExtension(std::string_view data)
    {
        if (data.size() < 16 || !data.starts_with("REVM"))
            return {};

        const std::string_view chunk = data.substr(12, 4);
        const auto isOneOf = [chunk](std::initializer_list<std::string_view> names)
        {
            return std::find(names.begin(), names.end(), chunk) != names.end();
        };

        if (isOneOf({"DHOM", "PGOM"}))                  // MOHD, MOGP
            return ".wmo";
        if (isOneOf({"RDHM", "KNCM", "PMAM", "FDDM",    // MHDR, MCNK, MAMP, MDDF,
                     "XDMM", "DHLM", "DFLM", "DDLM"}))  // MMDX, MLHD, MLFD, MLDD
            return ".adt";
        if (isOneOf({"DHPM", "IOAM", "TLPM", "2LPM"}))  // MPHD, MAOI, MPLT, MPL2
            return ".wdt";
        if (isOneOf({"OMWM"}))                          // MWMO
            return ".wdl";

        return {};
    }

    // Текстовые файлы не имеют сигнатуры, поэтому тип подбирается по содержимому:
    // это эвристика. Пустая строка, если данные не похожи на текст.
    std::string_view DetectTextExtension(std::string_view data)
    {
        data = data.substr(0, 4096);
        if (data.starts_with("\xEF\xBB\xBF"))
            data.remove_prefix(3);
        if (data.size() < 8)
            return {};

        for (const char symbol : data)
        {
            const auto byte = static_cast<unsigned char>(symbol);
            if (byte == 0x7F || (byte < 0x20 && byte != '\t' && byte != '\n' && byte != '\r'
                                 && byte != '\f'))
                return {};
        }

        const auto contains = [data](std::string_view text)
        {
            return data.find(text) != std::string_view::npos;
        };

        if (data.starts_with("## Interface") || data.starts_with("## Title"))
            return ".toc";
        if (data.starts_with("<!DOCTYPE html") || data.starts_with("<!DOCTYPE HTML")
            || data.starts_with("<html") || data.starts_with("<HTML"))
            return ".html";
        if (data.starts_with("<"))
            return ".xml";
        if (data.starts_with("--") || contains("local ") || contains("function "))
            return ".lua";

        return ".txt";
    }

    // Расширение по содержимому начала файла; пустая строка, если формат не распознан.
    // Сигнатуры взяты из wow.tools (builds/scripts/wow.mg) и wow.export.
    std::string_view DetectExtension(std::string_view data)
    {
        using namespace std::string_view_literals;

        struct Signature
        {
            std::string_view magic;
            std::string_view extension;
        };

        static constexpr Signature signatures[] = {
            // Графика и модели
            {"BLP2"sv, ".blp"},
            {"RVXT"sv, ".tex"},
            {"\x89PNG"sv, ".png"},
            {"\xFF\xD8\xFF"sv, ".jpg"},
            {"MD20"sv, ".m2"},
            {"MD21"sv, ".m2"},
            {"M3DT"sv, ".m3"},
            {"SKIN"sv, ".skin"},
            {"SKL1"sv, ".skel"},
            {"\1\0\0\0" "BIDA"sv, ".bone"},
            {"SYHP\2\0\0\0"sv, ".phys"},
            // Анимации (последние три варианта — без буквенной сигнатуры)
            {"AFM2"sv, ".anim"},
            {"AFSA"sv, ".anim"},
            {"AFSB"sv, ".anim"},
            {"\0\0\0\0\x22\0\0\0\x43\0\0\0\x64\0\0\0"sv, ".anim"},
            {"\0\0\0\0\x21\0\0\0\x42\0\0\0\x64\0\0\0"sv, ".anim"},
            {"\0\0\0\0\x21\0\0\0\x43\0\0\0\x64\0\0\0"sv, ".anim"},
            // Шейдеры
            {"HSXG"sv, ".bls"},
            {"SPXG\3\0\1\0"sv, ".bls"},
            {"SVXG\3\0\1\0"sv, ".bls"},
            {"MTLB"sv, ".bls"},
            // Таблицы данных
            {"WDBC"sv, ".dbc"},
            {"WDB2"sv, ".db2"},
            {"WDB3"sv, ".db2"},
            {"WDB4"sv, ".db2"},
            {"WDB5"sv, ".db2"},
            {"WDB6"sv, ".db2"},
            {"WDB7"sv, ".db2"},
            {"WDB8"sv, ".db2"},
            {"WDC1"sv, ".db2"},
            {"WDC2"sv, ".db2"},
            {"WDC3"sv, ".db2"},
            {"WDC4"sv, ".db2"},
            {"WDC5"sv, ".db2"},
            // Звук и шрифты
            {"OggS"sv, ".ogg"},
            {"ID3"sv, ".mp3"},
            {"\xFF\xFB"sv, ".mp3"},
            {"\xFF\xF3"sv, ".mp3"},
            {"\xFF\xF2"sv, ".mp3"},
            {"OTTO"sv, ".otf"},
            {"\0\1\0\0\0"sv, ".ttf"},
            // Прочее
            {"RVBM\4\0\0\0\0\0\0\0BBBM"sv, ".blob"},
            {"\0\0\0\0\xb4\x64\x2c\x93"sv, ".wwf"},
            {"\4\0\0\0\xb4\x64\x2c\x93"sv, ".wwf"},
            {"bplist"sv, ".plist"},
            {"SCN0"sv, ".scn"},
            // Найдены в клиенте 1.60.1: первые три сверены с файлами, имеющими имя в списке
            {"TAFG"sv, ".bls"},                          // шейдеры
            {"m3S2"sv, ".mtl3lib"},                      // материалы M3
            {"\4\0\3\0\xb4\x64\x2c\x93"sv, ".pvdata"},   // объёмы частиц
            {"*QIL"sv, ".wlw"},                          // жидкости (LIQ*)
            {"TVFS"sv, ".tvfs"},                         // служебные манифесты CASC
        };

        for (const Signature& signature : signatures)
        {
            if (data.starts_with(signature.magic))
                return signature.extension;
        }

        // RIFF — общий контейнер, тип записан с 8-го байта.
        if (data.starts_with("RIFF") && data.size() >= 12)
        {
            const std::string_view form = data.substr(8, 4);
            if (form == "AVI ")
                return ".avi";
            if (form == "WAVE")
                return ".wav";
            return {};
        }

        if (data.size() >= 20 && data.substr(16, 4) == "NGIS")
            return ".sig";

        if (const std::string_view chunked = DetectChunkedExtension(data); !chunked.empty())
            return chunked;

        return DetectTextExtension(data);
    }

    // Первые байты нераспознанного файла для отчёта: "0A1B2C3D".
    std::string SignatureToHex(std::string_view data)
    {
        static constexpr char digits[] = "0123456789ABCDEF";

        std::string result;
        for (const char symbol : data.substr(0, 4))
        {
            const auto byte = static_cast<unsigned char>(symbol);
            result += digits[byte >> 4];
            result += digits[byte & 0x0F];
        }
        return result;
    }

    struct UnknownSignature
    {
        std::size_t count = 0;
        std::string example;  // имя одного из таких файлов
    };

    // Что получилось у одного клиента; выводится в итогах после всех распаковок.
    struct ClientReport
    {
        bool started = false;  // дошло до извлечения файлов, счётчики имеют смысл
        Statistics statistics;
        std::map<std::string, UnknownSignature> unknownSignatures;
    };

    // Общие для всех клиентов файлы, подготовленные до распаковок.
    // Пустая строка, если файла нет.
    struct SharedFiles
    {
        std::string listfile;  // список имён
        std::string keys;      // ключи расшифровки
    };

    // Запись перечисления хранилища, проходящая через конвейер распаковки.
    struct Job
    {
        enum class Kind
        {
            Duplicate,    // имя уже встречалось (другая локаль)
            Missing,      // файла нет в локальном хранилище
            InvalidName,  // из имени нельзя построить путь
            Extract
        };

        Kind kind = Kind::Duplicate;
        std::size_t number = 0;  // порядковый номер, делает временный файл уникальным
        std::string name;
        fs::path relative;
        DWORD dataId = CASC_INVALID_ID;
        bool detectExtension = false;

        // Заполняется на этапе копирования.
        fs::path target;
        fs::path temporary;
        std::string error;
        std::string unknown;
        DWORD cascError = ERROR_SUCCESS;
    };

    // Копирует открытый файл хранилища во временный файл temporary. В target его
    // переименовывает вызывающий; при ошибке временный файл удаляется.
    // Если detectExtension, расширение target заменяется на определённое по содержимому.
    // Возвращает пустую строку при успехе, иначе описание ошибки.
    // В unknown записываются первые байты файла, если формат не распознан.
    std::string CopyToDisk(HANDLE file, const fs::path& temporary, fs::path& target, bool detectExtension,
                           std::vector<char>& buffer, DWORD& cascError, std::string& unknown)
    {
        cascError = ERROR_SUCCESS;

        ULONGLONG size = 0;
        if (!CascGetFileSize64(file, &size))
        {
            cascError = GetCascError();
            return "не удалось определить размер";
        }

        std::error_code ec;
        fs::create_directories(temporary.parent_path(), ec);
        if (ec)
            return "не удалось создать папку: " + ec.message();

        std::string error;
        {
            std::ofstream stream(temporary, std::ios::binary | std::ios::trunc);
            if (!stream)
                return "не удалось создать файл";

            ULONGLONG total = 0;
            while (total < size && stopRequested == 0)
            {
                DWORD read = 0;
                if (!CascReadFile(file, buffer.data(), static_cast<DWORD>(buffer.size()), &read))
                {
                    cascError = GetCascError();
                    error = "ошибка чтения из хранилища";
                    break;
                }
                if (read == 0)
                    break;

                if (total == 0 && detectExtension)
                {
                    const std::string_view extension = DetectExtension({buffer.data(), read});
                    if (!extension.empty())
                        target.replace_extension(extension);
                    else
                        unknown = SignatureToHex({buffer.data(), read});
                }

                if (!stream.write(buffer.data(), read))
                {
                    error = "ошибка записи на диск";
                    break;
                }
                total += read;
            }

            stream.close();
            if (error.empty() && !stream)
                error = "ошибка записи на диск";
            if (error.empty() && total != size)
                error = "файл прочитан не полностью";
        }

        if (!error.empty())
            fs::remove(temporary, ec);

        return error;
    }

    // Скачивает файл, если его ещё нет и задан адрес. Возвращает false только
    // при неудачной загрузке; причина записывается в журнал.
    bool EnsureDownloaded(const fs::path& path, const std::string& url, std::string_view title)
    {
        std::error_code ec;
        if (url.empty() || fs::is_regular_file(path, ec))
            return true;

        UC_LOG_INFO(LogCategory::Extractor, "Загрузка ({}): {}", title, url);
        std::string error;
        if (UnrealCore::Extractor::DownloadFile(url, path, stopRequested, error))
            return true;

        UC_LOG_ERROR(LogCategory::Extractor, "Не удалось скачать {}: {}", title, error);
        return false;
    }

    // Находит или скачивает список имён и ключи расшифровки. Возвращает false,
    // если загрузка списка имён не удалась. Без ключей распаковка продолжается:
    // зашифрованные файлы будут посчитаны отдельно.
    bool PrepareSharedFiles(const UnrealCore::Config::ExtractorConfig& config, SharedFiles& files)
    {
        // Список имён лежит рядом с exe. Без него CascLib молча продолжит работу,
        // поэтому наличие файла проверяется заранее.
        const fs::path listfilePath = UnrealCore::Config::ExecutableDirectory() / ListFileName;
        if (!EnsureDownloaded(listfilePath, config.listfileUrl, "список имён"))
            return false;

        std::error_code ec;
        if (fs::is_regular_file(listfilePath, ec))
        {
            files.listfile = listfilePath.string();
            UC_LOG_INFO(LogCategory::Extractor, "Список имён: {}", ToUtf8(listfilePath));
        }
        else
        {
            UC_LOG_WARN(LogCategory::Extractor,
                        "Список имён не найден: {}. Вместо имён файлов будут числовые идентификаторы",
                        ToUtf8(listfilePath));
        }

        const fs::path keyPath = UnrealCore::Config::ExecutableDirectory() / KeyFileName;
        if (EnsureDownloaded(keyPath, config.keysUrl, "ключи расшифровки")
            && fs::is_regular_file(keyPath, ec))
        {
            files.keys = keyPath.string();
            UC_LOG_INFO(LogCategory::Extractor, "Ключи расшифровки: {}", ToUtf8(keyPath));
        }
        else
        {
            UC_LOG_WARN(LogCategory::Extractor,
                        "Ключи расшифровки не загружены, используются только встроенные в CascLib");
        }

        return true;
    }

    // Число записей, которые выдаст перебор хранилища: нужно для процента готовности.
    // Список имён на количество не влияет, поэтому здесь он не подключается.
    std::size_t CountEntries(HANDLE storage)
    {
        CASC_FIND_DATA findData{};
        const HANDLE findHandle = CascFindFirstFile(storage, "*", &findData, nullptr);
        if (findHandle == INVALID_HANDLE_VALUE)
            return 0;
        const std::unique_ptr<void, FindCloser> find(findHandle);

        std::size_t count = 1;
        while (stopRequested == 0 && CascFindNextFile(find.get(), &findData))
            ++count;
        return count;
    }

    // Распаковывает хранилище одного клиента; productCode — код продукта в .build.info.
    // Счётчики пишутся в report, в том числе при прерывании.
    int Extract(std::string_view title, std::string_view productCode,
                const UnrealCore::Config::ExtractorPaths& paths,
                const SharedFiles& files, ClientReport& report)
    {
        UC_LOG_INFO(LogCategory::Extractor, "Источник: {}", ToUtf8(paths.source));
        UC_LOG_INFO(LogCategory::Extractor, "Приемник: {}", ToUtf8(paths.destination));

        // CascLib собрана в ANSI-варианте, поэтому путь передаётся через string().
        std::string source = paths.source.string();

        // В одной установке лежат несколько продуктов, и без уточнения CascLib берёт
        // первый из них. Код после «*», заданный в конфиге, имеет приоритет.
        if (source.find('*') == std::string::npos)
            source.append("*").append(productCode);

        HANDLE storageHandle = nullptr;
        if (!CascOpenStorage(source.c_str(), CASC_LOCALE_ALL, &storageHandle))
        {
            UC_LOG_ERROR(LogCategory::Extractor, "Не удалось открыть хранилище CASC (код {})",
                         GetCascError());
            return 1;
        }
        const std::unique_ptr<void, StorageCloser> storage(storageHandle);

        CASC_STORAGE_PRODUCT product{};
        if (CascGetStorageInfo(storage.get(), CascStorageProduct, &product, sizeof(product), nullptr))
        {
            UC_LOG_INFO(LogCategory::Extractor, "Клиент: {} (продукт {}, сборка {})",
                        title, product.szCodeName, product.BuildNumber);
        }

        // Ключи из файла добавляются к встроенным в CascLib.
        if (!files.keys.empty() && !CascImportKeysFromFile(storage.get(), files.keys.c_str()))
        {
            UC_LOG_WARN(LogCategory::Extractor, "Не удалось прочитать ключи из файла (код {})",
                        GetCascError());
        }
        if (stopRequested != 0)
            return 1;

        std::error_code ec;
        fs::create_directories(paths.destination, ec);
        if (ec)
        {
            UC_LOG_ERROR(LogCategory::Extractor, "Не удалось создать папку-приемник: {}", ec.message());
            return 1;
        }

        DWORD totalCount = 0;
        CascGetStorageInfo(storage.get(), CascStorageTotalFileCount, &totalCount,
                           sizeof(totalCount), nullptr);
        UC_LOG_INFO(LogCategory::Extractor, "Файлов в хранилище: {}", totalCount);

        UC_LOG_INFO(LogCategory::Extractor, "Подсчёт записей хранилища...");
        const std::size_t entryCount = CountEntries(storage.get());
        std::size_t processedCount = 0;
        std::size_t reportedPercent = 0;

        CASC_FIND_DATA findData{};
        const HANDLE findHandle = CascFindFirstFile(
            storage.get(), "*", &findData, files.listfile.empty() ? nullptr : files.listfile.c_str());
        if (findHandle == INVALID_HANDLE_VALUE)
        {
            UC_LOG_ERROR(LogCategory::Extractor, "Не удалось получить список файлов (код {})",
                         GetCascError());
            return 1;
        }
        const std::unique_ptr<void, FindCloser> find(findHandle);

        report.started = true;
        Statistics& statistics = report.statistics;
        std::map<std::string, UnknownSignature>& unknownSignatures = report.unknownSignatures;

        // Конвейер: перечисление (последовательно) -> распаковка и запись
        // (параллельно) -> переименование и учёт (последовательно, в порядке
        // перечисления). CascLib позволяет открывать и читать разные файлы одного
        // локального хранилища из нескольких потоков. Дерево имён она меняет только
        // внутри CascFindFirstFile, а ключи импортированы выше, то есть до запуска.
        std::unordered_set<std::string> processed;  // только этап перечисления
        std::size_t jobNumber = 0;
        bool hasEntry = true;
        tbb::enumerable_thread_specific<std::vector<char>> buffers(
            [] { return std::vector<char>(1024 * 1024); });

        const auto enumerate = [&](tbb::flow_control& control) -> Job
        {
            Job job;
            if (!hasEntry || stopRequested != 0)
            {
                control.stop();
                return job;
            }

            job.number = ++jobNumber;
            job.name = findData.szFileName;
            if (!processed.insert(job.name).second)
                job.kind = Job::Kind::Duplicate;
            else if (!findData.bFileAvailable)
                job.kind = Job::Kind::Missing;
            else if ((job.relative = ToRelativePath(job.name)).empty())
                job.kind = Job::Kind::InvalidName;
            else
            {
                job.kind = Job::Kind::Extract;
                job.dataId = findData.dwFileDataId;
                job.detectExtension = findData.NameType != CascNameFull;
            }

            hasEntry = CascFindNextFile(find.get(), &findData);
            return job;
        };

        const auto copy = [&](Job job) -> Job
        {
            if (job.kind != Job::Kind::Extract || stopRequested != 0)
                return job;

            // По идентификатору файл открывается надёжнее, чем по имени из списка.
            const bool hasDataId = job.dataId != CASC_INVALID_ID;
            const void* openName = hasDataId
                ? static_cast<const void*>(CASC_FILE_DATA_ID(job.dataId))
                : static_cast<const void*>(job.name.c_str());
            const DWORD openType = hasDataId ? CASC_OPEN_BY_FILEID : CASC_OPEN_BY_NAME;

            HANDLE fileHandle = nullptr;
            if (CascOpenFile(storage.get(), openName, CASC_LOCALE_ALL,
                             openType | CASC_STRICT_DATA_CHECK, &fileHandle))
            {
                const std::unique_ptr<void, FileCloser> file(fileHandle);
                job.target = paths.destination / job.relative;
                // Разные имена могут давать один путь, поэтому временные файлы
                // различаются номером.
                job.temporary = job.target;
                job.temporary += "." + std::to_string(job.number) + ".part";
                job.error = CopyToDisk(file.get(), job.temporary, job.target, job.detectExtension,
                                       buffers.local(), job.cascError, job.unknown);
            }
            else
            {
                job.cascError = GetCascError();
                job.error = "не удалось открыть";
            }
            return job;
        };

        const auto finish = [&](Job job)
        {
            // Процент учитывает и пропущенные записи, поэтому всегда доходит до 100.
            if (entryCount != 0)
            {
                const std::size_t percent = ++processedCount * 100 / entryCount;
                if (percent > reportedPercent)
                {
                    reportedPercent = percent;
                    UC_LOG_INFO(LogCategory::Extractor, "{}: готово {}% (извлечено файлов: {})",
                                title, percent, statistics.extracted);
                }
            }

            switch (job.kind)
            {
            case Job::Kind::Duplicate:
                return;
            case Job::Kind::Missing:
                ++statistics.missing;
                return;
            case Job::Kind::InvalidName:
                ++statistics.failed;
                UC_LOG_WARN(LogCategory::Extractor, "Недопустимое имя файла: '{}'", job.name);
                return;
            case Job::Kind::Extract:
                break;
            }

            // Переименование идёт здесь, по одному файлу: при совпадении путей
            // остаётся последний по порядку перечисления.
            if (job.error.empty() && !job.temporary.empty())
            {
                std::error_code renameError;
                fs::rename(job.temporary, job.target, renameError);
                if (renameError)
                {
                    job.error = "не удалось переименовать временный файл: " + renameError.message();
                    fs::remove(job.temporary, renameError);
                }
            }

            // Прерванные файлы не считаются ни извлечёнными, ни ошибочными.
            if (stopRequested != 0 && (!job.error.empty() || job.temporary.empty()))
                return;

            if (job.error.empty())
            {
                if (!job.unknown.empty())
                {
                    UnknownSignature& entry = unknownSignatures[job.unknown];
                    if (entry.count++ == 0)
                        entry.example = job.name;
                }

                ++statistics.extracted;
            }
            else if (job.cascError == ERROR_FILE_ENCRYPTED)
            {
                ++statistics.encrypted;
                UC_LOG_DEBUG(LogCategory::Extractor, "Нет ключа расшифровки: '{}'", job.name);
            }
            else if (job.cascError == ERROR_FILE_OFFLINE)
            {
                ++statistics.missing;
            }
            else
            {
                ++statistics.failed;
                UC_LOG_WARN(LogCategory::Extractor, "'{}': {} (код CASC {})",
                            job.name, job.error, job.cascError);
            }
        };

        // Ограничение числа файлов в работе, чтобы память и диск не перегружались.
        const auto threads = static_cast<std::size_t>(tbb::this_task_arena::max_concurrency());

        tbb::parallel_pipeline(threads * 4,
            tbb::make_filter<void, Job>(tbb::filter_mode::serial_in_order, enumerate)
            & tbb::make_filter<Job, Job>(tbb::filter_mode::parallel, copy)
            & tbb::make_filter<Job, void>(tbb::filter_mode::serial_in_order, finish));

        if (stopRequested != 0)
        {
            UC_LOG_WARN(LogCategory::Extractor, "Распаковка прервана пользователем");
            return 1;
        }

        return statistics.failed == 0 ? 0 : 2;
    }

    // Итог по одному клиенту: состояние, счётчики и нераспознанные форматы.
    void LogReport(std::string_view title, std::string_view state, const ClientReport& report)
    {
        if (!report.started)
        {
            UC_LOG_INFO(LogCategory::Extractor, "{}: {}", title, state);
            return;
        }

        const Statistics& statistics = report.statistics;
        UC_LOG_INFO(LogCategory::Extractor,
                    "{}: {}. Извлечено: {}, отсутствует локально: {}, зашифровано: {}, ошибок: {}",
                    title, state, statistics.extracted, statistics.missing,
                    statistics.encrypted, statistics.failed);

        for (const auto& [signature, entry] : report.unknownSignatures)
        {
            UC_LOG_INFO(LogCategory::Extractor,
                        "  формат не распознан (.dat): начало {}, файлов {}, пример '{}'",
                        signature, entry.count, entry.example);
        }
    }

    // Распаковывает по очереди Forever и Retail. Версия с двумя пустыми ключами
    // пропускается; неудача одной версии не отменяет распаковку другой.
    // Код возврата общий: 1 важнее 2, 2 важнее 0.
    int ExtractAll(const UnrealCore::Config::ExtractorConfig& config)
    {
        struct Product
        {
            std::string_view title;
            std::string_view code;  // код продукта в .build.info
            std::string_view keys;  // имена ключей для сообщений
            const UnrealCore::Config::ExtractorPaths& paths;
        };

        const Product products[] = {
            {"Forever", "wowf", "forever_source и forever_destination", config.forever},
            {"Retail", "wow", "retail_source и retail_destination", config.retail},
        };

        struct Result
        {
            std::string_view state = "не запускался";
            ClientReport report;
        };

        Result results[std::size(products)];
        // Общая подготовка нужна, только если есть что распаковывать.
        SharedFiles files;
        const bool anyReady = std::any_of(std::begin(products), std::end(products), [](const Product& product)
        {
            return !product.paths.source.empty() && !product.paths.destination.empty();
        });
        if (anyReady)
        {
            UC_LOG_INFO(LogCategory::Extractor, "Потоков распаковки: {}",
                        tbb::this_task_arena::max_concurrency());
            if (!PrepareSharedFiles(config, files) || stopRequested != 0)
                return 1;
        }

        bool configured = false;
        bool aborted = false;
        bool incomplete = false;
        for (std::size_t index = 0; index < std::size(products) && stopRequested == 0; ++index)
        {
            const Product& product = products[index];
            Result& result = results[index];

            if (product.paths.source.empty() && product.paths.destination.empty())
            {
                result.state = "пропущен, папки не заданы";
                continue;
            }
            configured = true;

            if (product.paths.source.empty() || product.paths.destination.empty())
            {
                UC_LOG_ERROR(LogCategory::Extractor,
                             "{}: в секции [extractor] должны быть заданы оба ключа: {}",
                             product.title, product.keys);
                result.state = "не распакован";
                aborted = true;
                continue;
            }

            UC_LOG_PLAIN(LogCategory::Extractor, "");
            UC_LOG_INFO(LogCategory::Extractor, "===== Распаковка клиента {} =====", product.title);
            int code = 1;
            try
            {
                code = Extract(product.title, product.code, product.paths, files, result.report);
            }
            catch (const std::exception& exception)
            {
                UC_LOG_ERROR(LogCategory::Extractor, "Распаковка клиента {} прервана: {}",
                             product.title, exception.what());
            }

            aborted = aborted || code == 1;
            incomplete = incomplete || code == 2;

            if (stopRequested != 0)
                result.state = "прерван";
            else if (code == 0)
                result.state = "распакован";
            else if (code == 2)
                result.state = "распакован с ошибками";
            else
                result.state = "не распакован";
        }

        if (configured)
        {
            UC_LOG_PLAIN(LogCategory::Extractor, "");
            UC_LOG_INFO(LogCategory::Extractor, "===== Итоги =====");
            for (std::size_t index = 0; index < std::size(products); ++index)
                LogReport(products[index].title, results[index].state, results[index].report);
        }

        if (stopRequested != 0)
            return 1;

        if (!configured)
        {
            UC_LOG_ERROR(LogCategory::Extractor,
                         "В секции [extractor] не заданы папки ни для Forever, ни для Retail");
            return 1;
        }

        if (aborted)
            return 1;

        return incomplete ? 2 : 0;
    }
}

int main()
{
    // Обращение к mimalloc удерживает зависимость от библиотеки при линковке.
    mi_version();

#ifdef _WIN32
    SetConsoleOutputCP(CP_UTF8);
    SetConsoleCP(CP_UTF8);
#endif

    using namespace UnrealCore::Logging;
    using namespace UnrealCore::Config;

    // Загружаем extractor.conf рядом с exe.
    const ConfigLoadResult configResult = LoadConfig();
    if (!Log::Init(configResult.config))
    {
        UC_LOG_ERROR(LogCategory::Extractor,
                     "Не удалось открыть файл журнала '{}'", configResult.config.filePath);
    }

    UC_LOG_PLAIN(LogCategory::Extractor, "");
    UC_LOG_PLAIN(LogCategory::Extractor, "UnrealCore Extractor");
    UC_LOG_PLAIN(LogCategory::Extractor, "Revision: {}", REVISION_ID);
    UC_LOG_PLAIN(LogCategory::Extractor, "Branch:   {}", REVISION_BRANCH);
    UC_LOG_PLAIN(LogCategory::Extractor, "Date:     {}", REVISION_DATE);
    UC_LOG_PLAIN(LogCategory::Extractor, "Built:    {}", REVISION_TIME);
    UC_LOG_PLAIN(LogCategory::Extractor, "");
    UC_LOG_PLAIN(LogCategory::Extractor, "Submodules:");
    UC_LOG_PLAIN(LogCategory::Extractor, "  casclib             {}", CASCLIB_SUBMODULE_VERSION);
    UC_LOG_PLAIN(LogCategory::Extractor, "  cpp-httplib         {}", HTTPLIB_SUBMODULE_VERSION);
    UC_LOG_PLAIN(LogCategory::Extractor, "  fmt                 {}", FMT_SUBMODULE_VERSION);
    UC_LOG_PLAIN(LogCategory::Extractor, "  libdeflate          {}", LIBDEFLATE_SUBMODULE_VERSION);
    UC_LOG_PLAIN(LogCategory::Extractor, "  mimalloc            {}", MIMALLOC_SUBMODULE_VERSION);
    UC_LOG_PLAIN(LogCategory::Extractor, "  oneTBB              {}", ONETBB_SUBMODULE_VERSION);
    UC_LOG_PLAIN(LogCategory::Extractor, "  zlib                {}", ZLIB_SUBMODULE_VERSION);
    UC_LOG_PLAIN(LogCategory::Extractor, "");

    for (const std::string& warning : configResult.warnings)
        UC_LOG_WARN(LogCategory::Extractor, "{}", warning);

    std::signal(SIGINT, RequestStop);
    std::signal(SIGTERM, RequestStop);

    int exitCode = 1;
    try
    {
        exitCode = ExtractAll(configResult.extractor);
    }
    catch (const std::exception& exception)
    {
        UC_LOG_ERROR(LogCategory::Extractor, "Распаковка прервана: {}", exception.what());
    }

    Log::Flush();
    Log::Shutdown();

    return exitCode;
}
