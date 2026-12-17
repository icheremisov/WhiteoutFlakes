#include "unity_export.h"
#include "unity_clips.h"
#include "unity_nodes.h"
#include "unity_report.h"
#include "unity_space.h"

#include "../interchange_export.h"
#include "../texture_io.h"

#include "io/mdx_model_adapter.h"
#include "io/wem/wem_import.h"
#include "whiteout/flakes/util/path_utf8.h"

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
        if (textures.at(i).boolOf("written"))
            files.push_back(textures.at(i).stringOf("file"));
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
    staging.teamColor = options.teamColor;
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
    json::Value textures = json::Value::array();
    // Every texture of the document, not only the ones the FBX's materials
    // name: the layers of the `.wc3fx` read them all.
    wem::InterchangeImageNames names(*staged.document);
    for (u32 t = 0; t < staged.document->textures.size(); ++t)
        names.nameFor(t);
    for (const wem::InterchangeImage& image : names.images()) {
        const std::string source = image.texture < staged.document->textures.size()
                                       ? wem::Describe(staged.document->textures[image.texture])
                                       : image.name;
        const std::string relative = std::string(kTextureFolder) + "/" + image.name;
        bool written = false;
        const EncodedTexture png = EncodeInterchangeImage(staged, subject.provider, image);
        if (!png) {
            report.Add("texture", source, "not found or not readable (" + png.problem + "); the importer substitutes a fallback");
        } else if (!WriteFileCreatingDirs(subject.outPath / io::FsPathFromUtf8(relative), png.bytes)) {
            report.Add("texture", source, "could not write " + relative);
        } else {
            written = true;
        }
        json::Value entry = json::Value::object();
        entry.set("file", json::Value::string(relative));
        entry.set("source", json::Value::string(source));
        entry.set("written", json::Value::boolean(written));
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
    const mdx::Model& source = adapter->SourceModel();
    doc.set("sequences", clipsJson(BakeSequences(source, nodeTable, space, options, report)));
    doc.set("globalSequences", clipsJson(BakeGlobalSequences(source, nodeTable, space, options, report)));
    for (const char* key : {"layers", "cameras"})
        doc.set(key, json::Value::array());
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
