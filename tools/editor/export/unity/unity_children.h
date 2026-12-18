#pragma once

// ============================================================================
// The child packages of a Unity export (stage 4, R26): each model a model emitter
// or an event spawns is written once next to the root as <root>_Child_<key>.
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

/// One model however its path is spelled: case ignored, `/` read as `\`, and
/// `.mdl` and `.mdx` the same model (the viewer reads the one the game holds).
std::string ChildIdentity(std::string_view source);

/// The folder and file stem of @p source's package: its file name without the
/// extension, anything but letters, digits, `_`, `-` and `.` as `_`; `_2`, `_3`,
/// ... after one already in @p taken (case ignored). Adds it to @p taken.
std::string ChildKey(std::string_view source, std::set<std::string>& taken);

/// The model at @p source, read through @p provider and parsed as MDX or MDL by
/// what it is; a `.mdl` path the provider lacks is tried as `.mdx` and the other
/// way round. Empty with @p error set when neither reads or parses.
std::optional<mdx::Model> ReadChildModel(io::IContentProvider& provider, const std::string& source,
                                         std::string& error);

} // namespace whiteout::flakes::tools::unity_export
