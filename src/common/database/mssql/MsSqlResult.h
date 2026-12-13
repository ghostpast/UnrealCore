/*
* Copyright (C) 2026 Unreal Core
* Условия использования указаны в файле LICENSE.md в корне проекта.
*/

#pragma once

#include "../IDatabaseResult.h"

#include <cstddef>
#include <optional>
#include <string>
#include <vector>

namespace UnrealCore::Database
{
    // Полностью материализованный набор строк.
    // Данные считываются из CT-Library во время выполнения запроса и хранятся
    // в текстовом виде (UTF-8), поэтому результат не зависит от состояния соединения.
    class MsSqlResult final : public IDatabaseResult
    {
    public:
        // std::nullopt — значение NULL.
        using Cell = std::optional<std::string>;

        explicit MsSqlResult(std::uint32_t columnCount) noexcept;
        ~MsSqlResult() override = default;

        MsSqlResult(const MsSqlResult&) = delete;
        MsSqlResult& operator=(const MsSqlResult&) = delete;

        MsSqlResult(MsSqlResult&&) noexcept = default;
        MsSqlResult& operator=(MsSqlResult&&) noexcept = default;

        // Добавляет строку. Количество ячеек приводится к количеству колонок.
        void AppendRow(std::vector<Cell> row);

        std::size_t GetRowCount() const noexcept { return _rowCount; }

        bool Next() override;

        std::uint32_t GetColumnCount() const override;

        bool IsNull(std::uint32_t columnIndex) const override;

        std::string GetString(std::uint32_t columnIndex) const override;
        std::int32_t GetInt32(std::uint32_t columnIndex) const override;
        std::int64_t GetInt64(std::uint32_t columnIndex) const override;
        std::uint32_t GetUInt32(std::uint32_t columnIndex) const override;
        std::uint64_t GetUInt64(std::uint32_t columnIndex) const override;
        float GetFloat(std::uint32_t columnIndex) const override;
        double GetDouble(std::uint32_t columnIndex) const override;
        bool GetBool(std::uint32_t columnIndex) const override;

    private:
        // Возвращает nullptr, если строка/колонка вне диапазона или значение NULL.
        const std::string* GetRawValue(std::uint32_t columnIndex) const;

        std::uint32_t _columnCount{0};
        std::size_t _rowCount{0};

        // Номер следующей строки; текущая строка — _cursor - 1.
        std::size_t _cursor{0};

        // Ячейки построчно: индекс = row * _columnCount + column.
        std::vector<Cell> _cells;
    };
}
