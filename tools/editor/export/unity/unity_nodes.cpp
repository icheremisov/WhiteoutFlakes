#include "unity_nodes.h"
#include "unity_report.h"

#include <whiteout/models/mdx/mdx.h>
#include <whiteout/models/wem/document.h>

#include <algorithm>
#include <unordered_set>

namespace whiteout::flakes::tools::unity_export {

namespace {

namespace wem = ::whiteout::models::wem;

struct SourceNode {
    const mdx::Node* node;
    const char* kind;
};

/// Every node chunk in `objectId` order, the order the MDX converter numbers them in.
std::vector<SourceNode> CollectSourceNodes(const mdx::Model& model) {
    std::vector<SourceNode> out;
    const auto add = [&out](const auto& chunks, const char* kind) {
        for (const auto& chunk : chunks)
            out.push_back({&chunk.node, kind});
    };
    add(model.bones, "bone");
    add(model.helpers, "helper");
    add(model.lights, "light");
    add(model.attachments, "attachment");
    add(model.particleEmitters, "emitter");
    add(model.particleEmitters2, "emitter");
    add(model.cornEmitters, "emitter");
    add(model.ribbonEmitters, "emitter");
    add(model.eventObjects, "event");
    add(model.collisionShapes, "collision");
    std::stable_sort(out.begin(), out.end(),
                     [](const SourceNode& a, const SourceNode& b) { return a.node->objectId < b.node->objectId; });
    return out;
}

/// Hands out names no one else has: `name`, then `name#2`, `name#3`, ...
class NameBook {
public:
    void Reserve(const std::string& name) {
        used_.insert(name);
    }
    std::string Claim(std::string name) {
        std::replace(name.begin(), name.end(), '/', '_');
        std::string candidate = name;
        for (u32 n = 2; used_.count(candidate) != 0; ++n)
            candidate = name + "#" + std::to_string(n);
        used_.insert(candidate);
        return candidate;
    }

private:
    std::unordered_set<std::string> used_;
};

bool Has(u32 flags, mdx::Node::NodeFlag flag) {
    return (flags & static_cast<u32>(flag)) != 0;
}

bool IsSkinned(const wem::Mesh& mesh) {
    if (!mesh.skin.empty())
        return true;
    return std::any_of(mesh.sections.begin(), mesh.sections.end(),
                       [](const wem::MeshSection& s) { return s.rigidNode.has_value(); });
}

} // namespace

UnityNodeTable BuildNodeTable(const mdx::Model& model, wem::Document& staged, const UnitySpace& space,
                              UnityReport& report) {
    UnityNodeTable table;
    const std::vector<SourceNode> source = CollectSourceNodes(model);

    // Nodes first, from the chunks: table order is `objectId` order.
    for (const SourceNode& item : source) {
        const mdx::Node& node = *item.node;
        UnityNode out;
        out.name = node.name;
        out.objectId = node.objectId;
        out.flags = static_cast<u32>(node.flags);
        out.kind = item.kind;
        table.byObjectId.emplace(node.objectId, static_cast<u32>(table.nodes.size()));
        table.nodes.push_back(std::move(out));
    }
    const auto pivotOf = [&model](u32 objectId) {
        return objectId < model.pivotPoints.size() ? model.pivotPoints[objectId] : Vector3f{0, 0, 0};
    };
    for (std::size_t i = 0; i < source.size(); ++i) {
        const mdx::Node& node = *source[i].node;
        UnityNode& out = table.nodes[i];
        Vector3f parentPivot{0, 0, 0};
        if (node.parentId != mdx::Node::NO_PARENT) {
            if (const auto it = table.byObjectId.find(node.parentId); it != table.byObjectId.end()) {
                out.parent = static_cast<i32>(it->second);
                parentPivot = pivotOf(node.parentId);
            }
        }
        const Vector3f pivot = pivotOf(node.objectId);
        out.bindT = ToUnityPosition(space, {pivot.x - parentPivot.x, pivot.y - parentPivot.y, pivot.z - parentPivot.z});
    }

    if (staged.models.empty())
        return table;
    wem::Model& wemModel = staged.models.front();

    // Names: the model's root Null shares the FBX with the nodes and the meshes.
    NameBook book;
    book.Reserve(wemModel.name.empty() ? "model0" : wemModel.name);
    std::unordered_map<u32, std::string> nameOfObject;
    for (u32 n = 0; n < wemModel.nodes.nodes.size(); ++n) {
        wem::Node& node = wemModel.nodes.nodes[n];
        const std::string base = node.name.empty() ? "node" + std::to_string(n) : node.name;
        node.name = book.Claim(base);
        if (const auto* id = node.native.find("objectId"))
            nameOfObject.emplace(static_cast<u32>(id->value), node.name);
    }
    for (UnityNode& node : table.nodes) {
        const auto it = nameOfObject.find(node.objectId);
        if (it != nameOfObject.end())
            node.name = it->second;
        else
            report.Add("node", node.name, "not found in the staged document");
    }

    for (u32 m = 0; m < wemModel.meshes.size(); ++m) {
        wem::Mesh& mesh = wemModel.meshes[m];
        mesh.name = book.Claim(mesh.name.empty() ? "mesh" + std::to_string(m) : mesh.name);
        table.geosetMeshNames.push_back(mesh.name);
        table.geosetSkinned.push_back(IsSkinned(mesh));
    }
    if (wemModel.meshes.size() != model.geosets.size())
        report.Add("geoset", "count", "the staged document has " + std::to_string(wemModel.meshes.size()) +
                                          " meshes for " + std::to_string(model.geosets.size()) + " geosets");
    return table;
}

} // namespace whiteout::flakes::tools::unity_export
