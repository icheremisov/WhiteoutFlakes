#pragma once

// Synthetic models for the Unity export tests: built in code, no game assets.

#include "io/mdx_model_adapter.h"
#include "whiteout/flakes/content_provider.h"

#include <whiteout/models/mdx/types.h>
#include <whiteout/textures/blp/writer.h>
#include <whiteout/textures/png/writer.h>
#include <whiteout/textures/texture.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <map>
#include <string>
#include <vector>

namespace unity_fixtures {

using namespace whiteout;
using namespace whiteout::flakes;

/// Serves named files from memory: a model or a table as what its path says,
/// anything else as a PNG; a name it does not hold is missing.
class MemoryProvider final : public io::IContentProvider {
public:
    std::map<std::string, std::vector<u8>> files;

    io::RequestId Request(const io::ContentRef& ref, io::CompletionCallback done) override {
        io::RequestResult result;
        if (const auto it = files.find(ref.path); it != files.end()) {
            result.data = it->second;
            result.ok = true;
            std::string ext = ref.path.size() >= 4 ? ref.path.substr(ref.path.size() - 4) : std::string();
            for (char& c : ext)
                c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            result.actualExt = ext == ".mdx" || ext == ".mdl" || ext == ".slk" ? ext : ".png";
        }
        done(std::move(result));
        return ++next_;
    }
    void Wait(io::RequestId) override {}
    void Cancel(io::RequestId) override {}
    void Pump() override {}

private:
    io::RequestId next_ = 0;
};

/// A solid 4x4 PNG.
inline std::vector<u8> SolidPng() {
    textures::Texture texture = textures::Texture::create2D(textures::PixelFormat::RGBA8, 4, 4, 1);
    for (u8& byte : texture.mipData(0))
        byte = 200;
    return textures::png::Writer().write(texture);
}

/// A 16x16 RGBA8 gradient with a soft alpha disc: red grows along u, green along
/// v, and alpha falls off from the centre, so a blend, an additive and a UV
/// slide each show in a frame comparison.
inline textures::Texture GradientTexture() {
    constexpr u32 n = 16;
    textures::Texture texture = textures::Texture::create2D(textures::PixelFormat::RGBA8, n, n, 1);
    auto bytes = texture.mipData(0);
    for (u32 y = 0; y < n; ++y)
        for (u32 x = 0; x < n; ++x) {
            const f32 u = (static_cast<f32>(x) + 0.5f) / n, v = (static_cast<f32>(y) + 0.5f) / n;
            const f32 d = std::sqrt((u - 0.5f) * (u - 0.5f) + (v - 0.5f) * (v - 0.5f)) * 2.0f;
            const f32 a = std::clamp(1.2f - d, 0.0f, 1.0f);
            u8* px = &bytes[(y * n + x) * 4];
            px[0] = static_cast<u8>(255 * u);
            px[1] = static_cast<u8>(255 * v);
            px[2] = 96;
            px[3] = static_cast<u8>(255 * a);
        }
    return texture;
}

/// The sprite flipbook of SpritePixelEffect.
inline constexpr const char* kCellsTexture = "Textures\\Cells.blp";

/// A 16x16 opaque 2x2 flipbook of pure colours, row by row from the image top:
/// red, green, blue, white.
inline textures::Texture CellsTexture() {
    constexpr u32 n = 16;
    static constexpr u8 colours[4][3] = {{255, 0, 0}, {0, 255, 0}, {0, 0, 255}, {255, 255, 255}};
    textures::Texture texture = textures::Texture::create2D(textures::PixelFormat::RGBA8, n, n, 1);
    auto bytes = texture.mipData(0);
    for (u32 y = 0; y < n; ++y)
        for (u32 x = 0; x < n; ++x) {
            const u8* c = colours[(y >= n / 2 ? 2 : 0) + (x >= n / 2 ? 1 : 0)];
            u8* px = &bytes[(y * n + x) * 4];
            px[0] = c[0];
            px[1] = c[1];
            px[2] = c[2];
            px[3] = 255;
        }
    return texture;
}

/// One quad over one bone, one Blend layer per texture (`Textures\Quad.blp`,
/// then `Quad2.blp`, ...), and the sequences Birth 0-333, Stand 333-1333 and
/// Death 1333-2000. The UVs only reach v 0.25 so a flipped V is not its own
/// mirror image.
inline mdx::Model QuadEffect(int textureCount = 1) {
    mdx::Model model;
    model.version = 800;
    model.modelName = "quad_effect";
    model.modelExtent.minimum = Vector3f{-1, -1, 0};
    model.modelExtent.maximum = Vector3f{1, 1, 0};
    model.modelExtent.boundsRadius = 1.5f;

    mdx::Material material;
    for (int i = 0; i < textureCount; ++i) {
        mdx::Texture texture;
        texture.fileName = i == 0 ? "Textures\\Quad.blp" : "Textures\\Quad" + std::to_string(i + 1) + ".blp";
        model.textures.push_back(texture);
        mdx::Layer layer;
        layer.filterMode = mdx::Layer::FilterMode::Blend;
        layer.textureId = static_cast<u32>(i);
        layer.alpha = 1.0f;
        material.layers.push_back(layer);
    }
    model.materials.push_back(material);

    mdx::Geoset geoset;
    geoset.vertexPositions = {{-1, -1, 0}, {1, -1, 0}, {1, 1, 0}, {-1, 1, 0}};
    geoset.vertexNormals = {{0, 0, 1}, {0, 0, 1}, {0, 0, 1}, {0, 0, 1}};
    geoset.textureCoordinateSets.push_back({{0, 0}, {1, 0}, {1, 0.25f}, {0, 0.25f}});
    geoset.faces = {0, 1, 2, 0, 2, 3};
    geoset.faceTypeGroups = {4};
    geoset.faceGroups = {6};
    geoset.vertexGroups = {0, 0, 0, 0};
    geoset.matrixGroups = {1};
    geoset.matrixIndices = {0};
    geoset.materialId = 0;
    geoset.extent = model.modelExtent;
    model.geosets.push_back(std::move(geoset));

    mdx::Bone root;
    root.node.name = "root";
    root.node.objectId = 0;
    root.node.parentId = mdx::Node::NO_PARENT;
    root.node.type = mdx::Node::NodeType::Bone;
    root.geosetId = 0;
    model.bones.push_back(root);
    model.pivotPoints.push_back(Vector3f{0, 0, 0});

    const auto sequence = [&](const char* name, u32 from, u32 to, bool loops) {
        mdx::Sequence seq;
        seq.name = name;
        seq.intervalStart = from;
        seq.intervalEnd = to;
        seq.flags = loops ? mdx::Sequence::Flag::None : mdx::Sequence::Flag::NonLooping;
        seq.extent = model.modelExtent;
        model.sequences.push_back(seq);
    };
    sequence("Birth", 0, 333, false);
    sequence("Stand", 333, 1333, true);
    sequence("Death", 1333, 2000, false);
    return model;
}

/// QuadEffect with the root bone sliding 10 units along x over Stand.
inline mdx::Model AnimatedQuadEffect() {
    mdx::Model model = QuadEffect();
    mdx::Track<Vector3f>& track = model.bones[0].node.translationTracks;
    track.isUsed = true;
    track.interpolationType = mdx::InterpolationType::Linear;
    track.keyCount = 2;
    track.timestamps = {333, 1333};
    track.keys_data = {Vector3f{0, 0, 0}, Vector3f{10, 0, 0}};
    return model;
}

/// QuadEffect plus one sprite and one ribbon node, which stage 1 does not export.
inline mdx::Model QuadEffectWithEmitters() {
    mdx::Model model = QuadEffect();
    mdx::ParticleEmitter2 sprite;
    sprite.node.name = "Sparks";
    sprite.node.objectId = 1;
    sprite.node.parentId = 0;
    sprite.node.type = mdx::Node::NodeType::ParticleEmitter2;
    model.particleEmitters2.push_back(sprite);
    mdx::RibbonEmitter ribbon;
    ribbon.node.name = "Trail";
    ribbon.node.objectId = 2;
    ribbon.node.parentId = 0;
    ribbon.node.type = mdx::Node::NodeType::RibbonEmitter;
    model.ribbonEmitters.push_back(ribbon);
    model.pivotPoints.push_back(Vector3f{0, 0, 0});
    model.pivotPoints.push_back(Vector3f{0, 0, 0});
    return model;
}

/// QuadEffect with a three-bone chain at different pivots (Base -> Arm -> Hand),
/// a helper under Base, the attachment `Origin Ref` under Hand, a billboarded
/// bone `Glow` under Hand and a Z-locked billboard `Spin` under Glow. ObjectIds
/// 0..6 in that order; the chunks are listed by kind, not by id.
inline mdx::Model HierarchyEffect() {
    mdx::Model model = QuadEffect();
    model.bones[0].node.name = "Base";
    const auto bone = [&](const char* name, u32 id, u32 parent, mdx::Node::NodeFlag flags) {
        mdx::Bone b;
        b.node.name = name;
        b.node.objectId = id;
        b.node.parentId = parent;
        b.node.flags = flags;
        b.node.type = mdx::Node::NodeType::Bone;
        b.geosetId = mdx::Bone::MULTIPLE_GEOSETS;
        model.bones.push_back(b);
    };
    bone("Arm", 1, 0, mdx::Node::NodeFlag::None);
    bone("Hand", 2, 1, mdx::Node::NodeFlag::None);
    bone("Glow", 5, 2, mdx::Node::NodeFlag::Billboarded);
    bone("Spin", 6, 5, mdx::Node::NodeFlag::BillboardedLockZ);

    mdx::Helper helper;
    helper.node.name = "Aim";
    helper.node.objectId = 3;
    helper.node.parentId = 0;
    helper.node.type = mdx::Node::NodeType::Helper;
    model.helpers.push_back(helper);

    mdx::Attachment attachment;
    attachment.node.name = "Origin Ref";
    attachment.node.objectId = 4;
    attachment.node.parentId = 2;
    attachment.node.type = mdx::Node::NodeType::Attachment;
    model.attachments.push_back(attachment);

    model.pivotPoints = {Vector3f{10, 0, 5},  Vector3f{14, 20, -3}, Vector3f{12, 26, 30}, Vector3f{1, 2, 3},
                         Vector3f{5, -5, 40}, Vector3f{0, 0, 41},   Vector3f{2, 3, 4}};
    return model;
}

/// A track of @p interp over @p times; @p inTans / @p outTans only for Hermite and Bezier.
template <typename T>
mdx::Track<T> FixtureTrack(mdx::InterpolationType interp, const std::vector<i32>& times, const std::vector<T>& values,
                           const std::vector<T>& inTans = {}, const std::vector<T>& outTans = {}) {
    mdx::Track<T> track;
    track.isUsed = true;
    track.interpolationType = interp;
    track.keyCount = static_cast<u32>(times.size());
    for (usize i = 0; i < times.size(); ++i) {
        track.timestamps.push_back(static_cast<u32>(times[i]));
        track.keys_data.push_back(values[i]);
        if (mdx::isSmoothInterpolation(interp)) {
            track.keys_data.push_back(inTans[i]);
            track.keys_data.push_back(outTans[i]);
        }
    }
    return track;
}

/// @p degrees about @p axis (any length).
inline Quaternion AxisAngle(Vector3f axis, f32 degrees) {
    const f32 n = std::sqrt(axis.x * axis.x + axis.y * axis.y + axis.z * axis.z);
    const f32 h = degrees * 3.14159265358979f / 360.0f;
    const f32 s = std::sin(h) / n;
    return {axis.x * s, axis.y * s, axis.z * s, std::cos(h)};
}

/// QuadEffect with every BillboardStack branch under a rotated root, the quad skinned to the X-locked bone:
///   0 Base       root, Linear rotation
///   1 Glow       full billboard, Linear rotation of its own
///   2 BarX       X-locked, Linear rotation; 3 BarXTip under it, 20 units along Y
///   4 BarY       Y-locked, Linear rotation
///   5 Anchor     camera-anchored with no billboard, Linear rotation (stripped)
///   6 AnchorFull camera-anchored full billboard
inline mdx::Model BillboardEffect() {
    using I = mdx::InterpolationType;
    using F = mdx::Node::NodeFlag;
    mdx::Model model = QuadEffect();
    model.modelName = "billboard_effect";
    model.geosets[0].matrixIndices = {2};

    mdx::Node& base = model.bones[0].node;
    base.name = "Base";
    model.bones[0].geosetId = mdx::Bone::MULTIPLE_GEOSETS;
    base.rotationTracks = FixtureTrack<Quaternion>(
        I::Linear, {0, 1000, 2000}, {AxisAngle({1, 2, 0.5f}, 35), AxisAngle({1, 2, 0.5f}, 60), AxisAngle({1, 2, 0.5f}, 40)});

    const auto bone = [&](const char* name, u32 id, u32 parent, F flags, mdx::Track<Quaternion> rotation) {
        mdx::Bone b;
        b.node.name = name;
        b.node.objectId = id;
        b.node.parentId = parent;
        b.node.flags = flags;
        b.node.type = mdx::Node::NodeType::Bone;
        b.node.rotationTracks = std::move(rotation);
        b.geosetId = mdx::Bone::MULTIPLE_GEOSETS;
        model.bones.push_back(std::move(b));
    };
    const auto two = [](Quaternion a, Quaternion b) { return FixtureTrack<Quaternion>(I::Linear, {0, 2000}, {a, b}); };
    bone("Glow", 1, 0, F::Billboarded,
         FixtureTrack<Quaternion>(I::Linear, {0, 500, 1333, 2000},
                                  {Quaternion{0, 0, 0, 1}, AxisAngle({1, 0, 0}, 30), AxisAngle({0, 1, 1}, 30),
                                   AxisAngle({0, 0, 1}, -20)}));
    bone("BarX", 2, 0, F::BillboardedLockX, two(AxisAngle({0, 0, 1}, 25), AxisAngle({0, 1, 0}, -20)));
    model.bones.back().geosetId = 0;
    bone("BarXTip", 3, 2, F::None, {});
    bone("BarY", 4, 0, F::BillboardedLockY, two(AxisAngle({1, 0, 0}, -30), AxisAngle({1, 0, 1}, -25)));
    bone("Anchor", 5, 0, F::CameraAnchored, two(AxisAngle({0, 1, 0}, 20), AxisAngle({0, 1, 0}, 35)));
    bone("AnchorFull", 6, 0, static_cast<F>(static_cast<u32>(F::CameraAnchored) | static_cast<u32>(F::Billboarded)),
         {});

    model.pivotPoints = {Vector3f{2, -1, 3}, Vector3f{6, 4, 20},  Vector3f{-5, 3, 12}, Vector3f{-5, 23, 15},
                         Vector3f{8, -6, 9}, Vector3f{3, 10, 25}, Vector3f{-7, -8, 18}};
    return model;
}

/// QuadEffect re-rigged as a moving chain, without billboards (their pose reads the camera):
///   0 Base   root, Hermite translation
///   1 Arm    under Base, Linear rotation
///   2 Hand   under Arm, Bezier non-uniform scale
///   3 Finger under Hand, Linear rotation (a rotation under a non-uniform scale)
///   4 Free   under Arm, DontInheritRotation, Hermite translation keyed off the window edges
///   5 Spin   under Base, Linear rotation and Hermite translation on global sequence 0 (1200 ms)
///   6 Twist  under Base, Hermite (Squad) rotation; 7 TwistTip under it, 117 units out
///   8 Swing  under Base, Linear rotation in slerp spans (neighbour dot < 0.9); 9 SwingTip, 114 units out
/// Birth 0-1000 (non-looping, rarity 0.25, moveSpeed 150) and Stand 1000-3000
/// (looping, moveSpeed 270). Neighbouring rotation keys of 1, 3 and 5 stay within 51 degrees,
/// where Warcraft III and Unity both nlerp, and spans are 100 ms or longer.
inline mdx::Model AnimatedEffect() {
    using I = mdx::InterpolationType;
    mdx::Model model = QuadEffect();
    model.sequences.clear();
    const auto sequence = [&](const char* name, u32 from, u32 to, bool loops, f32 rarity, f32 moveSpeed) {
        mdx::Sequence seq;
        seq.name = name;
        seq.intervalStart = from;
        seq.intervalEnd = to;
        seq.flags = loops ? mdx::Sequence::Flag::None : mdx::Sequence::Flag::NonLooping;
        seq.rarity = rarity;
        seq.moveSpeed = moveSpeed;
        seq.extent = model.modelExtent;
        model.sequences.push_back(seq);
    };
    sequence("Birth", 0, 1000, false, 0.25f, 150.0f);
    sequence("Stand", 1000, 3000, true, 0.0f, 270.0f);
    model.globalSequences = {1200};

    mdx::Node& base = model.bones[0].node;
    base.name = "Base";
    base.translationTracks = FixtureTrack<Vector3f>(
        I::Hermite, {0, 400, 1000, 1700, 2500, 3000},
        {{0, 0, 0}, {5, -3, 2}, {0, 0, 0}, {-6, 2, 7}, {3, 3, 3}, {0, 0, 0}},
        {{0, 0, 0}, {4, 1, -2}, {-3, 0, 1}, {2, 2, 2}, {-5, 1, 0}, {1, 0, 0}},
        {{6, -2, 1}, {4, 1, -2}, {2, 1, 3}, {2, 2, 2}, {-5, 1, 0}, {0, 0, 0}});

    const auto node = [](auto& chunk, const char* name, u32 id, u32 parent, mdx::Node::NodeFlag flags,
                         mdx::Node::NodeType type) {
        chunk.node.name = name;
        chunk.node.objectId = id;
        chunk.node.parentId = parent;
        chunk.node.flags = flags;
        chunk.node.type = type;
    };
    mdx::Bone arm;
    node(arm, "Arm", 1, 0, mdx::Node::NodeFlag::None, mdx::Node::NodeType::Bone);
    arm.geosetId = mdx::Bone::MULTIPLE_GEOSETS;
    arm.node.rotationTracks = FixtureTrack<Quaternion>(
        I::Linear, {0, 300, 600, 1000, 1500, 2000, 2500, 3000},
        {Quaternion{0, 0, 0, 1}, AxisAngle({0, 0, 1}, 35), AxisAngle({1, 1, 0}, 20), Quaternion{0, 0, 0, 1},
         AxisAngle({0, 1, 0}, -30), AxisAngle({1, 0, 1}, 40), AxisAngle({0, 0, 1}, 10), Quaternion{0, 0, 0, 1}});
    model.bones.push_back(arm);

    mdx::Bone hand;
    node(hand, "Hand", 2, 1, mdx::Node::NodeFlag::None, mdx::Node::NodeType::Bone);
    hand.geosetId = mdx::Bone::MULTIPLE_GEOSETS;
    hand.node.scalingTracks = FixtureTrack<Vector3f>(
        I::Bezier, {0, 500, 1000, 2000, 3000},
        {{1, 1, 1}, {1.5f, 0.8f, 1.2f}, {1, 1, 1}, {0.7f, 1.3f, 1}, {1, 1, 1}},
        {{1, 1, 1}, {1.3f, 0.9f, 1.1f}, {1.1f, 0.95f, 1}, {0.8f, 1.2f, 1}, {0.9f, 1.1f, 1}},
        {{1.2f, 0.9f, 1.1f}, {1.6f, 0.7f, 1.25f}, {0.9f, 1.1f, 1}, {0.6f, 1.4f, 1}, {1, 1, 1}});
    model.bones.push_back(hand);

    mdx::Bone free;
    node(free, "Free", 4, 1, mdx::Node::NodeFlag::DontInheritRotation, mdx::Node::NodeType::Bone);
    free.geosetId = mdx::Bone::MULTIPLE_GEOSETS;
    free.node.translationTracks = FixtureTrack<Vector3f>(
        I::Hermite, {100, 500, 900, 1300, 2000, 2800},
        {{0, 0, 0}, {2, 4, -1}, {1, 0, 1}, {-3, 2, 0}, {0, -4, 2}, {1, 1, 1}},
        {{0, 0, 0}, {1, 1, 0}, {0, -1, 0}, {2, 0, 1}, {0, 0, 0}, {-1, 0, 0}},
        {{1, 2, 0}, {1, 1, 0}, {0, -1, 0}, {2, 0, 1}, {0, 0, 0}, {0, 0, 0}});
    model.bones.push_back(free);

    mdx::Helper finger;
    node(finger, "Finger", 3, 2, mdx::Node::NodeFlag::None, mdx::Node::NodeType::Helper);
    finger.node.rotationTracks = FixtureTrack<Quaternion>(
        I::Linear, {0, 500, 1000, 1800, 3000},
        {Quaternion{0, 0, 0, 1}, AxisAngle({1, 0, 0}, 40), Quaternion{0, 0, 0, 1}, AxisAngle({0, 1, 1}, -35),
         Quaternion{0, 0, 0, 1}});
    model.helpers.push_back(finger);

    mdx::Helper spin;
    node(spin, "Spin", 5, 0, mdx::Node::NodeFlag::None, mdx::Node::NodeType::Helper);
    spin.node.rotationTracks = FixtureTrack<Quaternion>(
        I::Linear, {0, 300, 600, 900, 1200},
        {Quaternion{0, 0, 0, 1}, AxisAngle({0, 0, 1}, 40), AxisAngle({1, 0, 1}, 30), AxisAngle({0, 0, 1}, -10),
         Quaternion{0, 0, 0, 1}});
    spin.node.rotationTracks.globalSequenceId = 0;
    spin.node.translationTracks = FixtureTrack<Vector3f>(I::Hermite, {0, 600, 1200}, {{0, 0, 0}, {0, 0, 6}, {0, 0, 0}},
                                                         {{0, 0, 0}, {3, 0, 0}, {0, 0, -4}},
                                                         {{0, 0, 4}, {3, 0, 0}, {0, 0, 0}});
    spin.node.translationTracks.globalSequenceId = 0;
    model.helpers.push_back(spin);

    // A Squad rotation and slerp spans, each with a child ~115 units out: what
    // the rotation reduction must hold to the children's position tolerance.
    mdx::Helper twist;
    node(twist, "Twist", 6, 0, mdx::Node::NodeFlag::None, mdx::Node::NodeType::Helper);
    twist.node.rotationTracks = FixtureTrack<Quaternion>(
        I::Hermite, {0, 500, 1000, 1800, 3000},
        {Quaternion{0, 0, 0, 1}, AxisAngle({1, 0, 0}, 40), AxisAngle({0, 1, 0}, -35), AxisAngle({1, 1, 1}, 30),
         Quaternion{0, 0, 0, 1}},
        {AxisAngle({0, 0, 1}, -8), AxisAngle({1, 0, 0}, 30), AxisAngle({0, 1, 0}, -25), AxisAngle({1, 1, 1}, 20),
         AxisAngle({0, 0, 1}, 8)},
        {AxisAngle({0, 0, 1}, 8), AxisAngle({1, 0, 0}, 50), AxisAngle({0, 1, 0}, -45), AxisAngle({1, 1, 1}, 40),
         AxisAngle({0, 0, 1}, -8)});
    model.helpers.push_back(twist);
    mdx::Helper twistTip;
    node(twistTip, "TwistTip", 7, 6, mdx::Node::NodeFlag::None, mdx::Node::NodeType::Helper);
    model.helpers.push_back(twistTip);

    mdx::Helper swing;
    node(swing, "Swing", 8, 0, mdx::Node::NodeFlag::None, mdx::Node::NodeType::Helper);
    swing.node.rotationTracks = FixtureTrack<Quaternion>(
        I::Linear, {0, 400, 1000, 1600, 2400, 3000},
        {Quaternion{0, 0, 0, 1}, AxisAngle({0, 0, 1}, 110), AxisAngle({1, 0, 0}, -90), AxisAngle({0, 1, 1}, 100),
         AxisAngle({1, 1, 0}, -70), Quaternion{0, 0, 0, 1}});
    model.helpers.push_back(swing);
    mdx::Helper swingTip;
    node(swingTip, "SwingTip", 9, 8, mdx::Node::NodeFlag::None, mdx::Node::NodeType::Helper);
    model.helpers.push_back(swingTip);

    model.pivotPoints = {Vector3f{10, 0, 5},  Vector3f{14, 20, -3}, Vector3f{12, 26, 30}, Vector3f{12, 30, 38},
                         Vector3f{20, 10, 0}, Vector3f{0, 0, 20},   Vector3f{0, -10, 10}, Vector3f{80, 50, 70},
                         Vector3f{-10, 5, 0}, Vector3f{-10, 95, 70}};
    return model;
}

/// QuadEffect(7) with layer i of filter mode i, the shading flags TwoSided,
/// NoDepthTest, NoDepthSet, Unshaded and Unfogged on layers 0-4, and:
///   - texture 0 wrapping in U only;
///   - a geoset animation with Linear alpha and colour (BGR) tracks;
///   - layer 2 a Hermite alpha track, layer 6 a texture flipbook over textures 0-3;
///   - layer 5 texture animation 0: translation and scaling on the sequences,
///     rotation on global sequence 0 (1000 ms);
///   - a second geoset on material 1 (priority plane 1): an Additive team-colour
///     layer and an AddAlpha team-glow one (textures 7 and 8).
inline mdx::Model LayeredEffect() {
    using I = mdx::InterpolationType;
    using Shading = mdx::Layer::ShadingFlag;
    mdx::Model model = QuadEffect(7);
    model.globalSequences = {1000};
    model.textures[0].flags = mdx::Texture::Flag::WrapWidth;

    const Shading flags[7] = {Shading::TwoSided, Shading::NoDepthTest, Shading::NoDepthSet, Shading::Unshaded,
                              Shading::Unfogged, Shading::None,        Shading::None};
    for (u32 i = 0; i < 7; ++i) {
        mdx::Layer& layer = model.materials[0].layers[i];
        layer.filterMode = static_cast<mdx::Layer::FilterMode>(i);
        layer.shadingFlags = flags[i];
        layer.textureAnimationId = i == 5 ? 0 : 0xFFFFFFFFu;
    }
    model.materials[0].layers[2].alphaTracks =
        FixtureTrack<f32>(I::Hermite, {0, 500, 1000, 1700}, {1.0f, 0.3f, 0.8f, 0.1f}, {0.0f, -0.5f, 0.4f, 0.0f},
                          {-0.6f, 0.2f, -0.3f, 0.0f});
    model.materials[0].layers[6].textureIdTracks =
        FixtureTrack<u32>(I::None, {0, 200, 600, 1400}, {0u, 1u, 2u, 3u});

    mdx::TextureAnimation uv;
    uv.translationTracks =
        FixtureTrack<Vector3f>(I::Linear, {0, 1000, 2000}, {{0, 0, 0}, {1, 0.5f, 0}, {0, 0, 0}});
    uv.scalingTracks = FixtureTrack<Vector3f>(I::Linear, {333, 1333}, {{1, 1, 1}, {2, 0.5f, 1}});
    uv.rotationTracks = FixtureTrack<Quaternion>(I::Linear, {0, 500, 1000},
                                                 {Quaternion{0, 0, 0, 1}, AxisAngle({0, 0, 1}, 90),
                                                  Quaternion{0, 0, 0, 1}});
    uv.rotationTracks.globalSequenceId = 0;
    model.textureAnimations.push_back(uv);

    mdx::GeosetAnimation ga;
    ga.geosetId = 0;
    ga.alphaTracks = FixtureTrack<f32>(I::Linear, {0, 333, 800, 1333, 2000}, {0.0f, 1.0f, 0.4f, 1.0f, 0.0f});
    ga.colorTracks = FixtureTrack<Vector3f>(I::Linear, {100, 700, 1500},
                                            {{1, 0, 0}, {0, 1, 0.5f}, {0.2f, 0.2f, 1}});
    model.geosetAnimations.push_back(ga);

    for (const u32 replaceable : {1u, 2u}) {
        mdx::Texture texture;
        texture.replaceableId = replaceable;
        model.textures.push_back(texture);
    }
    mdx::Material team;
    team.priorityPlane = 1;
    for (const u32 t : {7u, 8u}) {
        mdx::Layer layer;
        layer.filterMode = t == 7 ? mdx::Layer::FilterMode::Additive : mdx::Layer::FilterMode::AddAlpha;
        layer.textureId = t;
        layer.textureAnimationId = 0xFFFFFFFFu;
        team.layers.push_back(layer);
    }
    model.materials.push_back(team);
    mdx::Geoset second = model.geosets[0];
    second.materialId = 1;
    model.geosets.push_back(std::move(second));
    return model;
}

/// The model for a frame-by-frame comparison with the Unity import: camera
/// `Camera01`, three Unshaded quads side by side whose single layers are None,
/// Blend and Additive, and one sequence `Stand` (0-2000, looping) that moves
/// and turns the root bone, fades the Blend and Additive layers and slides the
/// Blend layer's UVs. Lit layers stay out: Unity's lighting only approximates
/// the renderer's.
inline mdx::Model CompareEffect() {
    using I = mdx::InterpolationType;
    mdx::Model model = QuadEffect();
    model.modelName = "compare_effect";
    model.sequences.clear();
    mdx::Sequence stand;
    stand.name = "Stand";
    stand.intervalStart = 0;
    stand.intervalEnd = 2000;
    stand.flags = mdx::Sequence::Flag::None;
    model.sequences.push_back(stand);
    model.modelExtent.minimum = Vector3f{-130, -1, 0};
    model.modelExtent.maximum = Vector3f{130, 1, 64};
    model.modelExtent.boundsRadius = 150.0f;
    model.sequences[0].extent = model.modelExtent;

    const mdx::Layer::FilterMode modes[3] = {mdx::Layer::FilterMode::None, mdx::Layer::FilterMode::Blend,
                                             mdx::Layer::FilterMode::Additive};
    const mdx::Geoset quad = model.geosets[0];
    model.materials.clear();
    model.geosets.clear();
    for (u32 i = 0; i < 3; ++i) {
        mdx::Layer layer;
        layer.filterMode = modes[i];
        layer.shadingFlags = mdx::Layer::ShadingFlag::Unshaded;
        layer.textureId = 0;
        layer.textureAnimationId = i == 1 ? 0 : 0xFFFFFFFFu;
        layer.alpha = 1.0f;
        if (i > 0)
            layer.alphaTracks = FixtureTrack<f32>(I::Linear, {0, 1000, 2000}, {1.0f, 0.25f, 1.0f});
        mdx::Material material;
        material.layers.push_back(layer);
        model.materials.push_back(material);

        // The quad faces -y, the camera's side; centred at x = -100, 0, 100.
        const f32 cx = -100.0f + 100.0f * static_cast<f32>(i);
        mdx::Geoset geoset = quad;
        geoset.vertexPositions = {{cx - 32, 0, 0}, {cx + 32, 0, 0}, {cx + 32, 0, 64}, {cx - 32, 0, 64}};
        geoset.vertexNormals = {{0, -1, 0}, {0, -1, 0}, {0, -1, 0}, {0, -1, 0}};
        geoset.textureCoordinateSets = {{{0, 0}, {1, 0}, {1, 1}, {0, 1}}};
        geoset.materialId = i;
        geoset.extent = model.modelExtent;
        model.geosets.push_back(std::move(geoset));
    }

    mdx::Node& root = model.bones[0].node;
    root.name = "Base";
    root.translationTracks = FixtureTrack<Vector3f>(I::Linear, {0, 1000, 2000},
                                                    {{0, 0, 0}, {0, 0, 30}, {0, 0, 0}});
    root.rotationTracks = FixtureTrack<Quaternion>(I::Linear, {0, 1000, 2000},
                                                   {Quaternion{0, 0, 0, 1}, AxisAngle({0, 1, 0}, 25),
                                                    Quaternion{0, 0, 0, 1}});

    mdx::TextureAnimation uv;
    uv.translationTracks = FixtureTrack<Vector3f>(I::Linear, {0, 2000}, {{0, 0, 0}, {0.5f, 0.25f, 0}});
    model.textureAnimations.push_back(uv);

    mdx::Camera camera;
    camera.name = "Camera01";
    camera.position = Vector3f{0, -400, 60};
    camera.targetPosition = Vector3f{0, 0, 40};
    camera.fieldOfView = 0.9f;
    camera.nearClippingPlane = 16.0f;
    camera.farClippingPlane = 2000.0f;
    model.cameras.push_back(camera);
    return model;
}


/// One sprite over QuadEffect's root, every static parameter set: a 2x2 flipbook
/// of texture 0, filter mode 0 (Blend), head only, unsorted.
inline mdx::ParticleEmitter2 FixtureSprite(const char* name, u32 objectId, u32 parentId) {
    mdx::ParticleEmitter2 pe;
    pe.node.name = name;
    pe.node.objectId = objectId;
    pe.node.parentId = parentId;
    pe.node.type = mdx::Node::NodeType::ParticleEmitter2;
    pe.speed = 120.0f;
    pe.variation = 0.25f;
    pe.latitude = 30.0f;
    pe.gravity = 40.0f;
    pe.lifespan = 1.2f;
    pe.emissionRate = 10.0f;
    pe.length = 24.0f;
    pe.width = 16.0f;
    pe.rows = 2;
    pe.columns = 2;
    pe.tailLength = 1.5f;
    pe.time = 0.4f;
    pe.segmentColor = {Vector3f{1.0f, 0.5f, 0.25f}, Vector3f{0.3f, 0.71f, 0.9f}, Vector3f{0.1f, 0.2f, 0.33f}};
    pe.segmentAlpha = {0, 255, 64};
    pe.segmentScaling = {10.0f, 30.0f, 4.0f};
    pe.headInterval = {0, 3, 1};
    pe.headDecayInterval = {3, 0, 1};
    pe.tailInterval = {1, 2, 3};
    pe.tailDecayInterval = {2, 1, 1};
    return pe;
}

/// QuadEffect with five sprite (objectIds 1-5 under the root, pivots apart) of
/// MDX filter modes 0-4: Blend unsorted and head only, Additive tail only,
/// Modulate both, Mod2X a sorted line emitter, AlphaKey in model space with
/// XY quads, a 4x1 flipbook and descending cells repeated three times.
inline mdx::Model SpriteBlendEffect() {
    using F = mdx::Node::NodeFlag;
    mdx::Model model = QuadEffect();
    for (u32 i = 0; i < 5; ++i) {
        static const char* const names[5] = {"Blend", "Additive", "Modulate", "Mod2X", "AlphaKey"};
        mdx::ParticleEmitter2 pe = FixtureSprite(names[i], i + 1, 0);
        pe.filterMode = i;
        pe.headOrTail = i == 1 ? 1 : i == 2 ? 2 : 0;
        model.pivotPoints.push_back(Vector3f{10.0f * static_cast<f32>(i), -5.0f, 20.0f});
        model.particleEmitters2.push_back(pe);
    }
    model.particleEmitters2[3].node.flags =
        static_cast<F>(static_cast<u32>(F::SortPrimitives) | static_cast<u32>(F::LineEmitter));
    mdx::ParticleEmitter2& key = model.particleEmitters2[4];
    key.node.flags = static_cast<F>(static_cast<u32>(F::ModelSpace) | static_cast<u32>(F::XYQuad));
    key.rows = 1;
    key.columns = 4;
    key.time = 0.0f;
    key.headInterval = {3, 0, 3};
    key.headDecayInterval = {0, 3, 3};
    model.particleEmitters2[2].time = 1.0f;
    return model;
}

/// QuadEffect with global sequence 0 (700 ms) and, under the root:
///   - bone `Arm` (1) sliding along x over Stand and Death, and under it the
///     model-space, sorted Blend sprite `Spray` (3), its own rotation keyed, with
///     Linear rate, Hermite speed, Linear gravity, latitude, width and length
///     and a stepped visibility with a zero in the middle of Stand;
///   - bone `Gate` (2), gated by geoset 0's animation (alpha 0 over 700-900),
///     and under it the world-space Additive sprite `Drift` (4), its rate on the
///     global sequence.
inline mdx::Model SpriteAnimatedEffect() {
    using I = mdx::InterpolationType;
    mdx::Model model = QuadEffect();
    model.globalSequences = {700};

    mdx::Bone arm;
    arm.node.name = "Arm";
    arm.node.objectId = 1;
    arm.node.parentId = 0;
    arm.node.type = mdx::Node::NodeType::Bone;
    arm.node.translationTracks = FixtureTrack<Vector3f>(I::Linear, {333, 1333, 2000},
                                                        {{0, 0, 0}, {60, 0, 10}, {0, 0, 0}});
    model.bones.push_back(arm);

    mdx::Bone gate;
    gate.node.name = "Gate";
    gate.node.objectId = 2;
    gate.node.parentId = 0;
    gate.node.type = mdx::Node::NodeType::Bone;
    gate.geosetId = 0;
    gate.geosetAnimationId = 0;
    model.bones.push_back(gate);

    mdx::GeosetAnimation ga;
    ga.geosetId = 0;
    ga.alphaTracks = FixtureTrack<f32>(I::None, {333, 700, 900}, {1.0f, 0.0f, 1.0f});
    model.geosetAnimations.push_back(ga);

    mdx::ParticleEmitter2 spray = FixtureSprite("Spray", 3, 1);
    spray.node.flags = static_cast<mdx::Node::NodeFlag>(static_cast<u32>(mdx::Node::NodeFlag::ModelSpace) |
                                                        static_cast<u32>(mdx::Node::NodeFlag::SortPrimitives));
    spray.node.rotationTracks = FixtureTrack<Quaternion>(I::Linear, {333, 1333},
                                                         {Quaternion{0, 0, 0, 1}, AxisAngle({1, 1, 0}, 70)});
    spray.emissionRateTracks = FixtureTrack<f32>(I::Linear, {0, 333, 833, 1333, 1800}, {3, 0, 40, 10, 25});
    spray.speedTracks = FixtureTrack<f32>(I::Hermite, {333, 1000, 1333}, {50, 150, 80}, {0, 120, -40},
                                          {60, 120, 0});
    spray.gravityTracks = FixtureTrack<f32>(I::Linear, {333, 1333}, {-20, 90});
    spray.latitudeTracks = FixtureTrack<f32>(I::Linear, {333, 1333, 2000}, {10, 60, 0});
    spray.widthTracks = FixtureTrack<f32>(I::Linear, {333, 1333}, {8, 32});
    spray.lengthTracks = FixtureTrack<f32>(I::Linear, {1333, 2000}, {40, 4});
    spray.visibilityTracks = FixtureTrack<f32>(I::None, {333, 800, 1000}, {1, 0, 1});
    model.particleEmitters2.push_back(spray);

    mdx::ParticleEmitter2 drift = FixtureSprite("Drift", 4, 2);
    drift.filterMode = 1;
    drift.emissionRateTracks = FixtureTrack<f32>(I::Linear, {0, 350, 700}, {5, 20, 5});
    drift.emissionRateTracks.globalSequenceId = 0;
    model.particleEmitters2.push_back(drift);

    model.pivotPoints = {Vector3f{0, 0, 0}, Vector3f{10, 20, 5}, Vector3f{-15, 0, 10}, Vector3f{14, 26, 30},
                         Vector3f{-20, 4, 12}};
    return model;
}

/// QuadEffect with one squirt sprite under the root whose Linear rate track goes
/// 0 -> 12 -> 0 -> 8 over the looping Stand; the renderer holds each key.
inline mdx::Model SpriteSquirtEffect() {
    using I = mdx::InterpolationType;
    mdx::Model model = QuadEffect();
    mdx::ParticleEmitter2 pe = FixtureSprite("Burst", 1, 0);
    pe.squirt = 1;
    pe.emissionRateTracks = FixtureTrack<f32>(I::Linear, {333, 500, 700, 1000}, {0, 12, 0, 8});
    model.particleEmitters2.push_back(pe);
    model.pivotPoints.push_back(Vector3f{0, 0, 10});
    return model;
}

/// QuadEffect with one sprite under the root that keeps 20000 particles alive
/// (rate 20000, life 1 s): more than the largest capacity tier holds.
inline mdx::Model SpriteFloodEffect() {
    mdx::Model model = QuadEffect();
    mdx::ParticleEmitter2 pe = FixtureSprite("Flood", 1, 0);
    pe.emissionRate = 20000.0f;
    pe.lifespan = 1.0f;
    model.particleEmitters2.push_back(pe);
    model.pivotPoints.push_back(Vector3f{0, 0, 10});
    return model;
}

/// QuadEffect with two global sequences (700, 450) that Stand's start (333) lands
/// mid-loop in. Blink's visibility is keyed on global sequence 0; Flicker hangs off
/// bone Pulse, whose geoset 0 alpha is keyed on global sequence 1; Mixed has both.
inline mdx::Model SpriteGlobalVisibilityEffect() {
    using I = mdx::InterpolationType;
    mdx::Model model = QuadEffect();
    model.globalSequences = {700, 450};

    mdx::Bone pulse;
    pulse.node.name = "Pulse";
    pulse.node.objectId = 1;
    pulse.node.parentId = 0;
    pulse.node.type = mdx::Node::NodeType::Bone;
    pulse.geosetId = 0;
    pulse.geosetAnimationId = 0;
    model.bones.push_back(pulse);

    mdx::GeosetAnimation ga;
    ga.geosetId = 0;
    ga.alphaTracks = FixtureTrack<f32>(I::None, {0, 200, 300}, {1.0f, 0.0f, 1.0f});
    ga.alphaTracks.globalSequenceId = 1;
    model.geosetAnimations.push_back(ga);

    mdx::ParticleEmitter2 blink = FixtureSprite("Blink", 2, 0);
    blink.visibilityTracks = FixtureTrack<f32>(I::None, {0, 250, 500}, {1, 0, 1});
    blink.visibilityTracks.globalSequenceId = 0;
    model.particleEmitters2.push_back(blink);

    model.particleEmitters2.push_back(FixtureSprite("Flicker", 3, 1));

    mdx::ParticleEmitter2 mixed = FixtureSprite("Mixed", 4, 1);
    mixed.visibilityTracks = blink.visibilityTracks;
    model.particleEmitters2.push_back(mixed);

    model.pivotPoints = {Vector3f{0, 0, 0}, Vector3f{10, 0, 5}, Vector3f{0, 0, 10}, Vector3f{10, 5, 10},
                         Vector3f{-10, 5, 10}};
    return model;
}

/// QuadEffect with six still squirt sprite (objectIds 1-6 under the root) that each
/// fire one particle 100 ms into Stand: speed and gravity 0, born on the pivot,
/// life 1 s, a quad wider than any frame that sees it, the `kCellsTexture`
/// flipbook. Over the first half of life the head walks cells 0-3 while colour
/// and alpha fall from white, 255 to (0.8, 0.6, 0.4), 128, which the second half
/// holds on cell 3. Blend, Additive, Modulate, Mod2X and AlphaKey draw the head
/// alone at (0, 0, 200), AlphaKey 20 units nearer -x; Tail is Blend's tail alone.
inline mdx::Model SpritePixelEffect() {
    using I = mdx::InterpolationType;
    mdx::Model model = QuadEffect();
    mdx::Texture cells;
    cells.fileName = kCellsTexture;
    model.textures.push_back(cells);
    static const char* const names[6] = {"Blend", "Additive", "Modulate", "Mod2X", "AlphaKey", "Tail"};
    for (u32 i = 0; i < 6; ++i) {
        mdx::ParticleEmitter2 pe = FixtureSprite(names[i], i + 1, 0);
        pe.filterMode = i == 5 ? 0 : i;
        pe.headOrTail = i == 5 ? 1 : 0;
        pe.textureId = 1;
        pe.squirt = 1;
        pe.emissionRateTracks = FixtureTrack<f32>(I::None, {333, 433}, {0, 1});
        pe.speed = 0.0f;
        pe.variation = 0.0f;
        pe.latitude = 0.0f;
        pe.gravity = 0.0f;
        pe.width = 0.0f;
        pe.length = 0.0f;
        pe.lifespan = 1.0f;
        pe.time = 0.5f;
        pe.segmentColor = {Vector3f{1.0f, 1.0f, 1.0f}, Vector3f{0.8f, 0.6f, 0.4f}, Vector3f{0.8f, 0.6f, 0.4f}};
        pe.segmentAlpha = {255, 128, 128};
        pe.segmentScaling = {200.0f, 200.0f, 200.0f};
        pe.headInterval = {0, 3, 1};
        pe.headDecayInterval = {3, 3, 1};
        pe.tailInterval = {3, 3, 1};
        pe.tailDecayInterval = {3, 3, 1};
        model.particleEmitters2.push_back(pe);
        model.pivotPoints.push_back(Vector3f{i == 4 ? -20.0f : 0.0f, 0.0f, 200.0f});
    }
    return model;
}

/// QuadEffect with bone `Arm` (1) under the root sliding 60 units along y over
/// Stand, and under it two squirt sprite that each fire one particle 67 ms into
/// Stand, straight up at speed 80 under gravity 50, born on the pivot (0, 0, 40)
/// and living 0.9 s, dead before the next loop's burst: `Fly` (2) in world
/// space, `Ride` (3) in model space.
inline mdx::Model SpriteSingleEffect() {
    using I = mdx::InterpolationType;
    mdx::Model model = QuadEffect();

    mdx::Bone arm;
    arm.node.name = "Arm";
    arm.node.objectId = 1;
    arm.node.parentId = 0;
    arm.node.type = mdx::Node::NodeType::Bone;
    arm.node.translationTracks = FixtureTrack<Vector3f>(I::Linear, {333, 1333}, {{0, 0, 0}, {0, 60, 0}});
    model.bones.push_back(arm);
    model.pivotPoints.push_back(Vector3f{0, 0, 40});

    for (u32 i = 0; i < 2; ++i) {
        mdx::ParticleEmitter2 pe = FixtureSprite(i == 0 ? "Fly" : "Ride", 2 + i, 1);
        if (i == 1)
            pe.node.flags = mdx::Node::NodeFlag::ModelSpace;
        pe.squirt = 1;
        pe.emissionRateTracks = FixtureTrack<f32>(I::None, {333, 400}, {0, 1});
        pe.speed = 80.0f;
        pe.variation = 0.0f;
        pe.latitude = 0.0f;
        pe.gravity = 50.0f;
        pe.width = 0.0f;
        pe.length = 0.0f;
        pe.lifespan = 0.9f;
        model.particleEmitters2.push_back(pe);
        model.pivotPoints.push_back(Vector3f{0, 0, 40});
    }
    return model;
}

/// QuadEffect with the Cells texture whole (1x1 flipbook) and three Blend sprite
/// under the root, pivots at (100, 0, 50), each node turned 90 degrees about
/// (1, 1, 0) so that it squirts one particle along the WC3 XY plane 100 ms into
/// Stand, without gravity: `Fast` (1) and `Slow` (2) XY-quad heads, 32 units
/// wide, at speed 30 and 0.05 (under the renderer's 1e-6 in squared metres,
/// over it in squared WC3 units); `Tail` (3) a tail only, 8 units wide, at
/// speed 30 with tail length 1.5.
inline mdx::Model SpriteOrientEffect() {
    using I = mdx::InterpolationType;
    using F = mdx::Node::NodeFlag;
    mdx::Model model = QuadEffect();
    mdx::Texture cells;
    cells.fileName = kCellsTexture;
    model.textures.push_back(cells);
    static const char* const names[3] = {"Fast", "Slow", "Tail"};
    for (u32 i = 0; i < 3; ++i) {
        mdx::ParticleEmitter2 pe = FixtureSprite(names[i], i + 1, 0);
        pe.node.flags = i == 2 ? F::None : F::XYQuad;
        pe.node.rotationTracks =
            FixtureTrack<Quaternion>(I::Linear, {333, 1333}, {AxisAngle({1, 1, 0}, 90), AxisAngle({1, 1, 0}, 90)});
        pe.filterMode = 0;
        pe.headOrTail = i == 2 ? 1 : 0;
        pe.textureId = 1;
        pe.rows = 1;
        pe.columns = 1;
        pe.squirt = 1;
        pe.emissionRateTracks = FixtureTrack<f32>(I::None, {333, 433}, {0, 1});
        pe.speed = i == 1 ? 0.05f : 30.0f;
        pe.variation = 0.0f;
        pe.latitude = 0.0f;
        pe.gravity = 0.0f;
        pe.width = 0.0f;
        pe.length = 0.0f;
        pe.lifespan = 0.9f;
        pe.tailLength = 1.5f;
        pe.segmentColor = {Vector3f{1, 1, 1}, Vector3f{1, 1, 1}, Vector3f{1, 1, 1}};
        pe.segmentAlpha = {255, 255, 255};
        const f32 half = i == 2 ? 4.0f : 16.0f;
        pe.segmentScaling = {half, half, half};
        pe.headInterval = {0, 0, 1};
        pe.headDecayInterval = {0, 0, 1};
        pe.tailInterval = {0, 0, 1};
        pe.tailDecayInterval = {0, 0, 1};
        model.particleEmitters2.push_back(pe);
        model.pivotPoints.push_back(Vector3f{100, 0, 50});
    }
    return model;
}

/// The model for the statistical frame comparison of particles: CompareEffect's
/// camera `Camera01`, QuadEffect's quad moved behind the camera so only particles
/// show, and one sequence `Stand` (0-2000, looping) that slides bone `Mover` (1)
/// along x from -60 to 60 and back. Under it, both on the `kCellsTexture` 2x2
/// flipbook: `Smoke` (2), Blend, head only, in model space, so it rides with the
/// bone; `Glow` (3), Additive, head and tail, in world space, so it trails behind.
inline mdx::Model SpriteCompareEffect() {
    using I = mdx::InterpolationType;
    mdx::Model model = QuadEffect();
    model.modelName = "sprite_compare_effect";
    model.sequences.clear();
    mdx::Sequence stand;
    stand.name = "Stand";
    stand.intervalStart = 0;
    stand.intervalEnd = 2000;
    stand.flags = mdx::Sequence::Flag::None;
    model.modelExtent.minimum = Vector3f{-160, -40, 0};
    model.modelExtent.maximum = Vector3f{160, 40, 160};
    model.modelExtent.boundsRadius = 200.0f;
    stand.extent = model.modelExtent;
    model.sequences.push_back(stand);
    for (Vector3f& v : model.geosets[0].vertexPositions)
        v = Vector3f{v.x, -1000.0f, v.y};

    mdx::Texture cells;
    cells.fileName = kCellsTexture;
    model.textures.push_back(cells);

    mdx::Bone mover;
    mover.node.name = "Mover";
    mover.node.objectId = 1;
    mover.node.parentId = 0;
    mover.node.type = mdx::Node::NodeType::Bone;
    mover.node.translationTracks =
        FixtureTrack<Vector3f>(I::Linear, {0, 1000, 2000}, {{-60, 0, 0}, {60, 0, 0}, {-60, 0, 0}});
    model.bones.push_back(mover);
    model.pivotPoints.push_back(Vector3f{0, 0, 20});

    static const char* const names[2] = {"Smoke", "Glow"};
    for (u32 i = 0; i < 2; ++i) {
        mdx::ParticleEmitter2 pe = FixtureSprite(names[i], 2 + i, 1);
        pe.node.flags = i == 0 ? mdx::Node::NodeFlag::ModelSpace : mdx::Node::NodeFlag::None;
        pe.filterMode = i;
        pe.headOrTail = i == 0 ? 0 : 2;
        pe.textureId = 1;
        pe.rows = 2;
        pe.columns = 2;
        pe.emissionRate = i == 0 ? 20.0f : 14.0f;
        pe.speed = i == 0 ? 50.0f : 80.0f;
        pe.variation = 0.2f;
        pe.latitude = i == 0 ? 15.0f : 35.0f;
        pe.gravity = i == 0 ? -10.0f : 30.0f;
        pe.lifespan = i == 0 ? 1.4f : 1.0f;
        pe.tailLength = 0.8f;
        pe.time = 0.5f;
        if (i == 0) {
            pe.segmentColor = {Vector3f{0.9f, 0.9f, 0.9f}, Vector3f{0.6f, 0.7f, 0.8f}, Vector3f{0.3f, 0.3f, 0.4f}};
            pe.segmentAlpha = {200, 160, 0};
            pe.segmentScaling = {10.0f, 24.0f, 34.0f};
        } else {
            pe.segmentColor = {Vector3f{1.0f, 0.8f, 0.3f}, Vector3f{1.0f, 0.4f, 0.1f}, Vector3f{0.4f, 0.1f, 0.0f}};
            pe.segmentAlpha = {255, 200, 0};
            pe.segmentScaling = {8.0f, 12.0f, 4.0f};
        }
        pe.headInterval = {0, 3, 1};
        pe.headDecayInterval = {3, 3, 1};
        pe.tailInterval = {0, 3, 1};
        pe.tailDecayInterval = {3, 3, 1};
        model.particleEmitters2.push_back(pe);
        model.pivotPoints.push_back(Vector3f{i == 0 ? -20.0f : 20.0f, 0, 20});
    }

    mdx::Camera camera;
    camera.name = "Camera01";
    camera.position = Vector3f{0, -400, 60};
    camera.targetPosition = Vector3f{0, 0, 60};
    camera.fieldOfView = 0.9f;
    camera.nearClippingPlane = 16.0f;
    camera.farClippingPlane = 2000.0f;
    model.cameras.push_back(camera);
    return model;
}

/// A material with one layer of MDX filter mode @p filterMode on texture 0.
inline mdx::Material FixtureRibbonMaterial(u32 filterMode) {
    mdx::Material material;
    mdx::Layer layer;
    layer.filterMode = static_cast<mdx::Layer::FilterMode>(filterMode);
    layer.textureId = 0;
    layer.alpha = 1.0f;
    material.layers.push_back(layer);
    return material;
}

inline mdx::RibbonEmitter FixtureRibbon(const char* name, u32 objectId, u32 parentId, u32 materialId) {
    mdx::RibbonEmitter rb;
    rb.node.name = name;
    rb.node.objectId = objectId;
    rb.node.parentId = parentId;
    rb.node.type = mdx::Node::NodeType::RibbonEmitter;
    rb.heightAbove = 20.0f;
    rb.heightBelow = 10.0f;
    rb.alpha = 0.8f;
    rb.color = Vector3f{1.0f, 0.5f, 0.25f};
    rb.lifespan = 0.6f;
    rb.emissionRate = 30;
    rb.rows = 2;
    rb.columns = 3;
    rb.materialId = materialId;
    rb.gravity = 50.0f;
    rb.textureSlot = 1;
    return rb;
}

/// QuadEffect with global sequence 0 (700 ms) and, under the root:
///   - bone `Swing` (1), turning 90 degrees about z and sliding along x over
///     Stand, and under it the Additive ribbon `Trail` (2), rows 2, columns 3,
///     with above (Linear), below (Hermite), alpha (Linear), colour (Linear,
///     blue first), slot (stepped 0 -> 4 -> 5) and visibility (a zero in the
///     middle) keyed over Stand alone;
///   - the Blend ribbon `Wisp` (3), lifespan 0.1 (the simulation floors it),
///     rate 200, no gravity, its alpha on the global sequence.
inline mdx::Model RibbonEffect() {
    using I = mdx::InterpolationType;
    mdx::Model model = QuadEffect();
    model.globalSequences = {700};
    model.materials.push_back(FixtureRibbonMaterial(3));
    model.materials.push_back(FixtureRibbonMaterial(2));

    mdx::Bone swing;
    swing.node.name = "Swing";
    swing.node.objectId = 1;
    swing.node.parentId = 0;
    swing.node.type = mdx::Node::NodeType::Bone;
    swing.node.rotationTracks = FixtureTrack<Quaternion>(I::Linear, {333, 833, 1333},
                                                         {Quaternion{0, 0, 0, 1}, AxisAngle({0, 0, 1}, 90),
                                                          Quaternion{0, 0, 0, 1}});
    swing.node.translationTracks =
        FixtureTrack<Vector3f>(I::Linear, {333, 1333}, {Vector3f{0, 0, 0}, Vector3f{80, 0, 20}});
    model.bones.push_back(swing);

    mdx::RibbonEmitter trail = FixtureRibbon("Trail", 2, 1, 1);
    trail.heightAboveTracks = FixtureTrack<f32>(I::Linear, {333, 1333}, {10.0f, 40.0f});
    trail.heightBelowTracks = FixtureTrack<f32>(I::Hermite, {333, 900, 1333}, {5.0f, 25.0f, 8.0f},
                                                {0.0f, 30.0f, -10.0f}, {12.0f, 30.0f, 0.0f});
    trail.alphaTracks = FixtureTrack<f32>(I::Linear, {333, 1333}, {1.0f, 0.2f});
    trail.colorTracks = FixtureTrack<Vector3f>(I::Linear, {333, 1333},
                                               {Vector3f{0.1f, 0.5f, 0.9f}, Vector3f{0.7f, 0.3f, 0.0f}});
    trail.textureSlotTracks = FixtureTrack<u32>(I::None, {333, 600, 900}, {0u, 4u, 5u});
    trail.visibilityTracks = FixtureTrack<f32>(I::None, {333, 800, 1000}, {1.0f, 0.0f, 1.0f});
    model.ribbonEmitters.push_back(trail);

    mdx::RibbonEmitter wisp = FixtureRibbon("Wisp", 3, 0, 2);
    wisp.lifespan = 0.1f;
    wisp.emissionRate = 200;
    wisp.gravity = 0.0f;
    wisp.rows = 1;
    wisp.columns = 1;
    wisp.alphaTracks = FixtureTrack<f32>(I::Linear, {0, 350, 700}, {0.1f, 1.0f, 0.1f});
    wisp.alphaTracks.globalSequenceId = 0;
    model.ribbonEmitters.push_back(wisp);

    model.pivotPoints = {Vector3f{0, 0, 0}, Vector3f{0, 0, 30}, Vector3f{40, 0, 30}, Vector3f{-10, 5, 15}};
    return model;
}

/// QuadEffect with one ribbon under the root of MDX filter mode @p filterMode.
inline mdx::Model RibbonModeEffect(u32 filterMode) {
    mdx::Model model = QuadEffect();
    model.materials.push_back(FixtureRibbonMaterial(filterMode));
    model.ribbonEmitters.push_back(FixtureRibbon("Mode", 1, 0, 1));
    model.pivotPoints.push_back(Vector3f{0, 0, 10});
    return model;
}

inline mdx::ParticleEmitter FixtureModelEmitter(const char* name, u32 objectId, u32 parentId, const char* child) {
    mdx::ParticleEmitter pe;
    pe.node.name = name;
    pe.node.objectId = objectId;
    pe.node.parentId = parentId;
    pe.node.type = mdx::Node::NodeType::ParticleEmitter;
    pe.emissionRate = 6.0f;
    pe.gravity = 30.0f;
    pe.longitude = 0.4f;
    pe.latitude = 0.6f;
    pe.spawnModelFileName = child;
    pe.lifespan = 0.9f;
    pe.initialVelocity = 80.0f;
    return pe;
}

/// QuadEffect with global sequence 0 (700 ms) and, under the root:
///   - bone `Arm` (1) sliding along x over Stand, and under it the model emitter `Spit` (3)
///     spawning `Effects\\Child.mdx`, with Linear rate, Hermite speed, Linear
///     latitude, longitude, gravity and lifespan and a stepped visibility with a
///     zero in the middle of Stand;
///   - bone `Gate` (2), gated by geoset 0's animation (alpha 0 over 700-900), and
///     under it the model emitter `Drip` (4) spawning `Effects\\Drop.mdl`, its rate on the
///     global sequence;
///   - the model emitter `Mute` (5) under the root, with no spawn model.
inline mdx::Model ModelEmitterEffect() {
    using I = mdx::InterpolationType;
    mdx::Model model = QuadEffect();
    model.globalSequences = {700};

    mdx::Bone arm;
    arm.node.name = "Arm";
    arm.node.objectId = 1;
    arm.node.parentId = 0;
    arm.node.type = mdx::Node::NodeType::Bone;
    arm.node.translationTracks = FixtureTrack<Vector3f>(I::Linear, {333, 1333}, {{0, 0, 0}, {60, 0, 10}});
    model.bones.push_back(arm);

    mdx::Bone gate;
    gate.node.name = "Gate";
    gate.node.objectId = 2;
    gate.node.parentId = 0;
    gate.node.type = mdx::Node::NodeType::Bone;
    gate.geosetId = 0;
    gate.geosetAnimationId = 0;
    model.bones.push_back(gate);

    mdx::GeosetAnimation ga;
    ga.geosetId = 0;
    ga.alphaTracks = FixtureTrack<f32>(I::None, {333, 700, 900}, {1.0f, 0.0f, 1.0f});
    model.geosetAnimations.push_back(ga);

    mdx::ParticleEmitter spit = FixtureModelEmitter("Spit", 3, 1, "Effects\\Child.mdx");
    spit.emissionRateTracks = FixtureTrack<f32>(I::Linear, {0, 333, 833, 1333, 1800}, {3, 0, 40, 10, 25});
    spit.speedTracks = FixtureTrack<f32>(I::Hermite, {333, 1000, 1333}, {50, 150, 80}, {0, 120, -40}, {60, 120, 0});
    spit.latitudeTracks = FixtureTrack<f32>(I::Linear, {333, 1333}, {0.1f, 1.2f});
    spit.longitudeTracks = FixtureTrack<f32>(I::Linear, {333, 1333, 2000}, {0.0f, 2.5f, 0.5f});
    spit.gravityTracks = FixtureTrack<f32>(I::Linear, {333, 1333}, {-20, 90});
    spit.lifespanTracks = FixtureTrack<f32>(I::Linear, {333, 1333}, {0.5f, 1.5f});
    spit.visibilityTracks = FixtureTrack<f32>(I::None, {333, 800, 1000}, {1, 0, 1});
    model.particleEmitters.push_back(spit);

    mdx::ParticleEmitter drip = FixtureModelEmitter("Drip", 4, 2, "Effects\\Drop.mdl");
    drip.emissionRateTracks = FixtureTrack<f32>(I::Linear, {0, 350, 700}, {5, 20, 5});
    drip.emissionRateTracks.globalSequenceId = 0;
    model.particleEmitters.push_back(drip);

    model.particleEmitters.push_back(FixtureModelEmitter("Mute", 5, 0, ""));

    model.pivotPoints = {Vector3f{0, 0, 0}, Vector3f{10, 20, 5}, Vector3f{-15, 0, 10}, Vector3f{14, 26, 30},
                         Vector3f{-20, 4, 12}, Vector3f{0, 0, 40}};
    return model;
}

inline mdx::EventObject FixtureEvent(const char* name, u32 objectId, u32 parentId, std::vector<u32> keys,
                                     u32 globalSequenceId = 0xFFFFFFFFu) {
    mdx::EventObject ev;
    ev.node.name = name;
    ev.node.objectId = objectId;
    ev.node.parentId = parentId;
    ev.node.type = mdx::Node::NodeType::EventObject;
    ev.globalSequenceId = globalSequenceId;
    ev.eventTrackTimes = std::move(keys);
    return ev;
}

/// QuadEffect (Birth 0-333, Stand 333-1333, Death 1333-2000) with global sequence 0
/// and event nodes named as the game names them (kind, a separator, the id)
/// (500 ms); under the root:
///   - `SPNxEBlood` (1): keys on Birth's first ms, inside Birth, on the shared edge
///     of Birth and Stand, inside Stand, on the shared edge of Stand and Death, and
///     past every clip;
///   - `SNDxFoot` (2): two keys on the same ms of Stand;
///   - `SPLxBlot` (3) on the global sequence: on 0, inside, on its last ms and past
///     its end;
///   - `FPTxStep` (4) with no keys; `UBRxScar` (5) keyed past every clip;
///   - `XYZxWhat` (6), a kind the viewer does not know, keyed in Stand;
///   - `SPNxNope` (7), an id SpawnData.slk lacks.
inline mdx::Model EventEffect() {
    mdx::Model model = QuadEffect();
    model.globalSequences = {500};
    model.eventObjects.push_back(FixtureEvent("SPNxEBlood", 1, 0, {0, 200, 333, 900, 1333, 2100}));
    model.eventObjects.push_back(FixtureEvent("SNDxFoot", 2, 0, {500, 500}));
    model.eventObjects.push_back(FixtureEvent("SPLxBlot", 3, 0, {0, 250, 499, 600}, 0));
    model.eventObjects.push_back(FixtureEvent("FPTxStep", 4, 0, {}));
    model.eventObjects.push_back(FixtureEvent("UBRxScar", 5, 0, {2500}));
    model.eventObjects.push_back(FixtureEvent("XYZxWhat", 6, 0, {400}));
    model.eventObjects.push_back(FixtureEvent("SPNxNope", 7, 0, {700}));
    model.pivotPoints = {Vector3f{0, 0, 0},  Vector3f{5, 0, 0},  Vector3f{0, 5, 0},  Vector3f{0, 0, 5},
                         Vector3f{1, 1, 1},  Vector3f{2, 2, 2},  Vector3f{3, 3, 3},  Vector3f{4, 4, 4}};
    return model;
}

/// `Splats\SpawnData.slk` as the game writes it: the id in column 1, the model in
/// the `Model` column, `.mdl` paths. `EBlood`'s id in a different case.
inline std::vector<u8> SpawnDataSlk() {
    const std::string text = "ID;PWXL;N;E\r\n"
                             "C;Y1;X1;K\"Name\"\r\n"
                             "C;X2;K\"Model\"\r\n"
                             "C;Y2;X1;K\"eblood\"\r\n"
                             "C;X2;K\"Objects\\Spawnmodels\\Blood\\Blood.mdl\"\r\n"
                             "C;Y3;X1;K\"Other\"\r\n"
                             "C;X2;K\"Objects\\Other.mdx\"\r\n"
                             "E\r\n";
    return std::vector<u8>(text.begin(), text.end());
}

/// QuadEffect with one model emitter per path of @p children under the root (`Spawn0`,
/// `Spawn1`, ... from object id 1) and, for each id of @p spawnEvents, an SPN
/// event keyed on Stand's first ms after them.
inline mdx::Model SpawnerEffect(const std::vector<std::string>& children,
                                const std::vector<std::string>& spawnEvents = {}) {
    mdx::Model model = QuadEffect();
    u32 id = 1;
    for (const std::string& child : children) {
        const std::string name = "Spawn" + std::to_string(id - 1);
        model.particleEmitters.push_back(FixtureModelEmitter(name.c_str(), id++, 0, child.c_str()));
        model.pivotPoints.push_back(Vector3f{0, 0, 10});
    }
    for (const std::string& spn : spawnEvents) {
        const std::string name = "SPNx" + spn;
        model.eventObjects.push_back(FixtureEvent(name.c_str(), id++, 0, {333}));
        model.pivotPoints.push_back(Vector3f{0, 0, 20});
    }
    return model;
}

} // namespace unity_fixtures
