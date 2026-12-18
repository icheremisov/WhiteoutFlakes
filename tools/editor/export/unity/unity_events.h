#pragma once

// ============================================================================
// The event objects of a Unity export (stage 4, R27-R28): SPN / SPL / UBR / FPT /
// SND nodes as player signals. Each event's keys per exported clip, in ms from
// the clip's start, or on its global sequence; the player fires them with the
// viewer's arithmetic (`CrossedKeyCount`, renderer/effects/event_crossing.h).
// An SPN also names the model `Splats\SpawnData.slk` gives its id, which the
// export writes as a child package.
// ============================================================================

#include "../export_options.h"

#include <whiteout/flakes/types.h>
#include <whiteout/models/gltf/json.h>

#include <string>
#include <vector>

namespace whiteout::flakes::io {
class IContentProvider;
class MdxModelAdapter;
} // namespace whiteout::flakes::io

namespace whiteout::flakes::tools::unity_export {

struct UnityNodeTable;
class UnityReport;

struct UnityEvent {
    std::string name;  // the node's name, e.g. "SPNEBlood"
    std::string kind;  // SPN|SPL|UBR|FPT|SND|unknown
    std::string id;    // the row of its table, e.g. "EBlood"
    std::string node;  // the name in `UnityNodeTable`
    /// The global sequence the keys run on, -1 for the clip clock.
    i32 global = -1;
    /// One per clip `BakeSequences` writes, in its order: the keys in
    /// `[start, end]` of the clip, in ms from its start. Empty on a global clock.
    std::vector<std::vector<u32>> sequences;
    /// On a global clock: the keys in `[0, length - 1]`.
    std::vector<u32> globalKeys;
    std::string model; // SPN: the model its SpawnData row names (`.mdl` read as `.mdx`, as the viewer does)
    std::string child; // SPN: the child package, relative to this one; empty when none was written
};

/// One entry per `eventObjects` of the adapter's model, in order. @p provider
/// reads `Splats\SpawnData.slk` for the SPN models; null leaves them unresolved.
std::vector<UnityEvent> BuildEvents(const io::MdxModelAdapter& adapter, const UnityNodeTable& table,
                                    io::IContentProvider* provider, UnityReport& report,
                                    const UnityExportOptions& options = {});

/// The SPN model of each id in @p ids from the SpawnData.slk bytes @p slk, as
/// `io::LoadSpawnData` reads them: column 0 is the id, case ignored, and a
/// `.mdl` path names the `.mdx`. Empty for an id the table lacks.
std::vector<std::string> SpawnModels(const std::vector<u8>& slk, const std::vector<std::string>& ids);

::whiteout::models::gltf::json::Value EventsJson(const std::vector<UnityEvent>& events);

} // namespace whiteout::flakes::tools::unity_export
