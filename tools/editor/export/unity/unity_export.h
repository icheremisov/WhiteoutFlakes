#pragma once

// ============================================================================
// Export to Unity: a classic MDX as a package the wc3-effects Unity importer
// reads — `<stem>.fbx` (meshes, skin and nodes in bind pose, no animation),
// `<stem>.wc3fx` (JSON), `textures/*.png` and `report.txt`.
// ============================================================================

#include "../export_common.h"
#include "../export_options.h"

#include <filesystem>
#include <string>
#include <vector>

namespace whiteout::flakes::tools::unity_export {

struct UnityExportResult {
    bool ok = false;
    /// The package folder (`subject.outPath`).
    std::filesystem::path folder;
    /// What the package leaves out; the same lines are in `report.txt`.
    std::vector<std::string> report;
    /// The child packages written, `children/<Key>/` of the folder; a child before
    /// the one that spawns it.
    std::vector<std::filesystem::path> children;
    std::string error;
};

/// Writes the package into the folder `subject.outPath`, named after
/// `subject.modelName`. Re-exporting into the same folder replaces what an
/// earlier export wrote and touches nothing else.
UnityExportResult ExportModelAsUnity(const ExportSubject& subject, const UnityExportOptions& options);

} // namespace whiteout::flakes::tools::unity_export
