#pragma once

#include <algorithm>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace BeatDropHelp
{
    struct Entry { std::wstring key, description; };
    struct Section { std::wstring title; std::vector<Entry> entries; };
    struct Line { std::wstring key, description; };
    struct Page
    {
        size_t section, firstEntry;
        int keyOffset, descriptionOffset;
        std::vector<Line> lines;
    };

    inline std::wstring_view Trim(std::wstring_view text)
    {
        const auto first = text.find_first_not_of(L" \t\r");
        if (first == text.npos) return {};
        return text.substr(first, text.find_last_not_of(L" \t\r") - first + 1);
    }

    inline std::vector<Section> Parse(std::wstring_view text)
    {
        std::vector<Section> sections;
        while (!text.empty())
        {
            const auto newline = text.find(L'\n');
            auto line = Trim(text.substr(0, newline));
            text = newline == text.npos ? std::wstring_view{} : text.substr(newline + 1);
            if (line.empty() || line.substr(0, 3) == L"---") continue;
            if (line.back() == L':')
            {
                line.remove_suffix(1);
                sections.push_back({std::wstring(line), {}});
                continue;
            }
            if (sections.empty()) sections.push_back({L"Shortcuts", {}});
            const auto split = line.find(L"  ");
            if (split == line.npos) sections.back().entries.push_back({{}, std::wstring(line)});
            else sections.back().entries.push_back({
                std::wstring(Trim(line.substr(0, split))), std::wstring(Trim(line.substr(split)))});
        }
        return sections;
    }

    template<class Measure>
    std::vector<std::wstring> Wrap(std::wstring_view text, int width, const Measure& measure)
    {
        std::vector<std::wstring> lines;
        text = Trim(text);
        while (!text.empty())
        {
            size_t left = 1, right = text.size(), end = 0;
            while (left <= right)
            {
                const auto mid = left + (right - left) / 2;
                if (measure(text.substr(0, mid)) <= width)
                {
                    end = mid;
                    left = mid + 1;
                }
                else right = mid - 1;
            }
            end = (std::max)(end, size_t{1});
            if (end < text.size() && text[end] != L' ')
            {
                const auto space = text.rfind(L' ', end - 1);
                if (space != text.npos) end = space;
            }
            lines.emplace_back(Trim(text.substr(0, end)));
            text = Trim(text.substr(end));
        }
        return lines;
    }

    template<class Measure>
    std::vector<Page> Paginate(const std::vector<Section>& sections, int width, size_t rows,
        int columnGap, const Measure& measure)
    {
        std::vector<Page> pages;
        if (width <= 0 || !rows) return pages;

        const int indent = measure(L"  ");
        const int keyOffset = width - indent >= measure(L"000000000000") ? indent : 0;
        int widestKey = 0;
        for (const auto& section : sections)
            for (const auto& entry : section.entries)
                widestKey = (std::max)(widestKey, measure(entry.key));
        const int columnOffset = keyOffset + widestKey + columnGap;
        const bool columns = widestKey > 0 && width - columnOffset >= measure(L"000000000000");
        const int descriptionOffset = columns ? columnOffset : keyOffset;

        for (size_t section = 0; section < sections.size(); ++section)
        {
            const auto& entries = sections[section].entries;
            for (size_t entry = 0; entry < entries.size(); ++entry)
            {
                std::vector<Line> lines;
                const auto& item = entries[entry];
                if (columns && !item.key.empty()) lines.push_back({item.key, {}});
                else
                    for (auto& key : Wrap(item.key, width - keyOffset, measure)) lines.push_back({std::move(key), {}});
                for (auto& description : Wrap(item.description, width - descriptionOffset, measure))
                {
                    if (columns && lines.size() == 1 && !lines.front().key.empty() && lines.front().description.empty())
                        lines.front().description = std::move(description);
                    else lines.push_back({{}, std::move(description)});
                }
                if (lines.empty()) continue;

                if (pages.empty() || pages.back().section != section ||
                    rows - pages.back().lines.size() < lines.size())
                    pages.push_back({section, entry, keyOffset, descriptionOffset, {}});
                for (auto& line : lines)
                {
                    if (pages.back().lines.size() == rows)
                        pages.push_back({section, entry, keyOffset, descriptionOffset, {}});
                    pages.back().lines.push_back(std::move(line));
                }
            }
        }
        return pages;
    }
}
