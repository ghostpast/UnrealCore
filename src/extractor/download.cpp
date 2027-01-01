/*
* Copyright (C) 2026 Unreal Core
* Условия использования указаны в файле LICENSE.md в корне проекта.
*/

// Минимальный HTTPS-клиент на OpenSSL: только GET файла. Используется HTTP/1.0,
// поэтому сервер не применяет chunked-кодирование.

#include "download.h"

#include "logging/Log.h"
#include "logging/LogCategory.h"

#ifdef _WIN32
#include <winsock2.h>
#else
#include <sys/socket.h>
#include <sys/time.h>
#endif

#include <openssl/bio.h>
#include <openssl/err.h>
#include <openssl/ssl.h>
#include <openssl/x509_vfy.h>

#include <algorithm>
#include <array>
#include <charconv>
#include <cstdint>
#include <fstream>
#include <memory>
#include <string_view>
#include <system_error>

namespace UnrealCore::Extractor
{
    namespace
    {
        namespace fs = std::filesystem;
        namespace LogCategory = UnrealCore::Logging::LogCategory;

        constexpr int MaxRedirects = 5;
        constexpr int TimeoutSeconds = 60;
        constexpr std::size_t MaxHeaderSize = 64 * 1024;

        struct ContextDeleter
        {
            void operator()(SSL_CTX* context) const { SSL_CTX_free(context); }
        };

        struct BioDeleter
        {
            void operator()(BIO* bio) const { BIO_free_all(bio); }
        };

        using ContextPtr = std::unique_ptr<SSL_CTX, ContextDeleter>;
        using BioPtr = std::unique_ptr<BIO, BioDeleter>;

        struct Response
        {
            int status = 0;
            std::string location;             // заголовок Location
            std::uint64_t contentLength = 0;  // заголовок Content-Length
            bool hasContentLength = false;
        };

        std::string LastTlsError()
        {
            const unsigned long code = ERR_get_error();
            if (code == 0)
                return "нет подробностей";

            std::array<char, 256> text{};
            ERR_error_string_n(code, text.data(), text.size());
            return text.data();
        }

        // Доверенные корневые сертификаты берутся из системы: собственный каталог
        // сертификатов локально собранной OpenSSL пуст.
        ContextPtr CreateContext(std::string& error)
        {
            ContextPtr context(SSL_CTX_new(TLS_client_method()));
            if (!context)
            {
                error = "не удалось создать контекст TLS: " + LastTlsError();
                return nullptr;
            }

            SSL_CTX_set_verify(context.get(), SSL_VERIFY_PEER, nullptr);

#ifdef _WIN32
            const bool loaded = SSL_CTX_load_verify_store(context.get(), "org.openssl.winstore:") == 1;
#else
            const bool loadedFile =
                SSL_CTX_load_verify_file(context.get(), "/etc/ssl/certs/ca-certificates.crt") == 1;
            const bool loadedDirectory =
                SSL_CTX_load_verify_dir(context.get(), "/etc/ssl/certs") == 1;
            const bool loaded = loadedFile || loadedDirectory;
#endif
            if (!loaded)
            {
                error = "не удалось загрузить системные сертификаты: " + LastTlsError();
                return nullptr;
            }
            return context;
        }

        // Ограничивает ожидание данных, чтобы обрыв связи не подвешивал программу.
        void SetSocketTimeout(BIO* bio)
        {
            int descriptor = -1;
            if (BIO_get_fd(bio, &descriptor) < 0 || descriptor < 0)
                return;

#ifdef _WIN32
            const DWORD timeout = TimeoutSeconds * 1000;
            const auto socket = static_cast<SOCKET>(descriptor);
            const char* value = reinterpret_cast<const char*>(&timeout);
#else
            const timeval timeout{TimeoutSeconds, 0};
            const int socket = descriptor;
            const void* value = &timeout;
#endif
            setsockopt(socket, SOL_SOCKET, SO_RCVTIMEO, value, sizeof(timeout));
            setsockopt(socket, SOL_SOCKET, SO_SNDTIMEO, value, sizeof(timeout));
        }

