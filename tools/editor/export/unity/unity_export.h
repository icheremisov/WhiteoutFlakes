#pragma once

// ============================================================================
// Export to Unity: a classic MDX as a package the Effect Kit Unity importer
// reads from a temporary .effect.json, a bind-pose FBX and shared PNGs.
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
    /// What the package leaves out; optional copy in `<stem>_Report.txt`.
    std::vector<std::string> report;
    /// The sibling child sources written; a child before
    /// the one that spawns it.
    std::vector<std::filesystem::path> children;
    std::string error;
};

/// Writes the package into the folder `subject.outPath`, named after
/// `subject.modelName`. Re-exporting into the same folder replaces what an
/// earlier export wrote and touches nothing else.
UnityExportResult ExportModelAsUnity(const ExportSubject& subject, const UnityExportOptions& options);

} // namespace whiteout::flakes::tools::unity_export
