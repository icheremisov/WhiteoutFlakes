#include "unity_export.h"
#include "unity_clips.h"
#include "unity_materials.h"
#include "unity_nodes.h"
#include "unity_report.h"
#include "unity_space.h"

#include "../interchange_export.h"
#include "../texture_io.h"

#include "io/mdx_model_adapter.h"
#include "io/wem/wem_import.h"
#include "whiteout/flakes/util/path_utf8.h"
#include "whiteout/flakes/util/team_glow_data.h"

#include <whiteout/models/fbx/fbx.h>
#include <whiteout/models/gltf/json.h>
#include <whiteout/models/wem/fbx_converter.h>

#include <fstream>
#include <iterator>

namespace whiteout::flakes::tools::unity_export {

namespace {

namespace wem = ::whiteout::models::wem;
namespace fbx = ::whiteout::models::fbx;
namespace json = ::whiteout::models::gltf::json;

constexpr const char* kTextureFolder = "textures";

/// The textures an earlier export's `.wc3fx` says it wrote, as folder-relative paths.
std::vector<std::string> PreviousTextures(const std::filesystem::path& wc3fx) {
    std::vector<std::string> files;
    std::ifstream in(wc3fx, std::ios::binary);
    if (!in)
        return files;
    const std::string text{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
    const json::ParseResult parsed = json::Parse(text);
    if (!parsed.ok())
        return files;
    const json::Value& textures = parsed.value->arrayOf("textures");
    for (usize i = 0; i < textures.size(); ++i)
        if (const std::string png = textures.at(i).stringOf("png"); !png.empty())
            files.push_back(png);
    return files;
}

/// Only a bare `textures/<name>`: a hand-edited `.wc3fx` must not point the
/// cleanup out of the folder.
bool IsOwnTexture(const std::string& relative) {
    const std::string prefix = std::string(kTextureFolder) + "/";
    return relative.rfind(prefix, 0) == 0 && relative.find("..") == std::string::npos &&
           relative.find('\\') == std::string::npos && relative.find('/', prefix.size()) == std::string::npos;
}

bool WriteText(const std::filesystem::path& path, const std::string& text) {
    return WriteFileCreatingDirs(path, {reinterpret_cast<const u8*>(text.data()), text.size()});
}

/// Emitters and events are not exported in stage 1; each node says so.
void ReportUnexportedNodes(const mdx::Model& model, UnityReport& report) {
    for (const auto& emitter : model.particleEmitters2)
        report.Add("node", "PE2 " + emitter.node.name, "not exported in stage 1");
    for (const auto& emitter : model.ribbonEmitters)
        report.Add("node", "ribbon " + emitter.node.name, "not exported in stage 1");
    for (const auto& emitter : model.particleEmitters)
        report.Add("node", "PE1 " + emitter.node.name, "not exported in stage 1");
    for (const auto& event : model.eventObjects)
        report.Add("node", "event " + event.node.name, "not exported in stage 1");
}

/// `mode` of a node's billboard, in the renderer's order (`BillboardStack`,
/// mdx_animation.cpp): the full billboard wins over any locked axis.
const char* BillboardMode(u32 flags) {
    using Flag = mdx::Node::NodeFlag;
    const auto has = [flags](Flag flag) { return (flags & static_cast<u32>(flag)) != 0; };
    if (has(Flag::Billboarded))
        return "full";
    if (has(Flag::BillboardedLockX))
        return "lockX";
    if (has(Flag::BillboardedLockY))
        return "lockY";
    return has(Flag::BillboardedLockZ) ? "lockZ" : "none";
}

json::Value Vec(const Vector3f& v) {
    json::Value out = json::Value::array();
    for (const f32 c : {v.x, v.y, v.z})
        out.push(json::Value::number(c));
    return out;
}

json::Value NodesJson(const UnityNodeTable& table) {
    using Flag = mdx::Node::NodeFlag;
    json::Value nodes = json::Value::array();
    for (const UnityNode& node : table.nodes) {
        const auto has = [&node](Flag flag) { return (node.flags & static_cast<u32>(flag)) != 0; };
        json::Value entry = json::Value::object();
        entry.set("name", json::Value::string(node.name));
        entry.set("parent", json::Value::number(node.parent));
        entry.set("kind", json::Value::string(node.kind));
        json::Value billboard = json::Value::object();
        billboard.set("mode", json::Value::string(BillboardMode(node.flags)));
        billboard.set("cameraAnchored", json::Value::boolean(has(Flag::CameraAnchored)));
        entry.set("billboard", std::move(billboard));
        json::Value inherit = json::Value::object();
        inherit.set("t", json::Value::boolean(has(Flag::DontInheritTranslation)));
        inherit.set("r", json::Value::boolean(has(Flag::DontInheritRotation)));
        inherit.set("s", json::Value::boolean(has(Flag::DontInheritScaling)));
        entry.set("dontInherit", std::move(inherit));
        json::Value bind = json::Value::object();
        bind.set("t", Vec(node.bindT));
        json::Value r = json::Value::array();
        for (const f32 c : {node.bindR.x, node.bindR.y, node.bindR.z, node.bindR.w})
            r.push(json::Value::number(c));
        bind.set("r", std::move(r));
        bind.set("s", Vec(node.bindS));
        entry.set("bind", std::move(bind));
        nodes.push(std::move(entry));
    }
    return nodes;
}

/// Replaceable 1 or 2 in @p team's colour: the viewer's 4x4 swatch, or its decoded glow.
::whiteout::textures::Texture TeamTexture(u32 replaceableId, const std::array<u8, 3>& team) {
    using ::whiteout::textures::PixelFormat;
    using ::whiteout::textures::Texture;
    if (replaceableId == 2) {
        i32 w = 0, h = 0;
        const std::vector<u8> pixels = io::DecodeTeamGlow(team[0], team[1], team[2], w, h);
        Texture out = Texture::create2D(PixelFormat::RGBA8, static_cast<u32>(w), static_cast<u32>(h), 1);
        std::copy(pixels.begin(), pixels.end(), out.mipData(0).begin());
        return out;
    }
    Texture out = Texture::create2D(PixelFormat::RGBA8, 4, 4, 1);
    const std::span<u8> pixels = out.mipData(0);
    for (usize p = 0; p + 3 < pixels.size(); p += 4) {
        pixels[p] = team[0];
        pixels[p + 1] = team[1];
        pixels[p + 2] = team[2];
        pixels[p + 3] = 255;
    }
    return out;
}

json::Value GeosetsJson(const UnityNodeTable& table) {
    json::Value geosets = json::Value::array();
    for (usize g = 0; g < table.geosetMeshNames.size(); ++g) {
        json::Value entry = json::Value::object();
        entry.set("mesh", json::Value::string(table.geosetMeshNames[g]));
        entry.set("skinned", json::Value::boolean(table.geosetSkinned[g]));
        geosets.push(std::move(entry));
    }
    return geosets;
}

} // namespace

UnityExportResult ExportModelAsUnity(const ExportSubject& subject, const UnityExportOptions& options) {
    UnityExportResult result;
    result.folder = subject.outPath;
    const auto* adapter = dynamic_cast<const io::MdxModelAdapter*>(subject.source);
    if (adapter == nullptr) {
        result.error = "unity export: classic MDX only";
        return result;
    }

    UnityReport report;
    ReportUnexportedNodes(adapter->SourceModel(), report);

    // The FBX carries the bind pose: every clip is dropped before it is written.
    ConversionReport conversion;
    InterchangeStaging staging;
    staging.units = wem::LengthUnit::Centimetre;
    const std::array<u8, 3> player = PlayerColor(options.teamColor);
    staging.teamColor = player[0] | (player[1] << 8) | (player[2] << 16);
    if (options.teamColor >= 12)
        report.Add("option", "teamColor", "player " + std::to_string(options.teamColor) + " is not one of 0-11; red is used");
    staging.clips = options.clips;
    ExportSubject probe = subject;
    probe.outPath = subject.outPath / io::FsPathFromUtf8(subject.modelName + ".fbx");
    // The staged document names its clips; a second staging, after the first,
    // knows which to drop.
    StagedInterchange staged = StageInterchangeExport(probe, staging, conversion);
    if (!staged.document) {
        result.error = conversion.error.empty() ? "the model could not be staged" : conversion.error;
        return result;
    }
    staging.clips.clear();
    for (u32 c = 0; c < staged.document->clips.size(); ++c)
        staging.clips.push_back({c, false, {}});
    staged = StageInterchangeExport(probe, staging, conversion);
    if (!staged.document) {
        result.error = conversion.error.empty() ? "the model could not be staged" : conversion.error;
        return result;
    }

    const UnityNodeTable nodeTable =
        BuildNodeTable(adapter->SourceModel(), *staged.document, UnitySpace{options.unitScale}, report);

    wem::FbxWriteOptions write;
    write.axes = wem::AxisPreset::YUp;
    write.version = 7400;
    write.triangulate = true;
    write.unitScaleFactor = 1.0;
    const wem::FbxConverter converter;
    wem::Result<wem::FbxExport> converted = converter.toFbx(*staged.document, staged.profile, write);
    if (!converted.ok()) {
        result.error = "the FBX conversion refused";
        return result;
    }
    const wem::FbxExport exported = converted.take();

    // Textures: the exporter's own earlier files go first, nothing else does.
    const std::filesystem::path wc3fxPath = subject.outPath / io::FsPathFromUtf8(subject.modelName + ".wc3fx");
    for (const std::string& stale : PreviousTextures(wc3fxPath)) {
        if (!IsOwnTexture(stale))
            continue;
        std::error_code ec;
        std::filesystem::remove(subject.outPath / io::FsPathFromUtf8(stale), ec);
    }
    const mdx::Model& source = adapter->SourceModel();
    const std::array<u8, 3> team = PlayerColor(options.teamColor);
    json::Value textures = json::Value::array();
    // Every texture of the model, not only the ones the FBX's materials name:
    // the layers of the `.wc3fx` read them all, by the model's own index.
    wem::InterchangeImageNames names(*staged.document);
    for (u32 t = 0; t < source.textures.size(); ++t) {
        const mdx::Texture& texture = source.textures[t];
        const bool staged_ = t < staged.document->textures.size();
        const std::string name = staged_ ? names.nameFor(t) : "texture" + std::to_string(t) + ".png";
        const std::string from = staged_ ? wem::Describe(staged.document->textures[t]) : name;
        json::Value entry = json::Value::object();
        EncodedTexture png;
        if (texture.replaceableId == 0) {
            for (const wem::InterchangeImage& image : names.images())
                if (image.texture == t) {
                    png = EncodeInterchangeImage(staged, subject.provider, image);
                    break;
                }
        } else if (texture.replaceableId == 1 || texture.replaceableId == 2) {
            png = EncodePng(TeamTexture(texture.replaceableId, team), NormalPacking::None);
        } else {
            report.Add("texture", from,
                       "replaceable " + std::to_string(texture.replaceableId) +
                           ": not resolved; the importer substitutes a fallback");
        }
        if (texture.replaceableId > 2) {
            // No file: the importer's fallback stands in.
        } else if (!png) {
            report.Add("texture", from, "not found or not readable (" + png.problem + "); the importer substitutes a fallback");
        } else {
            const std::string relative = std::string(kTextureFolder) + "/" + name;
            if (WriteFileCreatingDirs(subject.outPath / io::FsPathFromUtf8(relative), png.bytes))
                entry.set("png", json::Value::string(relative));
            else
                report.Add("texture", from, "could not write " + relative);
        }
        // The sampler's wrap bits, as SamplerAssetManager::WrapVariant reads them.
        const u32 wrap = static_cast<u32>(texture.flags);
        entry.set("wrapU", json::Value::boolean((wrap & 1u) != 0));
        entry.set("wrapV", json::Value::boolean((wrap & 2u) != 0));
        entry.set("replaceable", json::Value::number(texture.replaceableId));
        entry.set("source", json::Value::string(from));
        textures.push(std::move(entry));
    }

    if (!WriteFileCreatingDirs(subject.outPath / io::FsPathFromUtf8(subject.modelName + ".fbx"),
                               fbx::WriteBinary(exported.file))) {
        result.error = "could not write the FBX";
        return result;
    }

    json::Value doc = json::Value::object();
    doc.set("schemaVersion", json::Value::number(1));
    doc.set("generator", json::Value::string("WhiteoutFlakes"));
    doc.set("unitScale", json::Value::number(options.unitScale));
    // The FBX writer states V upward (`1 - v`, WhiteoutLib fbx_export.cpp:613).
    doc.set("uvFlipV", json::Value::boolean(true));
    doc.set("textures", std::move(textures));
    doc.set("nodes", NodesJson(nodeTable));
    doc.set("geosets", GeosetsJson(nodeTable));
    const UnitySpace space{options.unitScale};
    const auto clipsJson = [](const std::vector<UnityClip>& clips) {
        json::Value out = json::Value::array();
        for (const UnityClip& clip : clips)
            out.push(ClipToJson(clip));
        return out;
    };
    doc.set("sequences", clipsJson(BakeSequences(source, nodeTable, space, options, report)));
    doc.set("globalSequences", clipsJson(BakeGlobalSequences(source, nodeTable, space, options, report)));
    doc.set("layers",
            LayersJson(source, const_cast<io::MdxModelAdapter*>(adapter)->GetMaterials(), options, report));
    doc.set("cameras", json::Value::array());
    json::Value lines = json::Value::array();
    std::string reportText;
    for (const std::string& line : report.Lines()) {
        lines.push(json::Value::string(line));
        reportText += line + "\n";
    }
    doc.set("report", std::move(lines));

    if (!WriteText(wc3fxPath, json::Write(doc)) || !WriteText(subject.outPath / "report.txt", reportText)) {
        result.error = "could not write the package files";
        return result;
    }
    result.report = report.Lines();
    result.ok = true;
    return result;
}

} // namespace whiteout::flakes::tools::unity_export
