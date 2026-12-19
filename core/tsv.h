// NV Destruction: tab-separated tables (plugin/data). Lines starting with # are notes; the first other line names the
// columns.
#pragma once
#include <cstdio>
#include <string>
#include <vector>

namespace nvd {

struct Table
{
    std::vector<std::string> cols;
    std::vector<std::vector<std::string>> rows;
    std::string Get(const std::vector<std::string>& r, const char* col) const
    {
        for (size_t i = 0; i < cols.size(); ++i)
            if (cols[i] == col)
                return i < r.size() ? r[i] : std::string();
        return std::string();
    }
};

inline std::vector<std::string> SplitTabs(const std::string& line)
{
    std::vector<std::string> out(1);
    for (char c : line)
    {
        if (c == '\t')
            out.emplace_back();
        else if (c != '\r' && c != '\n')
            out.back() += c;
    }
    return out;
}

inline Table ReadTsv(const std::string& path)
{
    Table t;
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f)
        return t;
    char buf[4096];
    while (std::fgets(buf, sizeof buf, f))
    {
        std::string line(buf);
        if (line.empty() || line[0] == '#' || line == "\n" || line == "\r\n")
            continue;
        if (t.cols.empty())
            t.cols = SplitTabs(line);
        else
            t.rows.push_back(SplitTabs(line));
    }
    std::fclose(f);
    return t;
}

}  // namespace nvd
