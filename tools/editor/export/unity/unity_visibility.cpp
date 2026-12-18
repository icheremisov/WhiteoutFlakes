#include "unity_visibility.h"

#include "io/mdx_model_adapter.h"
#include "whiteout/flakes/pose_request.h"

#include <whiteout/models/mdx/mdx.h>

#include <algorithm>

namespace whiteout::flakes::tools::unity_export {

namespace {

constexpr f32 kStep = std::numeric_limits<f32>::infinity();

template <typename T>
void AddClock(std::vector<u32>& clocks, const mdx::Track<T>& track, const std::vector<u32>& globals) {
    if (!track.isUsed || track.keyCount == 0)
        return;
    const u32 clock = track.globalSequenceId < globals.size() ? track.globalSequenceId : kClipClock;
    if (std::find(clocks.begin(), clocks.end(), clock) == clocks.end())
        clocks.push_back(clock);
}

} // namespace

std::vector<u32> VisibilityClocks(const io::MdxModelAdapter& adapter, const mdx::Node& node,
                                  const mdx::Track<f32>& visibility) {
    const mdx::Model& model = adapter.SourceModel();
    std::vector<u32> clocks;
    AddClock(clocks, visibility, model.globalSequences);
    const auto& nodes = adapter.Hierarchy().Nodes();
    for (i32 n = adapter.Hierarchy().ObjectIdToNodeIndex(static_cast<i32>(node.objectId)); n >= 0;
         n = nodes[static_cast<usize>(n)].parentIdx) {
        const io::HierarchyNode& h = nodes[static_cast<usize>(n)];
        if (h.source != io::HierarchyNode::Source::Bone)
            continue;
        const mdx::Bone& bone = model.bones[static_cast<usize>(h.sourceIndex)];
        if (bone.geosetId == mdx::Bone::MULTIPLE_GEOSETS || bone.geosetAnimationId >= model.geosetAnimations.size())
            continue;
        const u32 geoset = model.geosetAnimations[bone.geosetAnimationId].geosetId;
        if (geoset >= model.geosets.size())
            continue;
        // The last animation of the geoset sets its alpha.
        for (auto ga = model.geosetAnimations.rbegin(); ga != model.geosetAnimations.rend(); ++ga)
            if (ga->geosetId == geoset) {
                AddClock(clocks, ga->alphaTracks, model.globalSequences);
                break;
            }
    }
    return clocks;
}

std::vector<UnityCurve> VisibleCurves(const io::MdxModelAdapter& adapter, i32 sequence, i32 from, i32 to,
                                      bool globalClock, const std::vector<bool>& bake, VisibilityOf visibilityOf) {
    std::vector<UnityCurve> curves(bake.size());
    for (i32 ms = from; ms <= to; ++ms) {
        const ClipRef ref{sequence, globalClock ? 0 : ms};
        PoseRequest request = PoseRequest::OneClip(ref);
        if (globalClock) {
            request.globalTimeMs = ms;
            request.holdGlobalEnd = true;
        }
        const renderer::model::FrameState state = adapter.Evaluate(request);
        const f32 time = static_cast<f32>(ms - from) / 1000.0f;
        for (usize i = 0; i < bake.size(); ++i) {
            if (!bake[i])
                continue;
            const f32 v = visibilityOf(state, i) > 0.0f ? 1.0f : 0.0f;
            if (curves[i].empty() || curves[i].back().value != v)
                curves[i].push_back({time, v, kStep, kStep});
        }
    }
    return curves;
}

} // namespace whiteout::flakes::tools::unity_export