        std::string ToLower(std::string_view text)
        {
            std::string result(text);
            for (char& symbol : result)
            {
                if (symbol >= 'A' && symbol <= 'Z')
                    symbol = static_cast<char>(symbol - 'A' + 'a');
            }
            return result;
        }

        bool ParseResponse(std::string_view headers, Response& response)
        {
            // Строка состояния: "HTTP/1.1 200 OK".
            const std::size_t space = headers.find(' ');
            if (!headers.starts_with("HTTP/") || space == std::string_view::npos
                || space + 4 > headers.size())
                return false;

            const char* status = headers.data() + space + 1;
            if (std::from_chars(status, status + 3, response.status).ec != std::errc{})
                return false;

            std::size_t position = headers.find("\r\n");
            while (position != std::string_view::npos && position + 2 < headers.size())
            {
                position += 2;
                const std::size_t end = headers.find("\r\n", position);
                const std::string_view line = headers.substr(position, end - position);
                position = end;

                const std::size_t colon = line.find(':');
                if (colon == std::string_view::npos)
                    continue;

                const std::string name = ToLower(line.substr(0, colon));
                std::string_view value = line.substr(colon + 1);
                while (!value.empty() && value.front() == ' ')
                    value.remove_prefix(1);

                if (name == "location")
                {
                    response.location = std::string(value);
                }
                else if (name == "content-length")
                {
                    response.hasContentLength =
                        std::from_chars(value.data(), value.data() + value.size(),
                                        response.contentLength).ec == std::errc{};
                }
            }
            return true;
        }

        // Выполняет запрос и читает заголовки. В body — уже прочитанное начало тела.
        BioPtr SendRequest(SSL_CTX* context, const std::string& url, Response& response,
                           std::string& body, std::string& error)
        {
            constexpr std::string_view scheme = "https://";
            if (!url.starts_with(scheme))
            {
                error = "поддерживаются только адреса https://";
                return nullptr;
            }

            const std::size_t slash = url.find('/', scheme.size());
            const std::string host = url.substr(
                scheme.size(), slash == std::string::npos ? std::string::npos : slash - scheme.size());
            const std::string path = slash == std::string::npos ? "/" : url.substr(slash);
            const std::string address = host.find(':') == std::string::npos ? host + ":443" : host;
            const std::string hostName = host.substr(0, host.find(':'));

            BioPtr bio(BIO_new_ssl_connect(context));
            if (!bio)
            {
                error = "не удалось создать соединение: " + LastTlsError();
                return nullptr;
            }

            SSL* ssl = nullptr;
            BIO_get_ssl(bio.get(), &ssl);
            if (ssl == nullptr
                || SSL_set_tlsext_host_name(ssl, hostName.c_str()) != 1
                || X509_VERIFY_PARAM_set1_host(SSL_get0_param(ssl), hostName.c_str(), 0) != 1)
            {
                error = "не удалось настроить TLS: " + LastTlsError();
                return nullptr;
            }

            BIO_set_conn_hostname(bio.get(), address.c_str());
            if (BIO_do_connect(bio.get()) != 1)
            {
                error = "не удалось подключиться к " + hostName + ": " + LastTlsError();
                return nullptr;
            }
            SetSocketTimeout(bio.get());

            const std::string request = "GET " + path + " HTTP/1.0\r\nHost: " + host
                + "\r\nUser-Agent: UnrealCore-Extractor\r\nConnection: close\r\n\r\n";
            if (BIO_write(bio.get(), request.data(), static_cast<int>(request.size()))
                != static_cast<int>(request.size()))
            {
                error = "не удалось отправить запрос: " + LastTlsError();
                return nullptr;
            }

            std::string data;
            std::array<char, 4096> chunk{};
            std::size_t end = std::string::npos;
            while ((end = data.find("\r\n\r\n")) == std::string::npos)
            {
                const int read = BIO_read(bio.get(), chunk.data(), static_cast<int>(chunk.size()));
                if (read <= 0 || data.size() > MaxHeaderSize)
                {
                    error = "не получен ответ сервера " + hostName;
                    return nullptr;
                }
                data.append(chunk.data(), static_cast<std::size_t>(read));
            }

            if (!ParseResponse(std::string_view(data).substr(0, end), response))
            {
                error = "некорректный ответ сервера " + hostName;
                return nullptr;
            }

            body = data.substr(end + 4);
            return bio;
        }

