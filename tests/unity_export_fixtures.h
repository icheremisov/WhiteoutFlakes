#pragma once

// Synthetic models for the Unity export tests: built in code, no game assets.

#include "io/mdx_model_adapter.h"
#include "whiteout/flakes/content_provider.h"

#include <whiteout/models/mdx/types.h>
#include <whiteout/textures/png/writer.h>
#include <whiteout/textures/texture.h>

#include <map>
#include <string>
#include <vector>

namespace unity_fixtures {

using namespace whiteout;
using namespace whiteout::flakes;

/// Serves named files from memory as PNGs; anything else is missing.
class MemoryProvider final : public io::IContentProvider {
public:
    std::map<std::string, std::vector<u8>> files;

    io::RequestId Request(const io::ContentRef& ref, io::CompletionCallback done) override {
        io::RequestResult result;
        if (const auto it = files.find(ref.path); it != files.end()) {
            result.data = it->second;
            result.ok = true;
            result.actualExt = ".png";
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

/// QuadEffect plus one PE2 and one ribbon node, which stage 1 does not export.
inline mdx::Model QuadEffectWithEmitters() {
    mdx::Model model = QuadEffect();
    mdx::ParticleEmitter2 pe2;
    pe2.node.name = "Sparks";
    pe2.node.objectId = 1;
    pe2.node.parentId = 0;
    pe2.node.type = mdx::Node::NodeType::ParticleEmitter2;
    model.particleEmitters2.push_back(pe2);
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

} // namespace unity_fixtures
