#include "unity_children.h"

#include "whiteout/flakes/content_provider.h"

#include <whiteout/models/mdx/parser.h>

#include <cctype>
#include <span>

namespace whiteout::flakes::tools::unity_export {

namespace {

std::string Lower(std::string_view s) {
    std::string out(s);
    for (char& c : out)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

/// The extension of @p path, lower case with its dot; empty for none.
std::string ExtensionOf(std::string_view path) {
    const usize slash = path.find_last_of("\\/");
    const usize dot = path.rfind('.');
    if (dot == std::string_view::npos || (slash != std::string_view::npos && dot < slash))
        return {};
    return Lower(path.substr(dot));
}

} // namespace

std::string ChildIdentity(std::string_view source) {
    std::string out = Lower(source);
    for (char& c : out)
        if (c == '/')
            c = '\\';
    if (ExtensionOf(out) == ".mdl")
        out.back() = 'x';
    return out;
}

std::string ChildKey(std::string_view source, std::set<std::string>& taken) {
    const usize slash = source.find_last_of("\\/");
    std::string_view name = slash == std::string_view::npos ? source : source.substr(slash + 1);
    if (const usize dot = name.rfind('.'); dot != std::string_view::npos && dot > 0)
        name = name.substr(0, dot);
    std::string stem;
    for (char c : name) {
        const bool keep = std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '-' || c == '.';
        stem += keep ? c : '_';
    }
    if (stem.empty() || stem == "." || stem == "..")
        stem = "child";
    std::string key = stem;
    for (int n = 2; taken.count(Lower(key)); ++n)
        key = stem + "_" + std::to_string(n);
    taken.insert(Lower(key));
    return key;
}

std::string RelativePackagePath(const std::string& key, bool fromRoot) {
    return (fromRoot ? std::string(kChildFolder) + "/" : std::string("../")) + key + "/" + key + ".wc3fx";
}

std::optional<mdx::Model> ReadChildModel(io::IContentProvider& provider, const std::string& source,
                                         std::string& error) {
    std::vector<std::string> tries{source};
    const std::string ext = ExtensionOf(source);
    if (ext == ".mdl" || ext == ".mdx")
        tries.push_back(source.substr(0, source.size() - 4) + (ext == ".mdl" ? ".mdx" : ".mdl"));
    for (const std::string& path : tries) {
        std::string actualExt;
        std::optional<std::vector<u8>> bytes = provider.ReadFile(path, &actualExt);
        if (!bytes || bytes->empty())
            continue;
        const std::string format = actualExt.empty() ? ExtensionOf(path) : Lower(actualExt);
        try {
            mdx::Parser parser;
            return parser.parse(std::span<const u8>(bytes->data(), bytes->size()),
                                format == ".mdl" ? mdx::MDLXFormat::MDL : mdx::MDLXFormat::MDX);
        } catch (const std::exception& e) {
            error = std::string("did not parse: ") + e.what();
            return std::nullopt;
        }
    }
    error = "not found";
    return std::nullopt;
}

} // namespace whiteout::flakes::tools::unity_export
