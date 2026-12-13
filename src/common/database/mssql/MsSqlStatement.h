/*
* Copyright (C) 2026 Unreal Core
* Условия использования указаны в файле LICENSE.md в корне проекта.
*/

#pragma once

#include "../IDatabaseStatement.h"
#include "MsSqlSession.h"

#include <cstring>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace UnrealCore::Database
{
    // Параметризированный запрос MS SQL Server.
    // Плейсхолдеры в тексте запроса — '?', индексация параметров — с нуля.
    // CT-Library не поддерживает серверную подготовку запросов с типизированными параметрами,
    // поэтому каждый вызов Execute/ExecuteQuery отправляется через sp_executesql:
    // SQL Server кэширует план выполнения так же, как для prepared statement.
    class MsSqlStatement final : public IDatabaseStatement
    {
    public:
        MsSqlStatement(std::weak_ptr<MsSqlSession> session, std::string query);
        ~MsSqlStatement() override = default;

        MsSqlStatement(const MsSqlStatement&) = delete;
        MsSqlStatement& operator=(const MsSqlStatement&) = delete;

        // Разбирает текст запроса и выделяет слоты под параметры.
        // Вызывается владельцем сразу после создания.
        bool Prepare();

        void BindNull(std::uint32_t paramIndex) override;
        void BindString(std::uint32_t paramIndex, const std::string& value) override;
        void BindInt32(std::uint32_t paramIndex, std::int32_t value) override;
        void BindInt64(std::uint32_t paramIndex, std::int64_t value) override;
        void BindUInt32(std::uint32_t paramIndex, std::uint32_t value) override;
        void BindUInt64(std::uint32_t paramIndex, std::uint64_t value) override;
        void BindFloat(std::uint32_t paramIndex, float value) override;
        void BindDouble(std::uint32_t paramIndex, double value) override;
        void BindBool(std::uint32_t paramIndex, bool value) override;

        std::uint64_t Execute() override;
        std::unique_ptr<IDatabaseResult> ExecuteQuery() override;

        const std::string& GetLastError() const noexcept { return _lastError; }

    private:
        // Количество плейсхолдеров '?' вне строковых литералов, идентификаторов и комментариев
        // (по тем же правилам, что и в FreeTDS).
        static std::size_t CountPlaceholders(std::string_view query) noexcept;

        void EnsureCapacity(std::uint32_t paramIndex);
        void SetValue(std::uint32_t paramIndex, CS_INT dataType, std::string data);

        template <typename T>
        void SetBinary(std::uint32_t paramIndex, CS_INT dataType, T value)
        {
            std::string data(sizeof(T), '\0');
            std::memcpy(data.data(), &value, sizeof(T));
            SetValue(paramIndex, dataType, std::move(data));
        }

        // Проверяет готовность к выполнению; возвращает nullptr с заполненным _lastError при ошибке.
        std::shared_ptr<MsSqlSession> AcquireSession();

        MsSqlExecution Run(bool captureRows);

        std::weak_ptr<MsSqlSession> _session;
        std::string _query;
        std::size_t _placeholderCount{0};
        bool _prepared{false};

        std::vector<MsSqlParameter> _parameters;
        std::string _lastError;
    };
}
