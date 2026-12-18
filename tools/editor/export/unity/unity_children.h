#pragma once

// ============================================================================
// The child packages of a Unity export (stage 4, R26): each model a PE1 emitter
// or an SPN event spawns is written once, as a package of its own in
// `children/<Key>/` of the root package, and named by its path relative to the
// package that spawns it.
// ============================================================================

#include <whiteout/flakes/types.h>

#include <optional>
#include <set>
#include <string>

namespace whiteout::mdx {
struct Model;
}
namespace whiteout::flakes::io {
class IContentProvider;
}

namespace whiteout::flakes::tools::unity_export {

/// The folder of the children inside the root package.
inline constexpr const char* kChildFolder = "children";

/// One model however its path is spelled: case ignored, `/` read as `\`, and
/// `.mdl` and `.mdx` the same model (the viewer reads the one the game holds).
std::string ChildIdentity(std::string_view source);

/// The folder and file stem of @p source's package: its file name without the
/// extension, anything but letters, digits, `_`, `-` and `.` as `_`; `_2`, `_3`,
/// ... after one already in @p taken (case ignored). Adds it to @p taken.
std::string ChildKey(std::string_view source, std::set<std::string>& taken);

/// The child package @p key as the package that spawns it names it: from the root
/// `children/<key>/<key>.wc3fx`, from another child `../<key>/<key>.wc3fx`.
std::string RelativePackagePath(const std::string& key, bool fromRoot);

/// The model at @p source, read through @p provider and parsed as MDX or MDL by
/// what it is; a `.mdl` path the provider lacks is tried as `.mdx` and the other
/// way round. Empty with @p error set when neither reads or parses.
std::optional<mdx::Model> ReadChildModel(io::IContentProvider& provider, const std::string& source,
                                         std::string& error);

} // namespace whiteout::flakes::tools::unity_export
