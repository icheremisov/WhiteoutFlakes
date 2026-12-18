#pragma once

// ============================================================================
// Batch export to Unity (stage 4, R31): what `--export-unity` does with more
// than one model. Pure functions; the CLI opens each model in a tab and exports
// it into the folder these name.
// ============================================================================

#include <filesystem>
#include <string>
#include <vector>

namespace whiteout::flakes::tools::unity_export {

/// The models a `--export-unity-list` file names: one path per line, `#` starts a
/// comment line, blank lines and the spaces around a path are skipped, a relative
/// path is relative to the list's folder. Empty with @p error set when the file
/// cannot be read.
std::vector<std::filesystem::path> ReadUnityExportList(const std::filesystem::path& list, std::string& error);

/// The package folder of each model in @p models under @p dir: @p dir itself for
/// one model, `<dir>/<stem>/` for several, `_2`, `_3`, ... after a stem already
/// taken (case ignored).
std::vector<std::filesystem::path> UnityBatchFolders(const std::filesystem::path& dir,
                                                     const std::vector<std::filesystem::path>& models);

/// The last line of a batch: `[unity] N exported, M failed`.
std::string UnityBatchSummary(int exported, int failed);

} // namespace whiteout::flakes::tools::unity_export
