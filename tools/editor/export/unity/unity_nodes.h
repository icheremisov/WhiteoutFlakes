#pragma once

// ============================================================================
// The nodes of the Unity package: one entry per MDX node chunk in `objectId`
// order, with names that stay addressable by path, the bind TRS the importer
// rebuilds the pose from, and the FBX mesh each geoset became.
// ============================================================================

#include "unity_space.h"

#include <whiteout/vector_types.h>

#include <string>
#include <unordered_map>
#include <vector>

namespace whiteout::mdx {
struct Model;
}
namespace whiteout::models::wem {
struct Document;
}

namespace whiteout::flakes::tools::unity_export {

class UnityReport;

struct UnityNode {
    /// The name in the FBX: unique, no `/`.
    std::string name;
    /// Index into `UnityNodeTable::nodes`, -1 for a root.
    i32 parent = -1;
    u32 objectId = 0;
    /// The MDX node flags, as the file holds them.
    u32 flags = 0;
    /// Local to the parent, in Unity space: `T(pivot - parentPivot)`.
    Vector3f bindT{0, 0, 0};
    Quaternion bindR{0, 0, 0, 1};
    Vector3f bindS{1, 1, 1};
    /// bone|helper|attachment|emitter|light|event|collision, from the chunk the node came from.
    std::string kind;
};

struct UnityNodeTable {
    std::vector<UnityNode> nodes;
    std::unordered_map<u32, u32> byObjectId;
    /// Geoset index -> the name of its mesh in the FBX.
    std::vector<std::string> geosetMeshNames;
    /// Geoset index -> whether the FBX binds the mesh to bones.
    std::vector<bool> geosetSkinned;
};

/// Builds the table and renames the nodes and meshes of @p staged in place, so
/// call it before the document goes to `FbxConverter::toFbx`. Names are made
/// unique across the nodes, the meshes and the model's root (`name`, `name#2`,
/// ...) and `/` becomes `_`.
UnityNodeTable BuildNodeTable(const mdx::Model& model, models::wem::Document& staged, const UnitySpace& space,
                              UnityReport& report);

} // namespace whiteout::flakes::tools::unity_export
