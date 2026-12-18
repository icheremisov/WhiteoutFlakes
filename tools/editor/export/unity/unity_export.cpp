#include "unity_export.h"
#include "unity_children.h"
#include "unity_clips.h"
#include "unity_emitters.h"
#include "unity_events.h"
#include "unity_materials.h"
#include "unity_nodes.h"
#include "unity_particle_sim.h"
#include "unity_pe1.h"
#include "unity_pe1_sim.h"
#include "unity_ribbon_sim.h"
#include "unity_ribbons.h"
#include "unity_report.h"
#include "unity_space.h"

#include "../interchange_export.h"
#include "../texture_io.h"

#include "io/mdx_model_adapter.h"
#include "io/wem/wem_import.h"
#include "renderer/assets/team_swatch.h"
#include "whiteout/flakes/util/path_utf8.h"
#include "whiteout/flakes/util/team_glow_data.h"

#include <whiteout/models/fbx/fbx.h>
#include <whiteout/models/gltf/json.h>
#include <whiteout/models/wem/fbx_converter.h>
#include <whiteout/models/wem/materials/surface_flatten.h>

#include <algorithm>
#include <fstream>
#include <iterator>
#include <map>
#include <set>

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

/// The document the FBX is written from. The converter leaves out a section
/// hidden at rest or drawn only by the game (team colour, glow, invisible),
/// but each geoset is a layer renderer in Unity and needs its mesh: hidden
/// sections show, and those materials are unbound. The `.wc3fx` reads the
/// source model, so its layers keep the real state.
wem::Document FbxDocument(const wem::Document& staged, wem::ProfileId profile) {
    wem::Document doc = staged;
    for (wem::Model& model : doc.models) {
        const wem::ProfileMaterialSet* set = model.setFor(profile);
        const u32 look = set != nullptr ? set->defaultLook : 0;
        std::vector<bool> drawnByGame(model.materialSlots.size(), false);
        for (u32 slot = 0; slot < model.materialSlots.size(); ++slot)
            if (const wem::Material* material = wem::Resolve(model, slot, profile, look)) {
                const wem::FlatSurface flat = wem::FlattenSurface(doc, *material);
                drawnByGame[slot] = flat.invisible || flat.gameComposited;
            }
        for (wem::Mesh& mesh : model.meshes)
            for (wem::MeshSection& section : mesh.sections) {
                section.flags = static_cast<wem::SectionFlags>(static_cast<u32>(section.flags) &
                                                               ~static_cast<u32>(wem::SectionFlags::Hidden));
                if (section.materialSlot < drawnByGame.size() && drawnByGame[section.materialSlot])
                    section.materialSlot = wem::kInvalidIndex;
            }
    }
    return doc;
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

/// What a PNG takes as RGBA8 texels, from its IHDR; 0 for anything else.
u64 PngTexelBytes(const std::vector<u8>& png) {
    if (png.size() < 24)
        return 0;
    const auto be32 = [&](usize at) {
        return (u32{png[at]} << 24) | (u32{png[at + 1]} << 16) | (u32{png[at + 2]} << 8) | u32{png[at + 3]};
    };
    return u64{be32(16)} * be32(20) * 4;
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

/// `cameras`: the model's static cameras in Unity space. A camera the renderer
/// treats as a cine camera also gets `fovVertical`, from the adapter's own
/// preset (aspect-independent). An animated track is not exported; the report
/// names each.
json::Value CamerasJson(const mdx::Model& model, const std::vector<CameraPreset>& presets, const UnitySpace& space,
                        UnityReport& report) {
    json::Value cameras = json::Value::array();
    for (usize i = 0; i < model.cameras.size(); ++i) {
        const mdx::Camera& camera = model.cameras[i];
        json::Value entry = json::Value::object();
        entry.set("name", json::Value::string(camera.name));
        entry.set("position", Vec(ToUnityPosition(space, camera.position)));
        entry.set("target", Vec(ToUnityPosition(space, camera.targetPosition)));
        entry.set("fovDiagonal", json::Value::number(camera.fieldOfView));
        if (i < presets.size() && presets[i].fovVertical > 0.0f)
            entry.set("fovVertical", json::Value::number(presets[i].fovVertical));
        entry.set("near", json::Value::number(camera.nearClippingPlane * space.unitScale));
        entry.set("far", json::Value::number(camera.farClippingPlane * space.unitScale));
        cameras.push(std::move(entry));

        std::string animated;
        const auto note = [&](const auto& track, const char* name) {
            if (track.isUsed)
                animated += (animated.empty() ? "" : ", ") + std::string(name);
        };
        note(camera.positionTracks, "position");
        note(camera.targetPositionTracks, "target position");
        note(camera.targetRotationTracks, "roll");
        note(camera.visibilityTracks, "visibility");
        note(camera.focusDistanceTracks, "focus distance");
        note(camera.focalLengthTracks, "focal length");
        note(camera.fStopTracks, "f-stop");
        if (!animated.empty())
            report.Add("camera", camera.name, "animation not exported (" + animated + ")");
    }
    return cameras;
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

/// Replaceable 1 or 2 in @p team's colour as the viewer bakes it: its 4x4
/// swatch, or its decoded glow.
EncodedTexture TeamPng(u32 replaceableId, const std::array<u8, 3>& team) {
    using ::whiteout::textures::PixelFormat;
    using ::whiteout::textures::Texture;
    renderer::assets::TeamTexturePixels baked;
    if (replaceableId == 2)
        baked.pixels = io::DecodeTeamGlow(team[0], team[1], team[2], baked.width, baked.height);
    else
        baked = renderer::assets::BakeTeamColorSwatch(team[0], team[1], team[2]);
    // The renderer binds nothing for a glow that does not decode.
    if (baked.width <= 0 || baked.height <= 0 || baked.pixels.size() < static_cast<usize>(baked.width) * baked.height * 4) {
        EncodedTexture none;
        none.problem = "the team glow did not decode";
        return none;
    }
    Texture out = Texture::create2D(PixelFormat::RGBA8, static_cast<u32>(baked.width), static_cast<u32>(baked.height), 1);
    std::copy_n(baked.pixels.begin(), out.mipData(0).size(), out.mipData(0).begin());
    return EncodePng(std::move(out), NormalPacking::None);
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

/// The packages one export writes besides the root's (R26).
struct ChildChain {
    std::filesystem::path root;
    /// Identity -> the key and the tree of a package written.
    std::map<std::string, std::pair<std::string, Pe1Tree>> written;
    /// Identity -> why it was not.
    std::map<std::string, std::string> failed;
    std::set<std::string> taken;
    /// The identities being written, outermost first.
    std::vector<std::string> stack;
    std::vector<std::filesystem::path> folders;
};

struct ChildRef {
    std::string path;
    Pe1Tree tree;
};

UnityExportResult ExportPackage(const ExportSubject& subject, const UnityExportOptions& options, ChildChain& chain,
                                Pe1Tree& tree);

/// The package of the model @p source spawns, written the first time it is asked
/// for; @p who names the spawner in the report. Empty when it is not written: not
/// found, unparsable, failed, or an ancestor of this package (a cycle, cut here).
std::optional<ChildRef> ChildPackage(const std::string& source, const std::string& who, const ExportSubject& parent,
                                     const UnityExportOptions& options, ChildChain& chain, UnityReport& report) {
    const bool fromRoot = chain.stack.size() == 1;
    const std::string identity = ChildIdentity(source);
    if (std::find(chain.stack.begin(), chain.stack.end(), identity) != chain.stack.end()) {
        report.Add("child", who,
                   "spawns '" + source + "', which spawns this model: the cycle is cut here; the viewer stops it at depth 3");
        return std::nullopt;
    }
    if (const auto done = chain.written.find(identity); done != chain.written.end())
        return ChildRef{RelativePackagePath(done->second.first, fromRoot), done->second.second};
    if (const auto failed = chain.failed.find(identity); failed != chain.failed.end()) {
        report.Add("child", who, "'" + source + "' " + failed->second + ": nothing spawns in Unity");
        return std::nullopt;
    }
    if (parent.provider == nullptr) {
        report.Add("child", who, "'" + source + "' has no content to read it from: nothing spawns in Unity");
        return std::nullopt;
    }
    std::string error;
    std::optional<mdx::Model> model = ReadChildModel(*parent.provider, source, error);
    if (!model) {
        chain.failed[identity] = error;
        report.Add("child", who, "'" + source + "' " + error + ": nothing spawns in Unity");
        return std::nullopt;
    }
    const std::string key = ChildKey(source, chain.taken);
    io::MdxModelAdapter adapter(std::move(*model), {}, parent.provider);
    ExportSubject child;
    child.source = &adapter;
    child.provider = parent.provider;
    child.outPath = chain.root / kChildFolder / io::FsPathFromUtf8(key);
    child.modelName = key;
    // The clips picked are the root's; a child keeps all of its own.
    UnityExportOptions childOptions = options;
    childOptions.clips.clear();
    Pe1Tree tree;
    chain.stack.push_back(identity);
    const UnityExportResult made = ExportPackage(child, childOptions, chain, tree);
    chain.stack.pop_back();
    if (!made.ok) {
        chain.failed[identity] = "was not written (" + made.error + ")";
        report.Add("child", who, "'" + source + "' " + chain.failed[identity] + ": nothing spawns in Unity");
        return std::nullopt;
    }
    chain.written[identity] = {key, tree};
    chain.folders.push_back(child.outPath);
    report.Add("child", key, "written from '" + source + "'");
    return ChildRef{RelativePackagePath(key, fromRoot), tree};
}

/// Removes the child packages an earlier export wrote under @p root, so a model
/// that no longer spawns one leaves none behind; nothing else is touched.
void RemoveStaleChildren(const std::filesystem::path& root) {
    const std::filesystem::path folder = root / kChildFolder;
    std::error_code ec;
    if (!std::filesystem::is_directory(folder, ec))
        return;
    std::vector<std::filesystem::path> stale;
    for (const auto& entry : std::filesystem::directory_iterator(folder, ec)) {
        if (!entry.is_directory())
            continue;
        const std::filesystem::path wc3fx = entry.path() / (entry.path().filename().string() + ".wc3fx");
        std::ifstream in(wc3fx, std::ios::binary);
        if (!in)
            continue;
        const std::string text{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
        const json::ParseResult parsed = json::Parse(text);
        if (parsed.ok() && parsed.value->stringOf("generator") == "WhiteoutFlakes")
            stale.push_back(entry.path());
    }
    for (const auto& path : stale)
        std::filesystem::remove_all(path, ec);
    if (std::filesystem::is_empty(folder, ec))
        std::filesystem::remove(folder, ec);
}

UnityExportResult ExportPackage(const ExportSubject& subject, const UnityExportOptions& options, ChildChain& chain,
                                Pe1Tree& tree) {
    UnityExportResult result;
    result.folder = subject.outPath;
    const auto* adapter = dynamic_cast<const io::MdxModelAdapter*>(subject.source);
    if (adapter == nullptr) {
        result.error = "unity export: classic MDX only";
        return result;
    }

    UnityReport report;

    // The FBX carries the bind pose: every clip is dropped before it is written.
    ConversionReport conversion;
    InterchangeStaging staging;
    staging.units = wem::LengthUnit::Centimetre;
    const std::array<u8, 3> player = PlayerColor(options.teamColor);
    staging.teamColor = player[0] | (player[1] << 8) | (player[2] << 16);
    if (options.teamColor >= kUnityPlayerColors)
        report.Add("option", "teamColor", "player " + std::to_string(options.teamColor) + " is not one of 0-" + std::to_string(kUnityPlayerColors - 1) + "; red is used");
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
    const wem::Document fbxDocument = FbxDocument(*staged.document, staged.profile);
    const wem::FbxConverter converter;
    wem::Result<wem::FbxExport> converted = converter.toFbx(fbxDocument, staged.profile, write);
    if (!converted.ok()) {
        result.error = "the FBX conversion refused";
        return result;
    }
    const wem::FbxExport exported = converted.take();

    // Textures: the exporter's own earlier files are removed once the new
    // `.wc3fx` is written, nothing else is.
    const std::filesystem::path wc3fxPath = subject.outPath / io::FsPathFromUtf8(subject.modelName + ".wc3fx");
    const std::vector<std::string> previousTextures = PreviousTextures(wc3fxPath);
    const mdx::Model& source = adapter->SourceModel();
    const std::array<u8, 3> team = PlayerColor(options.teamColor);
    json::Value textures = json::Value::array();
    std::vector<u64> textureBytes(source.textures.size(), 0);
    const auto describe = [&](u32 t) {
        return t < staged.document->textures.size() ? wem::Describe(staged.document->textures[t])
                                                    : "texture" + std::to_string(t);
    };
    // One image to `textures/`: the source file, the team texture, or a report line.
    const auto writeImage = [&](const wem::InterchangeImage& image) -> std::string {
        const u32 replaceable = image.texture < source.textures.size() ? source.textures[image.texture].replaceableId : 0;
        const std::string from = describe(image.texture);
        if (replaceable > 2) {
            report.Add("texture", from,
                       "replaceable " + std::to_string(replaceable) + ": not resolved; the importer substitutes a fallback");
            return {};
        }
        const EncodedTexture png = replaceable == 0 ? EncodeInterchangeImage(staged, subject.provider, image)
                                                    : TeamPng(replaceable, team);
        if (!png) {
            report.Add("texture", from,
                       (replaceable == 0 ? "not found or not readable (" + png.problem + ")" : png.problem) +
                           "; the importer substitutes a fallback");
            return {};
        }
        const std::string relative = std::string(kTextureFolder) + "/" + image.name;
        if (!WriteFileCreatingDirs(subject.outPath / io::FsPathFromUtf8(relative), png.bytes)) {
            report.Add("texture", from, "could not write " + relative);
            return {};
        }
        if (image.texture < textureBytes.size())
            textureBytes[image.texture] = std::max(textureBytes[image.texture], PngTexelBytes(png.bytes));
        return relative;
    };
    // The FBX's images first, under the names the file gives them; replaying
    // them seeds the naming so the textures it does not use cannot take one.
    wem::InterchangeImageNames names(*staged.document);
    std::map<u32, std::string> pngOf;
    for (const wem::InterchangeImage& image : exported.images) {
        names.nameFor(image.texture, image.channel, image.normalMap);
        const std::string relative = writeImage(image);
        if (!relative.empty() && (image.channel == wem::ImageChannel::All || !pngOf.count(image.texture)))
            pngOf[image.texture] = relative;
    }
    // Then every other texture of the model: the layers of the `.wc3fx` read
    // them all, by the model's own index.
    std::set<u32> named;
    for (const wem::InterchangeImage& image : exported.images)
        named.insert(image.texture);
    for (u32 t = 0; t < source.textures.size(); ++t) {
        const mdx::Texture& texture = source.textures[t];
        if (!named.count(t)) {
            wem::InterchangeImage image;
            image.texture = t;
            image.name = t < staged.document->textures.size() ? names.nameFor(t) : "texture" + std::to_string(t) + ".png";
            for (const wem::InterchangeImage& listed : names.images())
                if (listed.texture == t && listed.channel == wem::ImageChannel::All)
                    image = listed;
            const std::string relative = writeImage(image);
            if (!relative.empty())
                pngOf[t] = relative;
        }
        json::Value entry = json::Value::object();
        if (const auto found = pngOf.find(t); found != pngOf.end())
            entry.set("png", json::Value::string(found->second));
        // The sampler's wrap bits, as SamplerAssetManager::WrapVariant reads them.
        const u32 wrap = static_cast<u32>(texture.flags);
        entry.set("wrapU", json::Value::boolean((wrap & 1u) != 0));
        entry.set("wrapV", json::Value::boolean((wrap & 2u) != 0));
        entry.set("replaceable", json::Value::number(texture.replaceableId));
        entry.set("source", json::Value::string(describe(t)));
        textures.push(std::move(entry));
    }

    if (!WriteFileCreatingDirs(subject.outPath / io::FsPathFromUtf8(subject.modelName + ".fbx"),
                               fbx::WriteBinary(exported.file))) {
        result.error = "could not write the FBX";
        return result;
    }

    json::Value doc = json::Value::object();
    doc.set("schemaVersion", json::Value::number(4));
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
    // The reference sizes the tiers before the template names are written.
    std::vector<UnityEmitter> emitters = BuildEmitters(*adapter, nodeTable, space, report, options);
    const ReferenceSet reference = SimulateReference(*adapter, emitters, space, options.reference ? 8 : 1, options);
    AssignTiers(emitters, reference, report);
    doc.set("emitters", EmittersJson(emitters));
    ReportBudget(emitters, reference, textureBytes, report, doc);
    std::vector<UnityRibbon> ribbons = BuildRibbons(*adapter, nodeTable, space, report, options);
    const RibbonReferenceSet ribbonReference = SimulateRibbonReference(*adapter, ribbons, space, options);
    AssignRibbonTiers(ribbons, ribbonReference, report);
    doc.set("ribbons", RibbonsJson(ribbons));
    doc.set("ribbonBudget", RibbonBudget(ribbons, ribbonReference, report));
    std::vector<UnityPe1> pe1 = BuildPe1(*adapter, nodeTable, space, report, options);
    const Pe1ReferenceSet pe1Reference = SimulatePe1Reference(*adapter, pe1, space, options.reference ? 8 : 1, options);
    std::vector<UnityEvent> events = BuildEvents(*adapter, nodeTable, subject.provider, report, options);
    std::vector<Pe1Tree> childTrees(pe1.size());
    for (usize i = 0; i < pe1.size(); ++i) {
        if (pe1[i].model.empty())
            continue;
        if (const auto child = ChildPackage(pe1[i].model, "PE1 " + pe1[i].name, subject, options, chain, report)) {
            pe1[i].child = child->path;
            childTrees[i] = child->tree;
        }
    }
    for (UnityEvent& event : events)
        if (!event.model.empty())
            if (const auto child = ChildPackage(event.model, "event " + event.name, subject, options, chain, report))
                event.child = child->path;
    doc.set("pe1", Pe1Json(pe1));
    tree = ReportPe1Budget(pe1, pe1Reference, childTrees, report, doc);
    doc.set("events", EventsJson(events));
    doc.set("cameras", CamerasJson(source, const_cast<io::MdxModelAdapter*>(adapter)->GetCameraPresets(), space, report));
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
    const std::filesystem::path referencePath =
        subject.outPath / io::FsPathFromUtf8(subject.modelName + ".reference.json");
    if (options.reference) {
        json::Value referenceDoc = ReferenceJson(reference, emitters);
        referenceDoc.set("ribbons", RibbonReferenceJson(ribbonReference, ribbons));
        referenceDoc.set("pe1", Pe1ReferenceJson(pe1Reference, pe1));
        if (!WriteText(referencePath, json::Write(referenceDoc))) {
            result.error = "could not write the reference";
            return result;
        }
    } else {
        std::error_code ec;
        std::filesystem::remove(referencePath, ec);
    }
    std::set<std::string> written;
    for (const auto& [texture, relative] : pngOf)
        written.insert(relative);
    for (const std::string& stale : previousTextures) {
        if (!IsOwnTexture(stale) || written.count(stale))
            continue;
        std::error_code ec;
        std::filesystem::remove(subject.outPath / io::FsPathFromUtf8(stale), ec);
    }
    result.report = report.Lines();
    result.ok = true;
    return result;
}

} // namespace

UnityExportResult ExportModelAsUnity(const ExportSubject& subject, const UnityExportOptions& options) {
    ChildChain chain;
    chain.root = subject.outPath;
    chain.stack.push_back({});
    RemoveStaleChildren(subject.outPath);
    Pe1Tree tree;
    UnityExportResult result = ExportPackage(subject, options, chain, tree);
    result.children = std::move(chain.folders);
    return result;
}

} // namespace whiteout::flakes::tools::unity_export
