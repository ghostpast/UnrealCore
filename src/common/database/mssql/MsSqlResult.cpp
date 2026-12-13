/*
* Copyright (C) 2026 Unreal Core
* Условия использования указаны в файле LICENSE.md в корне проекта.
*/

#include "MsSqlResult.h"

#include <cctype>
#include <charconv>
#include <string_view>
#include <system_error>
#include <utility>

namespace UnrealCore::Database
{
    namespace
    {
        std::string_view TrimSpaces(std::string_view text) noexcept
        {
            while (!text.empty() && std::isspace(static_cast<unsigned char>(text.front())) != 0)
                text.remove_prefix(1);

            while (!text.empty() && std::isspace(static_cast<unsigned char>(text.back())) != 0)
                text.remove_suffix(1);

            return text;
        }

        template <typename T>
        T ParseNumber(const std::string* value)
        {
            if (value == nullptr)
                return T{};

            std::string_view text = TrimSpaces(*value);

            // std::from_chars не принимает ведущий '+'.
            if (!text.empty() && text.front() == '+')
                text.remove_prefix(1);

            T parsed{};
            const auto [ptr, ec] = std::from_chars(text.data(), text.data() + text.size(), parsed);

            if (ec == std::errc{})
                return parsed;

            return T{};
        }

        bool EqualsIgnoreCase(std::string_view left, std::string_view right) noexcept
        {
            if (left.size() != right.size())
                return false;

            for (std::size_t i = 0; i < left.size(); ++i)
            {
                const auto a = std::tolower(static_cast<unsigned char>(left[i]));
                const auto b = std::tolower(static_cast<unsigned char>(right[i]));

                if (a != b)
                    return false;
            }

            return true;
        }
    }

    MsSqlResult::MsSqlResult(std::uint32_t columnCount) noexcept
        : _columnCount(columnCount)
    {
    }

    void MsSqlResult::AppendRow(std::vector<Cell> row)
    {
        row.resize(_columnCount);

        _cells.insert(_cells.end(),
            std::make_move_iterator(row.begin()),
            std::make_move_iterator(row.end()));

        ++_rowCount;
    }

    bool MsSqlResult::Next()
    {
        if (_cursor >= _rowCount)
            return false;

        ++_cursor;
        return true;
    }

    std::uint32_t MsSqlResult::GetColumnCount() const
    {
        return _columnCount;
    }

    const std::string* MsSqlResult::GetRawValue(std::uint32_t columnIndex) const
    {
        if (_cursor == 0 || _cursor > _rowCount || columnIndex >= _columnCount)
            return nullptr;

        const std::size_t index = (_cursor - 1) * _columnCount + columnIndex;

        const Cell& cell = _cells[index];
        return cell.has_value() ? &*cell : nullptr;
    }

    bool MsSqlResult::IsNull(std::uint32_t columnIndex) const
    {
        return GetRawValue(columnIndex) == nullptr;
    }

    std::string MsSqlResult::GetString(std::uint32_t columnIndex) const
    {
        const std::string* value = GetRawValue(columnIndex);
        return value != nullptr ? *value : std::string{};
    }

    std::int32_t MsSqlResult::GetInt32(std::uint32_t columnIndex) const
    {
        return ParseNumber<std::int32_t>(GetRawValue(columnIndex));
    }

    std::int64_t MsSqlResult::GetInt64(std::uint32_t columnIndex) const
    {
        return ParseNumber<std::int64_t>(GetRawValue(columnIndex));
    }

    std::uint32_t MsSqlResult::GetUInt32(std::uint32_t columnIndex) const
    {
        return ParseNumber<std::uint32_t>(GetRawValue(columnIndex));
    }

    std::uint64_t MsSqlResult::GetUInt64(std::uint32_t columnIndex) const
    {
        return ParseNumber<std::uint64_t>(GetRawValue(columnIndex));
    }

    float MsSqlResult::GetFloat(std::uint32_t columnIndex) const
    {
        return ParseNumber<float>(GetRawValue(columnIndex));
    }

    double MsSqlResult::GetDouble(std::uint32_t columnIndex) const
    {
        return ParseNumber<double>(GetRawValue(columnIndex));
    }

    bool MsSqlResult::GetBool(std::uint32_t columnIndex) const
    {
        const std::string* value = GetRawValue(columnIndex);
        if (value == nullptr)
            return false;

        const std::string_view text = TrimSpaces(*value);

        // Тип bit приходит как "1" / "0".
        if (EqualsIgnoreCase(text, "true"))
            return true;

        if (EqualsIgnoreCase(text, "false"))
            return false;

        return ParseNumber<double>(value) != 0.0;
    }
}
