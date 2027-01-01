/*
* Copyright (C) 2026 Unreal Core
* Условия использования указаны в файле LICENSE.md в корне проекта.
*/

#pragma once

#include <csignal>
#include <filesystem>
#include <string>

namespace UnrealCore::Extractor
{
    // Скачивает файл по адресу https://... в target (с учётом перенаправлений).
    // Данные пишутся в <target>.part и переименовываются только после полной
    // загрузки. Ненулевое значение stop прерывает загрузку.
    // При неудаче возвращает false и описание причины в error.
    [[nodiscard]] bool DownloadFile(const std::string& url, const std::filesystem::path& target,
                                    const volatile std::sig_atomic_t& stop, std::string& error);
}
