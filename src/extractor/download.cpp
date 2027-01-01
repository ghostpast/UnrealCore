/*
* Copyright (C) 2026 Unreal Core
* Условия использования указаны в файле LICENSE.md в корне проекта.
*/

// Загрузка файла по HTTPS через cpp-httplib: только GET.

#include "download.h"

// httplib подключает winsock2.h, поэтому он должен идти раньше windows.h.
#include <httplib.h>

#include "logging/Log.h"
#include "logging/LogCategory.h"

#include <cstdint>
#include <fstream>
#include <string_view>
#include <system_error>

namespace UnrealCore::Extractor
{
    namespace
    {
        namespace fs = std::filesystem;
        namespace LogCategory = UnrealCore::Logging::LogCategory;

        constexpr std::string_view Scheme = "https://";
        constexpr int MaxRedirects = 5;
        constexpr time_t TimeoutSeconds = 60;

        struct Url
        {
            std::string origin;  // https://хост[:порт]
            std::string path;    // путь вместе с параметрами запроса
        };

        bool SplitUrl(const std::string& url, Url& result)
        {
            if (!url.starts_with(Scheme))
                return false;

            const std::size_t slash = url.find('/', Scheme.size());
            result.origin = url.substr(0, slash);
            result.path = slash == std::string::npos ? "/" : url.substr(slash);
            return result.origin.size() > Scheme.size();
        }

        void Configure(httplib::Client& client)
        {
            client.set_connection_timeout(TimeoutSeconds);
            client.set_read_timeout(TimeoutSeconds);
            client.set_write_timeout(TimeoutSeconds);
            // Перенаправления обрабатываются вручную: разрешён только https.
            client.set_follow_location(false);
            // Адрес уже закодирован: повторное кодирование испортит подписанные ссылки.
            client.set_path_encode(false);

#ifndef _WIN32
            // Каталог сертификатов локально собранной OpenSSL пуст, поэтому
            // системные пути задаются явно. В Windows httplib сам читает
            // системное хранилище.
            std::error_code ec;
            if (fs::is_regular_file("/etc/ssl/certs/ca-certificates.crt", ec))
                client.set_ca_cert_path("/etc/ssl/certs/ca-certificates.crt");
            else if (fs::is_directory("/etc/ssl/certs", ec))
                client.set_ca_cert_path("", "/etc/ssl/certs");
#endif
        }

        // Один запрос. Тело ответа 200 записывается в file. Для перенаправления
        // в location попадает новый адрес, а файл не создаётся.
        bool Fetch(const Url& url, const fs::path& file, const volatile std::sig_atomic_t& stop,
                   std::string& location, std::string& error)
        {
            httplib::Client client(url.origin);
            if (!client.is_valid())
            {
                error = "некорректный адрес " + url.origin;
                return false;
            }
            Configure(client);

            std::ofstream stream;
            std::uint64_t size = 0;      // Content-Length
            std::uint64_t total = 0;     // получено байт
            std::uint64_t reported = 0;  // последний выведенный десяток процентов

            const auto onResponse = [&](const httplib::Response& response)
            {
                if (response.status == 301 || response.status == 302 || response.status == 303
                    || response.status == 307 || response.status == 308)
                {
                    location = response.get_header_value("Location");
                    if (location.empty())
                        error = "сервер не сообщил адрес перенаправления";
                    return false;
                }
                if (response.status != 200)
                {
                    error = "сервер вернул код " + std::to_string(response.status);
                    return false;
                }

                size = response.get_header_value_u64("Content-Length");
                if (size == 0)
                {
                    error = "сервер не сообщил размер файла";
                    return false;
                }

                stream.open(file, std::ios::binary | std::ios::trunc);
                if (!stream)
                {
                    error = "не удалось создать файл";
                    return false;
                }
                return true;
            };

            const auto onData = [&](const char* data, std::size_t length)
            {
                if (stop != 0)
                    return false;

                stream.write(data, static_cast<std::streamsize>(length));
                if (!stream)
                    return false;
                total += length;

                const std::uint64_t percent = total * 100 / size;
                if (percent / 10 > reported)
                {
                    reported = percent / 10;
                    UC_LOG_INFO(LogCategory::Extractor, "Загружено: {}%", reported * 10);
                }
                return true;
            };

            const httplib::Result result = client.Get(
                url.path, httplib::Headers{{"User-Agent", "UnrealCore-Extractor"}},
                onResponse, onData);

            // Перенаправление или отказ: onResponse сам прервал запрос.
            if (!location.empty())
                return true;
            if (!error.empty())
                return false;

            const bool opened = stream.is_open();
            if (opened)
                stream.close();

            if (stop != 0)
                error = "загрузка прервана пользователем";
            else if (opened && !stream)
                error = "ошибка записи на диск";
            else if (!result)
                error = "ошибка запроса к " + url.origin + ": " + httplib::to_string(result.error());
            else if (total != size)
                error = "соединение разорвано до окончания загрузки";

            return error.empty();
        }
    }

    bool DownloadFile(const std::string& url, const fs::path& target,
                      const volatile std::sig_atomic_t& stop, std::string& error)
    {
        error.clear();

        fs::path temporary = target;
        temporary += ".part";

        std::string current = url;
        for (int redirect = 0; redirect <= MaxRedirects; ++redirect)
        {
            Url parts;
            if (!SplitUrl(current, parts))
            {
                error = "поддерживаются только адреса https://";
                return false;
            }

            std::string location;
            std::error_code ec;
            if (!Fetch(parts, temporary, stop, location, error))
            {
                fs::remove(temporary, ec);
                return false;
            }

            if (!location.empty())
            {
                // "/путь" относится к тому же серверу, "//сервер/путь" — к другому.
                if (location.starts_with("//"))
                    current = "https:" + location;
                else if (location.starts_with('/'))
                    current = parts.origin + location;
                else
                    current = location;
                continue;
            }

            fs::rename(temporary, target, ec);
            if (!ec)
                return true;

            error = "не удалось переименовать временный файл: " + ec.message();
            fs::remove(temporary, ec);
            return false;
        }

        error = "слишком много перенаправлений";
        return false;
    }
}