        // Записывает тело ответа в файл и проверяет, что получены все байты.
        bool ReceiveBody(BIO* bio, const Response& response, const std::string& head,
                         const fs::path& file, const volatile std::sig_atomic_t& stop,
                         std::string& error)
        {
            std::ofstream stream(file, std::ios::binary | std::ios::trunc);
            if (!stream)
            {
                error = "не удалось создать файл";
                return false;
            }

            const std::uint64_t size = response.contentLength;
            std::uint64_t total = std::min<std::uint64_t>(head.size(), size);
            stream.write(head.data(), static_cast<std::streamsize>(total));

            std::array<char, 64 * 1024> chunk{};
            std::uint64_t reported = 0;  // последний выведенный десяток процентов
            while (total < size && stop == 0 && stream)
            {
                const int read = BIO_read(bio, chunk.data(), static_cast<int>(chunk.size()));
                if (read <= 0)
                    break;

                const std::uint64_t useful =
                    std::min<std::uint64_t>(static_cast<std::uint64_t>(read), size - total);
                stream.write(chunk.data(), static_cast<std::streamsize>(useful));
                total += useful;

                const std::uint64_t percent = total * 100 / size;
                if (percent / 10 > reported)
                {
                    reported = percent / 10;
                    UC_LOG_INFO(LogCategory::Extractor, "Загружено: {}%", reported * 10);
                }
            }

            stream.close();
            if (stop != 0)
                error = "загрузка прервана пользователем";
            else if (!stream)
                error = "ошибка записи на диск";
            else if (total != size)
                error = "соединение разорвано до окончания загрузки";

            return error.empty();
        }
    }

    bool DownloadFile(const std::string& url, const fs::path& target,
                      const volatile std::sig_atomic_t& stop, std::string& error)
    {
        error.clear();

        const ContextPtr context = CreateContext(error);
        if (!context)
            return false;

        std::string current = url;
        for (int redirect = 0; redirect <= MaxRedirects; ++redirect)
        {
            Response response;
            std::string head;
            const BioPtr bio = SendRequest(context.get(), current, response, head, error);
            if (!bio)
                return false;

            if (response.status == 301 || response.status == 302 || response.status == 303
                || response.status == 307 || response.status == 308)
            {
                if (response.location.starts_with('/'))
                {
                    const std::size_t slash = current.find('/', std::string_view("https://").size());
                    current = current.substr(0, slash) + response.location;
                }
                else
                {
                    current = response.location;
                }
                continue;
            }

            if (response.status != 200)
            {
                error = "сервер вернул код " + std::to_string(response.status);
                return false;
            }
            if (!response.hasContentLength || response.contentLength == 0)
            {
                error = "сервер не сообщил размер файла";
                return false;
            }

            fs::path temporary = target;
            temporary += ".part";

            std::error_code ec;
            if (ReceiveBody(bio.get(), response, head, temporary, stop, error))
            {
                fs::rename(temporary, target, ec);
                if (!ec)
                    return true;
                error = "не удалось переименовать временный файл: " + ec.message();
            }

            fs::remove(temporary, ec);
            return false;
        }

        error = "слишком много перенаправлений";
        return false;
    }
}
