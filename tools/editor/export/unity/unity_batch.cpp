#include "unity_batch.h"

#include "whiteout/flakes/util/path_utf8.h"

#include <cctype>
#include <fstream>
#include <set>

namespace whiteout::flakes::tools::unity_export {

namespace {

std::string Lower(std::string s) {
    for (char& c : s)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::string Trimmed(const std::string& s) {
    const auto space = [](char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; };
    std::size_t from = 0, to = s.size();
    while (from < to && space(s[from]))
        ++from;
    while (to > from && space(s[to - 1]))
        --to;
    return s.substr(from, to - from);
}

} // namespace

std::vector<std::filesystem::path> ReadUnityExportList(const std::filesystem::path& list, std::string& error) {
    std::vector<std::filesystem::path> models;
    std::ifstream in(list, std::ios::binary);
    if (!in) {
        error = "cannot read the list " + io::PathToUtf8(list);
        return models;
    }
    const std::filesystem::path base = list.parent_path();
    std::string line;
    bool first = true;
    while (std::getline(in, line)) {
        // A UTF-8 byte order mark before the first path.
        if (first && line.rfind("\xEF\xBB\xBF", 0) == 0)
            line.erase(0, 3);
        first = false;
        const std::string path = Trimmed(line);
        if (path.empty() || path[0] == '#')
            continue;
        std::filesystem::path model = io::FsPathFromUtf8(path);
        models.push_back(model.is_relative() ? base / model : model);
    }
    return models;
}

std::vector<std::filesystem::path> UnityBatchFolders(const std::filesystem::path& dir,
                                                     const std::vector<std::filesystem::path>& models) {
    std::vector<std::filesystem::path> folders;
    if (models.size() <= 1) {
        folders.assign(models.size(), dir);
        return folders;
    }
    std::set<std::string> taken;
    for (const std::filesystem::path& model : models) {
        std::string stem = io::PathToUtf8(model.stem());
        if (stem.empty())
            stem = "model";
        std::string name = stem;
        for (int n = 2; taken.count(Lower(name)); ++n)
            name = stem + "_" + std::to_string(n);
        taken.insert(Lower(name));
        folders.push_back(dir / io::FsPathFromUtf8(name));
    }
    return folders;
}

std::string UnityBatchSummary(int exported, int failed) {
    return "[unity] " + std::to_string(exported) + " exported, " + std::to_string(failed) + " failed";
}

} // namespace whiteout::flakes::tools::unity_export
