// ============================================================================
// Export to Unity: the package ExportModelAsUnity writes for a hand-built model.
//
// Device-free: textures come from memory, every file lands in a temporary folder.
// ============================================================================

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "cli/cli_options.h"
#include "export/unity/unity_batch.h"
#include "export/unity/unity_children.h"
#include "export/unity/unity_clips.h"
#include "export/unity/unity_curves.h"
#include "export/unity/unity_emitters.h"
#include "export/unity/unity_events.h"
#include "export/unity/unity_export.h"
#include "export/unity/unity_gamma.h"
#include "export/unity/unity_materials.h"
#include "export/unity/unity_nodes.h"
#include "export/unity/unity_particle_sim.h"
#include "export/unity/unity_model_emitters.h"
#include "export/unity/unity_model_emitters_sim.h"
#include "export/unity/unity_report.h"
#include "export/unity/unity_ribbon_sim.h"
#include "export/unity/unity_ribbons.h"
#include "export/unity/unity_space.h"
#include "io/mdx_animation.h"
#include "io/mdx_eval_math.h"
#include "renderer/assets/replaceable_texture_manager.h"
#include "renderer/assets/team_swatch.h"
#include "renderer/assets/texture_asset_manager.h"
#include "renderer/bls/bls_frame.h"
#include "renderer/bls/bls_mat_params.h"
#include "renderer/camera.h"
#include "renderer/effects/event_crossing.h"
#include "renderer/particle/base/child_model_emitter.h"
#include "renderer/particle/base/particle2_emitter.h"
#include "renderer/particle/base/particle_squirt.h"
#include "renderer/particle/base/rnd_seed.h"
#include "renderer/particle/emitter_factory.h"
#include "renderer/particle/output/particle_material.h"
#include "renderer/particle/particle_adapters.h"
#include "renderer/particle/particle_service.h"
#include "renderer/ribbon/ribbon_desc.h"
#include "renderer/ribbon/ribbon_emitter.h"
#include "renderer/ribbon/ribbon_frame_state.h"
#include "unity_curve_eval.h"
#include "unity_export_fixtures.h"
#include "unity_model_emitters_eval.h"
#include "unity_sprite_emitters_eval.h"
#include "unity_ribbon_eval.h"

#include "whiteout/flakes/pose_request.h"
#include "whiteout/flakes/util/path_utf8.h"

#include <whiteout/models/fbx/fbx.h>
#include <whiteout/models/gltf/json.h>
#include <whiteout/models/mdx/parser.h>
#include <whiteout/models/mdx/writer.h>
#include <whiteout/textures/png/parser.h>
#include <whiteout/textures/png/writer.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <limits>
#include <map>
#include <optional>
#include <random>
#include <set>
#include <string>
#include <vector>

using namespace whiteout;
using namespace whiteout::flakes;
using namespace whiteout::flakes::tools::unity_export;
using Catch::Approx;
namespace fs = std::filesystem;
namespace json = ::whiteout::models::gltf::json;
namespace fbx = ::whiteout::models::fbx;
namespace uf = unity_fixtures;

namespace {

struct TempDir {
    TempDir() {
        const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
        path = fs::temp_directory_path() / ("unity_export_test_" + std::to_string(stamp));
        fs::create_directories(path);
    }
    ~TempDir() {
        std::error_code ec;
        fs::remove_all(path, ec);
    }
    fs::path path;
};

std::string ReadText(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

json::Value ReadJson(const fs::path& path) {
    json::ParseResult parsed = json::Parse(ReadText(path));
    INFO(parsed.error);
    REQUIRE(parsed.ok());
    return std::move(*parsed.value);
}

fbx::File ReadFbx(const fs::path& path) {
    const std::string text = ReadText(path);
    fbx::ReadOutcome read = fbx::Read({reinterpret_cast<const u8*>(text.data()), text.size()});
    INFO(read.error);
    REQUIRE(read.ok());
    return std::move(*read.file);
}

struct Exported {
    uf::MemoryProvider provider;
    io::MdxModelAdapter adapter;
    UnityExportResult result;
    explicit Exported(mdx::Model model) : adapter(std::move(model)) {}
};

UnityExportResult Export(Exported& e, const fs::path& folder, const UnityExportOptions& options = {}) {
    ExportSubject subject;
    subject.source = &e.adapter;
    subject.provider = &e.provider;
    subject.outPath = folder;
    subject.modelName = "quad";
    auto legacy = options;
    legacy.legacy = true;
    return ExportModelAsUnity(subject, legacy);
}

std::vector<std::string> PngsIn(const fs::path& folder) {
    std::vector<std::string> names;
    for (const auto& entry : fs::directory_iterator(folder))
        if (entry.path().extension() == ".png")
            names.push_back(io::PathToUtf8(entry.path().filename()));
    std::sort(names.begin(), names.end());
    return names;
}

/// The V values the FBX holds for its one mesh's UV layer.
std::vector<f64> FbxV(const fbx::File& file) {
    std::vector<f64> v;
    const fbx::Node* objects = file.find("Objects");
    REQUIRE(objects != nullptr);
    for (const fbx::Node& geometry : objects->children) {
        if (geometry.name != "Geometry")
            continue;
        const fbx::Node* layer = geometry.child("LayerElementUV");
        REQUIRE(layer != nullptr);
        const fbx::Node* uv = layer->child("UV");
        REQUIRE(uv != nullptr);
        const std::vector<f64> values = uv->properties.at(0).toF64s();
        for (usize i = 1; i < values.size(); i += 2)
            v.push_back(values[i]);
    }
    return v;
}

bool Has(const std::vector<f64>& values, f64 wanted) {
    return std::any_of(values.begin(), values.end(), [&](f64 x) { return std::abs(x - wanted) < 1e-6; });
}


/// The Models of an FBX: name (before the `\0\1Model` suffix) and class ("Mesh", "LimbNode", ...).
std::vector<std::pair<std::string, std::string>> FbxModels(const fbx::File& file) {
    std::vector<std::pair<std::string, std::string>> models;
    const fbx::Node* objects = file.find("Objects");
    REQUIRE(objects != nullptr);
    for (const fbx::Node& node : objects->children) {
        if (node.name != "Model")
            continue;
        const std::string& full = node.properties.at(1).text;
        models.emplace_back(full.substr(0, full.find('\0')), node.properties.at(2).text);
    }
    return models;
}

usize CountNamed(const std::vector<std::pair<std::string, std::string>>& models, const std::string& name) {
    return static_cast<usize>(std::count_if(models.begin(), models.end(), [&](const auto& m) { return m.first == name; }));
}

Quaternion Mul(const Quaternion& a, const Quaternion& b) {
    return {a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y, a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
            a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w, a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z};
}

const json::Value& Obj(const json::Value& value, const char* key) {
    const json::Value* found = value.find(key);
    REQUIRE(found != nullptr);
    return *found;
}

Vector3f ArrayVec3(const json::Value& v) {
    return {static_cast<f32>(v.at(0).asNumber()), static_cast<f32>(v.at(1).asNumber()),
            static_cast<f32>(v.at(2).asNumber())};
}

const json::Value* NodeNamed(const json::Value& nodes, const std::string& name) {
    for (usize i = 0; i < nodes.size(); ++i)
        if (nodes.at(i).stringOf("name") == name)
            return &nodes.at(i);
    return nullptr;
}

} // namespace

TEST_CASE("default export writes temporary input and shares PNGs across effects", "[unity][transfer]") {
    TempDir temp;
    const auto root = temp.path / "Assets" / "Effects";
    Exported e(uf::QuadEffect(2));
    e.provider.files["Textures\\Quad.blp"] = uf::SolidPng();
    e.provider.files["Textures\\Quad2.blp"] = uf::SolidPng();
    ExportSubject subject;
    subject.source = &e.adapter;
    subject.provider = &e.provider;
    subject.modelName = "quad";
    fs::create_directories(root / "Textures");
    std::ofstream(root / "Textures/Quad.png") << "unrelated";
    for (auto folder : {"A", "B"}) {
        subject.outPath = root / folder;
        REQUIRE(ExportModelAsUnity(subject, {}).ok);
        REQUIRE(fs::exists(subject.outPath / "quad.effect.json"));
        CHECK_FALSE(fs::exists(subject.outPath / "quad.reference.json"));
        CHECK_FALSE(fs::exists(subject.outPath / "quad_Report.txt"));
        CHECK(PngsIn(subject.outPath).empty());
        const auto file = ReadFbx(subject.outPath / "quad.fbx");
        CHECK_FALSE(file.find("EffectKit"));
        const auto source = ReadJson(subject.outPath / "quad.effect.json");
        CHECK(source.boolOf("temporary"));
        CHECK(source.stringOf("generator") == "WhiteoutFlakes");
        const auto& textures = source.arrayOf("textures");
        REQUIRE(textures.size() == 2);
        CHECK(textures.at(0).stringOf("png") == "../Textures/Quad_2.png");
        CHECK(textures.at(1).stringOf("png") == textures.at(0).stringOf("png"));
    }
    CHECK(ReadText(root / "Textures/Quad.png") == "unrelated");
    CHECK(PngsIn(root / "Textures").size() == 2);
    auto wrapped = uf::QuadEffect();
    wrapped.textures[0].flags = static_cast<decltype(wrapped.textures[0].flags)>(
        static_cast<u32>(wrapped.textures[0].flags) ^ 1u);
    Exported other(std::move(wrapped));
    subject.source = &other.adapter;
    subject.outPath = root / "C";
    REQUIRE(ExportModelAsUnity(subject, {}).ok);
    CHECK(PngsIn(root / "Textures").size() == 3);
}

TEST_CASE("temporary child sources and diagnostics are independent", "[unity][transfer]") {
    TempDir temp;
    Exported e(uf::SpawnerEffect({"Effects\\B.mdx"}));
    e.provider.files["Effects\\B.mdx"] = mdx::Writer().write(uf::QuadEffect());
    ExportSubject subject;
    subject.source = &e.adapter;
    subject.provider = &e.provider;
    subject.modelName = "quad";
    subject.outPath = temp.path;
    UnityExportOptions options;
    options.report = true;
    auto result = ExportModelAsUnity(subject, options);
    REQUIRE(result.ok);
    REQUIRE(result.children.size() == 1);
    CHECK(result.children.front().filename() == "quad_Child_B.effect.json");
    CHECK(fs::exists(temp.path / "quad_Child_B_Report.txt"));
    CHECK_FALSE(fs::exists(temp.path / "quad_Child_B.reference.json"));
    CHECK(ReadJson(temp.path / "quad_Child_B.effect.json").boolOf("temporary"));
    const auto root = ReadJson(temp.path / "quad.effect.json");
    CHECK(root.arrayOf("modelEmitters").at(0).stringOf("child") == "quad_Child_B.effect.json");
    CHECK_FALSE(ReadFbx(temp.path / "quad.fbx").find("EffectKit"));
}

TEST_CASE("package has fbx, effectJson, png and report", "[unity]") {
    TempDir temp;
    Exported e(uf::QuadEffect());
    e.provider.files["Textures\\Quad.blp"] = uf::SolidPng();
    const UnityExportResult result = Export(e, temp.path);
    INFO(result.error);
    REQUIRE(result.ok);
    CHECK(result.folder == temp.path);

    REQUIRE(fs::exists(temp.path / "quad.fbx"));
    REQUIRE(fs::exists(temp.path / "quad.effect.json"));
    REQUIRE(fs::exists(temp.path / "quad_Report.txt"));
    CHECK(PngsIn(temp.path) == std::vector<std::string>{"quad_Texture_Quad.png"});

    const json::Value doc = ReadJson(temp.path / "quad.effect.json");
    CHECK(doc.u32Of("schemaVersion") == 5);
    CHECK(doc.stringOf("generator") == "WhiteoutFlakes");
    CHECK(doc.f32Of("unitScale") == Approx(1.0 / 128.0));
    for (const char* key :
         {"textures", "nodes", "geosets", "layers", "spriteEmitters", "modelEmitters",
          "sequences", "globalSequences", "cameras"})
        CHECK(doc.arrayOf(key).isArray());

    // Bind pose only: the animation lives in the .effect.json.
    const fbx::File file = ReadFbx(temp.path / "quad.fbx");
    const fbx::Node* objects = file.find("Objects");
    REQUIRE(objects != nullptr);
    for (const fbx::Node& object : objects->children) {
        CHECK(object.name != "AnimationStack");
        CHECK(object.name != "AnimationCurve");
        CHECK(object.name != "AnimationCurveNode");
    }
}

TEST_CASE("re-export removes stale textures it wrote", "[unity]") {
    TempDir temp;
    {
        Exported two(uf::QuadEffect(2));
        two.provider.files["Textures\\Quad.blp"] = uf::SolidPng();
        two.provider.files["Textures\\Quad2.blp"] = uf::SolidPng();
        REQUIRE(Export(two, temp.path).ok);
        CHECK(PngsIn(temp.path) == std::vector<std::string>{"quad_Texture_Quad.png", "quad_Texture_Quad2.png"});
    }
    std::ofstream(temp.path / "keep.txt") << "mine";
    Exported one(uf::QuadEffect(1));
    one.provider.files["Textures\\Quad.blp"] = uf::SolidPng();
    REQUIRE(Export(one, temp.path).ok);

    CHECK(PngsIn(temp.path) == std::vector<std::string>{"quad_Texture_Quad.png"});
    CHECK(fs::exists(temp.path / "keep.txt"));
}

TEST_CASE("a failed re-export keeps the textures of the last good one", "[unity]") {
    TempDir temp;
    Exported first(uf::QuadEffect(1));
    first.provider.files["Textures\\Quad.blp"] = uf::SolidPng();
    REQUIRE(Export(first, temp.path).ok);
    fs::remove(temp.path / "quad.fbx");
    fs::create_directory(temp.path / "quad.fbx");
    Exported second(uf::QuadEffect(1));
    CHECK_FALSE(Export(second, temp.path).ok);
    CHECK(PngsIn(temp.path) == std::vector<std::string>{"quad_Texture_Quad.png"});
}

TEST_CASE("missing texture is reported, not fatal", "[unity]") {
    TempDir temp;
    Exported e(uf::QuadEffect());
    const UnityExportResult result = Export(e, temp.path);
    INFO(result.error);
    REQUIRE(result.ok);

    const auto mentions = [](const std::vector<std::string>& lines) {
        return std::any_of(lines.begin(), lines.end(),
                           [](const std::string& line) { return line.find("Textures\\Quad.blp") != std::string::npos; });
    };
    CHECK(mentions(result.report));
    const std::string text = ReadText(temp.path / "quad_Report.txt");
    CHECK(text.find("Textures\\Quad.blp") != std::string::npos);
    const json::Value doc = ReadJson(temp.path / "quad.effect.json");
    CHECK(doc.find("report") == nullptr);
}

TEST_CASE("fbx uv orientation is recorded", "[unity]") {
    TempDir temp;
    Exported e(uf::QuadEffect());
    e.provider.files["Textures\\Quad.blp"] = uf::SolidPng();
    REQUIRE(Export(e, temp.path).ok);

    // The MDX has v in {0, 0.25}: the file holds {1, 0.75} when V is flipped.
    const std::vector<f64> v = FbxV(ReadFbx(temp.path / "quad.fbx"));
    REQUIRE_FALSE(v.empty());
    const bool flipped = Has(v, 0.75) && Has(v, 1.0) && !Has(v, 0.25);
    const bool kept = Has(v, 0.25) && Has(v, 0.0) && !Has(v, 0.75);
    REQUIRE((flipped || kept));
    CHECK(ReadJson(temp.path / "quad.effect.json").boolOf("uvFlipV") == flipped);
    CHECK(flipped);
}

TEST_CASE("animated tracks stay out of the fbx", "[unity]") {
    TempDir temp;
    Exported e(uf::AnimatedQuadEffect());
    e.provider.files["Textures\\Quad.blp"] = uf::SolidPng();
    REQUIRE(Export(e, temp.path).ok);
    const fbx::File file = ReadFbx(temp.path / "quad.fbx");
    const fbx::Node* objects = file.find("Objects");
    REQUIRE(objects != nullptr);
    for (const fbx::Node& object : objects->children) {
        CHECK(object.name != "AnimationStack");
        CHECK(object.name != "AnimationLayer");
        CHECK(object.name != "AnimationCurve");
        CHECK(object.name != "AnimationCurveNode");
    }
}

TEST_CASE("report no longer lists sprite or model emitter as unexported", "[unity]") {
    TempDir temp;
    mdx::Model model = uf::QuadEffectWithEmitters();
    mdx::ParticleEmitter modelEmitter;
    modelEmitter.node.name = "Spit";
    modelEmitter.node.objectId = 3;
    modelEmitter.node.parentId = 0;
    modelEmitter.node.type = mdx::Node::NodeType::ParticleEmitter;
    model.particleEmitters.push_back(modelEmitter);
    model.pivotPoints.push_back(Vector3f{0, 0, 0});
    Exported e(std::move(model));
    e.provider.files["Textures\\Quad.blp"] = uf::SolidPng();
    const UnityExportResult result = Export(e, temp.path);
    REQUIRE(result.ok);
    const auto has = [&](const std::string& line) {
        return std::find(result.report.begin(), result.report.end(), line) != result.report.end();
    };
    CHECK_FALSE(has("node sprite Sparks: not exported in stage 1"));
    CHECK_FALSE(has("node ribbon Trail: not exported in stage 1"));
    CHECK_FALSE(has("node model emitter Spit: not exported in stage 1"));
    // Spit names no spawn model: the viewer registers no emitter for it.
    CHECK(has("model emitter Spit: no spawn model: the viewer spawns nothing, nor does Unity"));
    CHECK(ReadText(temp.path / "quad_Report.txt").find("model emitter Spit: no spawn model") != std::string::npos);
    const json::Value doc = ReadJson(temp.path / "quad.effect.json");
    REQUIRE(doc.arrayOf("spriteEmitters").size() == 1);
    CHECK(doc.arrayOf("spriteEmitters").at(0).stringOf("name") == "Sparks");
    REQUIRE(doc.arrayOf("ribbons").size() == 1);
    CHECK(doc.arrayOf("ribbons").at(0).stringOf("name") == "Trail");
    REQUIRE(doc.arrayOf("modelEmitters").size() == 1);
    CHECK(doc.arrayOf("modelEmitters").at(0).stringOf("name") == "Spit");
    CHECK(doc.arrayOf("modelEmitters").at(0).stringOf("model").empty());
}

namespace {

// Hamilton product rotation, q * (v, 0) * conj(q).
Vector3f Rotate(const Quaternion& q, const Vector3f& v) {
    const Vector3f u{q.x, q.y, q.z};
    const Vector3f c1{u.y * v.z - u.z * v.y, u.z * v.x - u.x * v.z, u.x * v.y - u.y * v.x};
    const Vector3f t{2 * c1.x, 2 * c1.y, 2 * c1.z};
    const Vector3f c2{u.y * t.z - u.z * t.y, u.z * t.x - u.x * t.z, u.x * t.y - u.y * t.x};
    return {v.x + q.w * t.x + c2.x, v.y + q.w * t.y + c2.y, v.z + q.w * t.z + c2.z};
}

Quaternion RandomUnit(std::mt19937& rng) {
    std::uniform_real_distribution<float> d(-1.0f, 1.0f);
    for (;;) {
        const Quaternion q{d(rng), d(rng), d(rng), d(rng)};
        const float n = std::sqrt(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w);
        if (n > 0.1f) return {q.x / n, q.y / n, q.z / n, q.w / n};
    }
}

// Angle of a * conj(b), from its vector part: acos of the dot loses the small
// angles to float rounding of the components.
float AngleDeg(const Quaternion& a, const Quaternion& b) {
    const double x = double(a.w) * -b.x + double(a.x) * b.w + double(a.y) * -b.z - double(a.z) * -b.y;
    const double y = double(a.w) * -b.y + double(a.y) * b.w + double(a.z) * -b.x - double(a.x) * -b.z;
    const double z = double(a.w) * -b.z + double(a.z) * b.w + double(a.x) * -b.y - double(a.y) * -b.x;
    return float(2.0 * std::asin(std::min(1.0, std::sqrt(x * x + y * y + z * z))) * 180.0 /
                 3.14159265358979323846);
}

} // namespace

TEST_CASE("rotation maps like the position basis", "[unity]") {
    std::mt19937 rng(1234);
    std::uniform_real_distribution<float> d(-5.0f, 5.0f);
    for (int i = 0; i < 1000; ++i) {
        const Quaternion q = RandomUnit(rng);
        const Vector3f v{d(rng), d(rng), d(rng)};
        const Vector3f want = ToUnityDirection(Rotate(q, v));
        const Vector3f got = Rotate(ToUnityRotation(q), ToUnityDirection(v));
        CHECK(got.x == Approx(want.x).epsilon(0).margin(1e-5));
        CHECK(got.y == Approx(want.y).epsilon(0).margin(1e-5));
        CHECK(got.z == Approx(want.z).epsilon(0).margin(1e-5));
    }
}

TEST_CASE("handedness flips", "[unity]") {
    const Vector3f x = ToUnityDirection({1, 0, 0});
    const Vector3f y = ToUnityDirection({0, 1, 0});
    const Vector3f z = ToUnityDirection({0, 0, 1});
    // Determinant of the basis whose columns are the images of x, y, z.
    const float det = x.x * (y.y * z.z - z.y * y.z) - y.x * (x.y * z.z - z.y * x.z) +
                      z.x * (x.y * y.z - y.y * x.z);
    CHECK(det == Approx(-1.0f));

    const UnitySpace space{UnityExportOptions{}.unitScale};
    const float k = space.unitScale;
    const Vector3f px = ToUnityPosition(space, {1, 0, 0});
    const Vector3f py = ToUnityPosition(space, {0, 1, 0});
    const Vector3f pz = ToUnityPosition(space, {0, 0, 1});
    CHECK(px.x == Approx(0).epsilon(0).margin(1e-9));
    CHECK(px.y == Approx(0).epsilon(0).margin(1e-9));
    CHECK(px.z == Approx(k));
    CHECK(py.x == Approx(-k));
    CHECK(py.y == Approx(0).epsilon(0).margin(1e-9));
    CHECK(py.z == Approx(0).epsilon(0).margin(1e-9));
    CHECK(pz.x == Approx(0).epsilon(0).margin(1e-9));
    CHECK(pz.y == Approx(k));
    CHECK(pz.z == Approx(0).epsilon(0).margin(1e-9));
}

TEST_CASE("decompose round-trips", "[unity]") {
    std::mt19937 rng(99);
    std::uniform_real_distribution<float> pos(-300.0f, 300.0f);
    std::uniform_real_distribution<float> scl(0.1f, 10.0f);
    const UnitySpace space{UnityExportOptions{}.unitScale};
    for (int i = 0; i < 1000; ++i) {
        const Vector3f t{pos(rng), pos(rng), pos(rng)};
        const Quaternion r = RandomUnit(rng);
        const Vector3f s{scl(rng), scl(rng), scl(rng)};
        const Matrix44f m = io::Vec3QuatScaleToMatrix44f(t, r, s, {0, 0, 0});
        const UnityTrs trs = DecomposeToUnity(space, m);
        const Vector3f wantT = ToUnityPosition(space, t);
        const Vector3f wantS = ToUnityScale(s);
        CHECK(trs.t.x == Approx(wantT.x).epsilon(0).margin(1e-5));
        CHECK(trs.t.y == Approx(wantT.y).epsilon(0).margin(1e-5));
        CHECK(trs.t.z == Approx(wantT.z).epsilon(0).margin(1e-5));
        CHECK(trs.s.x == Approx(wantS.x).epsilon(1e-4));
        CHECK(trs.s.y == Approx(wantS.y).epsilon(1e-4));
        CHECK(trs.s.z == Approx(wantS.z).epsilon(1e-4));
        CHECK(AngleDeg(trs.r, ToUnityRotation(r)) < 0.05f);
        CHECK(trs.shear < 1e-5f);
    }
}

TEST_CASE("decompose mirrored matrices", "[unity]") {
    std::mt19937 rng(7);
    std::uniform_real_distribution<float> pos(-300.0f, 300.0f);
    std::uniform_real_distribution<float> scl(0.1f, 10.0f);
    const UnitySpace space{UnityExportOptions{}.unitScale};
    // Unity = basis * WC3, rows of the basis.
    const float basis[3][3] = {{0, -1, 0}, {0, 0, 1}, {1, 0, 0}};
    for (int i = 0; i < 1000; ++i) {
        const Vector3f t{pos(rng), pos(rng), pos(rng)};
        const Quaternion r = RandomUnit(rng);
        Vector3f s{scl(rng), scl(rng), scl(rng)};
        // One negative component, or all three.
        const int axis = i % 3;
        if (i % 2 == 0) {
            s.x = -s.x;
            s.y = -s.y;
            s.z = -s.z;
        } else {
            (axis == 0 ? s.x : axis == 1 ? s.y : s.z) *= -1;
        }
        const Matrix44f m = io::Vec3QuatScaleToMatrix44f(t, r, s, {0, 0, 0});
        const UnityTrs trs = DecomposeToUnity(space, m);

        // Expected: basis * A * basis^T with A the column-vector linear part.
        float a[3][3], e[3][3] = {};
        for (int p = 0; p < 3; ++p)
            for (int q = 0; q < 3; ++q) a[p][q] = m.data[q][p];
        for (int p = 0; p < 3; ++p)
            for (int q = 0; q < 3; ++q)
                for (int u = 0; u < 3; ++u)
                    for (int v = 0; v < 3; ++v) e[p][q] += basis[p][u] * a[u][v] * basis[q][v];
        // Got: rotation matrix of the quaternion times diag(s).
        const Matrix44f rot = Matrix44f::rotation(trs.r);
        const float sv[3] = {trs.s.x, trs.s.y, trs.s.z};
        for (int p = 0; p < 3; ++p)
            for (int q = 0; q < 3; ++q) CHECK(rot.data[p][q] * sv[q] == Approx(e[p][q]).epsilon(0).margin(1e-4));
        const Vector3f wantT = ToUnityPosition(space, t);
        CHECK(trs.t.x == Approx(wantT.x).epsilon(0).margin(1e-4));
        CHECK(trs.t.y == Approx(wantT.y).epsilon(0).margin(1e-4));
        CHECK(trs.t.z == Approx(wantT.z).epsilon(0).margin(1e-4));
    }
}

namespace {

// Rotation matrix of trs.r times diag(trs.s) against basis * A * basis^T of the source.
void CheckRecomposes(const UnitySpace& space, const Matrix44f& m, const UnityTrs& trs) {
    const float basis[3][3] = {{0, -1, 0}, {0, 0, 1}, {1, 0, 0}};
    float a[3][3], e[3][3] = {};
    for (int p = 0; p < 3; ++p)
        for (int q = 0; q < 3; ++q) a[p][q] = m.data[q][p];
    for (int p = 0; p < 3; ++p)
        for (int q = 0; q < 3; ++q)
            for (int u = 0; u < 3; ++u)
                for (int v = 0; v < 3; ++v) e[p][q] += basis[p][u] * a[u][v] * basis[q][v];
    const Matrix44f rot = Matrix44f::rotation(trs.r);
    const float sv[3] = {trs.s.x, trs.s.y, trs.s.z};
    for (int p = 0; p < 3; ++p)
        for (int q = 0; q < 3; ++q) {
            REQUIRE(std::isfinite(rot.data[p][q]));
            CHECK(rot.data[p][q] * sv[q] == Approx(e[p][q]).epsilon(0).margin(1e-4));
        }
    const Vector3f wantT = ToUnityPosition(space, {m.data[3][0], m.data[3][1], m.data[3][2]});
    CHECK(trs.t.x == Approx(wantT.x).epsilon(0).margin(1e-4));
    CHECK(trs.t.y == Approx(wantT.y).epsilon(0).margin(1e-4));
    CHECK(trs.t.z == Approx(wantT.z).epsilon(0).margin(1e-4));
    CHECK(std::isfinite(trs.s.x));
    CHECK(std::isfinite(trs.s.y));
    CHECK(std::isfinite(trs.s.z));
    CHECK(std::isfinite(trs.shear));
    CHECK(std::isfinite(trs.r.x + trs.r.y + trs.r.z + trs.r.w));
}

} // namespace

TEST_CASE("decompose degenerate scales stays finite", "[unity]") {
    std::mt19937 rng(21);
    std::uniform_real_distribution<float> pos(-300.0f, 300.0f);
    std::uniform_real_distribution<float> scl(0.1f, 10.0f);
    const UnitySpace space{UnityExportOptions{}.unitScale};
    for (const float tiny : {0.0f, 1e-6f}) {
        for (int i = 0; i < 300; ++i) {
            const Vector3f t{pos(rng), pos(rng), pos(rng)};
            const Quaternion r = RandomUnit(rng);
            Vector3f s{scl(rng), scl(rng), scl(rng)};
            const int zeros = 1 + i % 3; // one, two or all three axes collapsed
            const int skip = (i / 3) % 3;
            for (int k = 0; k < zeros; ++k) (&s.x)[(skip + k) % 3] = tiny;
            const Matrix44f m = io::Vec3QuatScaleToMatrix44f(t, r, s, {0, 0, 0});
            const UnityTrs trs = DecomposeToUnity(space, m);
            CheckRecomposes(space, m, trs);
            if (zeros == 1) CHECK(AngleDeg(trs.r, ToUnityRotation(r)) < 0.05f);
        }
    }
}

TEST_CASE("decompose keeps the rotation of a flattened node", "[unity]") {
    const UnitySpace space{UnityExportOptions{}.unitScale};
    const float h = std::sqrt(0.5f);
    const Quaternion r{0, 0, h, h}; // 90 degrees about Z
    const Matrix44f m = io::Vec3QuatScaleToMatrix44f({1, 2, 3}, r, {0, 1, 1}, {0, 0, 0});
    const UnityTrs trs = DecomposeToUnity(space, m);
    CheckRecomposes(space, m, trs);
    CHECK(AngleDeg(trs.r, ToUnityRotation(r)) < 0.05f);
}

TEST_CASE("decompose an all-zero linear part", "[unity]") {
    const UnitySpace space{UnityExportOptions{}.unitScale};
    const Matrix44f m = io::Vec3QuatScaleToMatrix44f({5, 6, 7}, {0, 0, 0, 1}, {0, 0, 0}, {0, 0, 0});
    const UnityTrs trs = DecomposeToUnity(space, m);
    CheckRecomposes(space, m, trs);
    CHECK(AngleDeg(trs.r, Quaternion{0, 0, 0, 1}) < 1e-4f);
    CHECK(trs.s.x == 0.0f);
    CHECK(trs.s.y == 0.0f);
    CHECK(trs.s.z == 0.0f);
}

// ---- nodes -----------------------------------------------------------------

namespace {

Exported ExportedModel(mdx::Model model, const fs::path& folder) {
    Exported e(std::move(model));
    const UnityExportResult result = Export(e, folder);
    INFO(result.error);
    REQUIRE(result.ok);
    return e;
}

} // namespace

TEST_CASE("bind pose matches the hierarchy", "[unity]") {
    TempDir temp;
    Exported e = ExportedModel(uf::HierarchyEffect(), temp.path);
    const json::Value doc = ReadJson(temp.path / "quad.effect.json");
    const json::Value& nodes = doc.arrayOf("nodes");
    REQUIRE(nodes.size() == 7);

    io::MdxHierarchy hierarchy;
    const mdx::Model& source = e.adapter.SourceModel();
    hierarchy.Build(source);
    std::vector<Matrix44f> bones, all;
    hierarchy.Evaluate(0, 0, 0, {}, bones, all, nullptr, -1, true);

    const UnitySpace space{UnityExportOptions{}.unitScale};
    std::vector<Vector3f> worldPos(nodes.size());
    std::vector<Quaternion> worldRot(nodes.size());
    std::vector<Vector3f> worldScale(nodes.size());
    for (usize i = 0; i < nodes.size(); ++i) {
        const json::Value& bind = Obj(nodes.at(i), "bind");
        const Vector3f t = ArrayVec3(bind.arrayOf("t"));
        const json::Value& rj = bind.arrayOf("r");
        const Quaternion r{static_cast<f32>(rj.at(0).asNumber()), static_cast<f32>(rj.at(1).asNumber()),
                           static_cast<f32>(rj.at(2).asNumber()), static_cast<f32>(rj.at(3).asNumber())};
        const Vector3f s = ArrayVec3(bind.arrayOf("s"));
        const i32 parent = static_cast<i32>(nodes.at(i).numberOf("parent"));
        if (parent < 0) {
            worldPos[i] = t;
            worldRot[i] = r;
            worldScale[i] = s;
        } else {
            REQUIRE(static_cast<usize>(parent) < i);
            const Vector3f scaled{t.x * worldScale[parent].x, t.y * worldScale[parent].y, t.z * worldScale[parent].z};
            const Vector3f rotated = Rotate(worldRot[parent], scaled);
            worldPos[i] = {worldPos[parent].x + rotated.x, worldPos[parent].y + rotated.y,
                           worldPos[parent].z + rotated.z};
            worldRot[i] = Mul(worldRot[parent], r);
            worldScale[i] = {worldScale[parent].x * s.x, worldScale[parent].y * s.y, worldScale[parent].z * s.z};
        }
    }

    // Table order is objectId order: Base, Arm, Hand, Aim, Origin Ref, Glow, Spin.
    const char* order[] = {"Base", "Arm", "Hand", "Aim", "Origin Ref", "Glow", "Spin"};
    const char* kinds[] = {"bone", "bone", "bone", "helper", "attachment", "bone", "bone"};
    for (u32 id = 0; id < 7; ++id) {
        CHECK(nodes.at(id).stringOf("name") == order[id]);
        CHECK(nodes.at(id).stringOf("kind") == kinds[id]);
        const i32 index = hierarchy.ObjectIdToNodeIndex(static_cast<i32>(id));
        REQUIRE(index >= 0);
        const Vector3f p = hierarchy.Nodes()[index].pivot;
        const Matrix44f& m = all[index];
        const Vector3f world{p.x * m.data[0][0] + p.y * m.data[1][0] + p.z * m.data[2][0] + m.data[3][0],
                             p.x * m.data[0][1] + p.y * m.data[1][1] + p.z * m.data[2][1] + m.data[3][1],
                             p.x * m.data[0][2] + p.y * m.data[1][2] + p.z * m.data[2][2] + m.data[3][2]};
        const Vector3f want = ToUnityPosition(space, world);
        CHECK(worldPos[id].x == Approx(want.x).epsilon(0).margin(1e-5));
        CHECK(worldPos[id].y == Approx(want.y).epsilon(0).margin(1e-5));
        CHECK(worldPos[id].z == Approx(want.z).epsilon(0).margin(1e-5));
    }
    CHECK(nodes.at(0).numberOf("parent") == -1);
    CHECK(nodes.at(2).numberOf("parent") == 1);
    CHECK(nodes.at(4).numberOf("parent") == 2);
    CHECK(nodes.at(6).numberOf("parent") == 5);
}

TEST_CASE("duplicate and slash node names stay addressable", "[unity]") {
    TempDir temp;
    mdx::Model model = uf::HierarchyEffect();
    model.bones[0].node.name = "Bone";
    model.bones[1].node.name = "Bone";
    model.bones[2].node.name = "A/B";
    model.helpers[0].node.name = "Bone#2"; // already what the second `Bone` becomes
    model.attachments[0].node.name = "quad_effect"; // the model's own root
    model.bones[3].node.name = "geoset_0";          // the mesh
    ExportedModel(std::move(model), temp.path);
    const json::Value doc = ReadJson(temp.path / "quad.effect.json");
    const json::Value& nodes = doc.arrayOf("nodes");
    const auto models = FbxModels(ReadFbx(temp.path / "quad.fbx"));

    std::vector<std::string> names;
    for (usize i = 0; i < nodes.size(); ++i)
        names.push_back(nodes.at(i).stringOf("name"));
    std::vector<std::string> sorted = names;
    std::sort(sorted.begin(), sorted.end());
    CHECK(std::adjacent_find(sorted.begin(), sorted.end()) == sorted.end());
    CHECK(names[0] == "Bone");
    CHECK(names[1] == "Bone#2");
    CHECK(names[2] == "A_B");
    for (const std::string& name : names) {
        CHECK(name.find('/') == std::string::npos);
        INFO(name);
        CHECK(CountNamed(models, name) == 1);
    }
    const json::Value& geosets = doc.arrayOf("geosets");
    REQUIRE(geosets.size() == 1);
    CHECK(CountNamed(models, geosets.at(0).stringOf("mesh")) == 1);
    CHECK(CountNamed(models, "quad_effect") == 1); // the root alone
}

TEST_CASE("geoset mesh names exist in the fbx", "[unity]") {
    TempDir temp;
    ExportedModel(uf::HierarchyEffect(), temp.path);
    const json::Value doc = ReadJson(temp.path / "quad.effect.json");
    const json::Value& geosets = doc.arrayOf("geosets");
    REQUIRE(geosets.size() == 1);
    const auto models = FbxModels(ReadFbx(temp.path / "quad.fbx"));
    for (usize g = 0; g < geosets.size(); ++g) {
        const std::string mesh = geosets.at(g).stringOf("mesh");
        CHECK(std::any_of(models.begin(), models.end(),
                          [&](const auto& m) { return m.first == mesh && m.second == "Mesh"; }));
    }
}

TEST_CASE("geosets drawn only at runtime keep their fbx mesh", "[unity]") {
    // Geoset 1: team colour and glow alone. Geoset 2: alpha 0 at rest, faded in
    // during Death. Geoset 3: alpha 0 throughout. Unity needs each mesh.
    using I = mdx::InterpolationType;
    mdx::Model model = uf::QuadEffect();
    for (const u32 replaceable : {1u, 2u}) {
        mdx::Texture texture;
        texture.replaceableId = replaceable;
        model.textures.push_back(texture);
    }
    mdx::Material team;
    for (const u32 t : {1u, 2u}) {
        mdx::Layer layer;
        layer.filterMode = t == 1 ? mdx::Layer::FilterMode::Additive : mdx::Layer::FilterMode::AddAlpha;
        layer.textureId = t;
        team.layers.push_back(layer);
    }
    model.materials.push_back(team);
    mdx::Geoset teamOnly = model.geosets[0];
    teamOnly.materialId = 1;
    model.geosets.push_back(teamOnly);
    model.geosets.push_back(model.geosets[0]);
    mdx::GeosetAnimation fade;
    fade.geosetId = 2;
    fade.alpha = 0.0f;
    fade.alphaTracks = uf::FixtureTrack<f32>(I::Linear, {0, 1400, 1700}, {0.0f, 0.0f, 1.0f});
    model.geosetAnimations.push_back(fade);
    model.geosets.push_back(model.geosets[0]);
    mdx::GeosetAnimation hidden;
    hidden.geosetId = 3;
    hidden.alpha = 0.0f;
    model.geosetAnimations.push_back(hidden);

    TempDir temp;
    ExportedModel(std::move(model), temp.path);
    const json::Value doc = ReadJson(temp.path / "quad.effect.json");
    const json::Value& geosets = doc.arrayOf("geosets");
    REQUIRE(geosets.size() == 4);
    const auto models = FbxModels(ReadFbx(temp.path / "quad.fbx"));
    for (usize g = 0; g < geosets.size(); ++g) {
        INFO("geoset " << g);
        const std::string mesh = geosets.at(g).stringOf("mesh");
        CHECK(std::any_of(models.begin(), models.end(),
                          [&](const auto& m) { return m.first == mesh && m.second == "Mesh"; }));
    }
    const std::string report = ReadText(temp.path / "quad_Report.txt");
    CHECK(report.find("skipped") == std::string::npos);
    CHECK(report.find("section") == std::string::npos);
    const std::string note = "hidden at rest / drawn only by team colour";
    CHECK(report.find("geoset 1: " + note) != std::string::npos);
    CHECK(report.find("geoset 2: " + note) != std::string::npos);
    CHECK(report.find("geoset 3: " + note) != std::string::npos);
    CHECK(report.find("geoset 0: " + note) == std::string::npos);
}

TEST_CASE("modulate layers report their gamma error, mod2x asks for hdr", "[unity]") {
    mdx::Model model = uf::QuadEffect();
    for (const auto mode : {mdx::Layer::FilterMode::Modulate, mdx::Layer::FilterMode::Modulate2x}) {
        mdx::Model m = model;
        m.materials[0].layers[0].filterMode = mode;
        TempDir temp;
        ExportedModel(std::move(m), temp.path);
        const std::string report = ReadText(temp.path / "quad_Report.txt");
        CHECK(report.find("gamma blend emulated") != std::string::npos);
        const bool hdr = report.find("needs an HDR colour target (values > 1)") != std::string::npos;
        CHECK(hdr == (mode == mdx::Layer::FilterMode::Modulate2x));
    }
}

TEST_CASE("billboard flags are carried", "[unity]") {
    TempDir temp;
    mdx::Model model = uf::HierarchyEffect();
    // Both bits set: the renderer (BillboardStack) tests the full billboard first.
    mdx::Bone both;
    both.node.name = "Both";
    both.node.objectId = 7;
    both.node.parentId = 2;
    both.node.flags = static_cast<mdx::Node::NodeFlag>(static_cast<u32>(mdx::Node::NodeFlag::Billboarded) |
                                                       static_cast<u32>(mdx::Node::NodeFlag::BillboardedLockZ));
    both.node.type = mdx::Node::NodeType::Bone;
    both.geosetId = mdx::Bone::MULTIPLE_GEOSETS;
    model.bones.push_back(both);
    model.pivotPoints.push_back(Vector3f{1, 1, 1});
    ExportedModel(std::move(model), temp.path);
    const json::Value doc = ReadJson(temp.path / "quad.effect.json");
    const json::Value& nodes = doc.arrayOf("nodes");
    const json::Value* glow = NodeNamed(nodes, "Glow");
    const json::Value* spin = NodeNamed(nodes, "Spin");
    const json::Value* arm = NodeNamed(nodes, "Arm");
    const json::Value* bothNode = NodeNamed(nodes, "Both");
    REQUIRE((glow && spin && arm && bothNode));
    CHECK(Obj(*bothNode, "billboard").stringOf("mode") == "full");
    CHECK(Obj(*glow, "billboard").stringOf("mode") == "full");
    CHECK(Obj(*spin, "billboard").stringOf("mode") == "lockZ");
    CHECK(Obj(*arm, "billboard").stringOf("mode") == "none");
    CHECK_FALSE(Obj(*glow, "billboard").boolOf("cameraAnchored"));
    CHECK_FALSE(Obj(*arm, "dontInherit").boolOf("t"));
}

TEST_CASE("every billboard branch is carried", "[unity]") {
    TempDir temp;
    ExportedModel(uf::BillboardEffect(), temp.path);
    const json::Value doc = ReadJson(temp.path / "quad.effect.json");
    const json::Value& nodes = doc.arrayOf("nodes");
    const std::pair<const char*, const char*> modes[] = {{"Base", "none"}, {"Glow", "full"},   {"BarX", "lockX"},
                                                         {"BarXTip", "none"}, {"BarY", "lockY"}, {"Anchor", "none"},
                                                         {"AnchorFull", "full"}};
    for (const auto& [name, mode] : modes) {
        INFO(name);
        const json::Value* node = NodeNamed(nodes, name);
        REQUIRE(node != nullptr);
        CHECK(Obj(*node, "billboard").stringOf("mode") == mode);
        CHECK(Obj(*node, "billboard").boolOf("cameraAnchored") == (std::string(name).rfind("Anchor", 0) == 0));
    }
    // The quad rides the X-locked bone, so Unity skins it rather than placing it.
    CHECK(doc.arrayOf("geosets").at(0).boolOf("skinned"));
}

// ---- Curves: WC3 tracks as Unity keys ------------------------------------------

namespace {

using Interp = mdx::InterpolationType;

template <typename T>
mdx::Track<T> MakeTrack(Interp interp, const std::vector<i32>& times, const std::vector<T>& values,
                        const std::vector<T>& inTans = {}, const std::vector<T>& outTans = {}) {
    mdx::Track<T> track;
    track.isUsed = true;
    track.interpolationType = interp;
    track.keyCount = times.size();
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

/// @p count ascending key times in [from, to], at least @p gap apart; the first
/// is @p from and the last @p to when asked.
std::vector<i32> RandomTimes(std::mt19937& rng, usize count, i32 from, i32 to, i32 gap, bool pinFrom,
                             bool pinTo) {
    const i32 slack = (to - from) - static_cast<i32>(count - 1) * gap;
    std::uniform_int_distribution<i32> offset(0, slack);
    std::vector<i32> times(count);
    for (i32& t : times)
        t = offset(rng);
    std::sort(times.begin(), times.end());
    for (usize i = 0; i < count; ++i)
        times[i] += from + static_cast<i32>(i) * gap;
    if (pinFrom)
        times.front() = from;
    if (pinTo)
        times.back() = to;
    return times;
}

SeqWindow RandomWindow(std::mt19937& rng) {
    std::uniform_int_distribution<i32> start(0, 3000), length(1200, 2500);
    const i32 s = start(rng);
    return {s, s + length(rng)};
}

/// Key times for a random track in @p w: about half key the window's edges,
/// the rest leave the wrap before the first key and after the last.
///
/// Spans are kept 100 ms or longer, as an effect's are: Unity holds a key's
/// time as f32 seconds, which moves a sample by about ulp(t) / span along it,
/// and on a steep span shorter than that the move alone passes 1e-5.
std::vector<i32> RandomWindowTimes(std::mt19937& rng, SeqWindow w) {
    std::uniform_int_distribution<int> count(2, 6), inset(100, 300);
    std::bernoulli_distribution pin(0.5);
    const bool pinStart = pin(rng), pinEnd = pin(rng);
    const i32 from = pinStart ? w.startMs : w.startMs + inset(rng);
    const i32 to = pinEnd ? w.endMs : w.endMs - inset(rng);
    return RandomTimes(rng, static_cast<usize>(count(rng)), from, to, 100, true, true);
}

/// A clip's time for track time @p ms, as the curves key it.
f32 ClipTime(SeqWindow w, i32 ms) {
    return static_cast<f32>(ms - w.startMs) / 1000.0f;
}

/// 1000 times across the window, plus every key in it and its neighbours.
std::vector<i32> SampleTimes(SeqWindow w, const std::vector<u32>& keyTimes) {
    std::vector<i32> ms;
    for (i64 i = 0; i < 1000; ++i)
        ms.push_back(w.startMs + static_cast<i32>(i * (w.endMs - w.startMs) / 999));
    for (const u32 stored : keyTimes)
        for (const i32 t : {mdx::keyTime(stored) - 1, mdx::keyTime(stored), mdx::keyTime(stored) + 1})
            if (t >= w.startMs && t <= w.endMs)
                ms.push_back(t);
    return ms;
}

/// Every sample of @p curve against @p want, within @p tolerance of it.
template <typename Want, typename Tolerance>
void CheckCurve(const UnityCurve& curve, SeqWindow w, const std::vector<i32>& times, Want want,
                Tolerance tolerance) {
    REQUIRE_FALSE(curve.empty());
    CHECK(curve.front().time == 0.0f);
    for (usize k = 1; k < curve.size(); ++k)
        CHECK(curve[k - 1].time < curve[k].time);
    CHECK(curve.back().time <= ClipTime(w, w.endMs));
    usize misses = 0;
    i32 firstMiss = 0;
    f32 gotAt = 0, wantAt = 0;
    for (const i32 ms : times) {
        const f32 expected = want(ms);
        const f32 got = uf::EvalUnityCurve(curve, ClipTime(w, ms));
        if (!(std::abs(got - expected) <= tolerance(expected))) {
            if (misses++ == 0) {
                firstMiss = ms;
                gotAt = got;
                wantAt = expected;
            }
        }
    }
    INFO("window [" << w.startMs << ", " << w.endMs << "], first miss at " << firstMiss << " ms: got "
                    << gotAt << ", want " << wantAt);
    CHECK(misses == 0);
}

f32 RelativeTolerance(f32 v) {
    return 1e-5f * std::max(1.0f, std::abs(v));
}

} // namespace

TEST_CASE("hermite and bezier match the renderer", "[unity]") {
    for (const Interp interp : {Interp::None, Interp::Linear, Interp::Hermite, Interp::Bezier}) {
        std::mt19937 rng(20261217u + static_cast<u32>(interp));
        std::uniform_real_distribution<f32> value(-1.0f, 1.0f), tangent(-2.0f, 2.0f), handle(-0.75f, 0.75f);
        for (int n = 0; n < 100; ++n) {
            const SeqWindow w = RandomWindow(rng);
            const std::vector<i32> times = RandomWindowTimes(rng, w);
            std::vector<f32> values, inTans, outTans;
            for (usize k = 0; k < times.size(); ++k) {
                values.push_back(value(rng));
                // Hermite tangents are derivatives; Bezier ones are control points by the key.
                inTans.push_back(interp == Interp::Bezier ? values.back() + handle(rng) : tangent(rng));
                outTans.push_back(interp == Interp::Bezier ? values.back() + handle(rng) : tangent(rng));
            }
            const auto track = MakeTrack<f32>(interp, times, values, inTans, outTans);
            const f32 def = value(rng);
            const f32 scale = n % 4 == 3 ? -0.5f : 1.0f;
            INFO("interp " << static_cast<u32>(interp) << ", track " << n << ", scale " << scale);
            CheckCurve(BakeScalar(track, w, def, scale), w, SampleTimes(w, track.timestamps),
                       [&](i32 ms) { return io::EvaluateTrackF32(track, ms, w.startMs, w.endMs, def) * scale; },
                       RelativeTolerance);
        }
    }
}

TEST_CASE("vector tracks map per component", "[unity]") {
    const UnitySpace space{1.0f / 128.0f};
    const auto map = [&](Vector3f v) { return ToUnityPosition(space, v); };
    for (const Interp interp : {Interp::Linear, Interp::Hermite, Interp::Bezier}) {
        std::mt19937 rng(7u + static_cast<u32>(interp));
        // Track units: a 128-unit swing is one Unity metre.
        std::uniform_real_distribution<f32> value(-128.0f, 128.0f), tangent(-256.0f, 256.0f),
            handle(-96.0f, 96.0f);
        const auto random3 = [&](auto& dist) { return Vector3f{dist(rng), dist(rng), dist(rng)}; };
        for (int n = 0; n < 50; ++n) {
            const SeqWindow w = RandomWindow(rng);
            const std::vector<i32> times = RandomWindowTimes(rng, w);
            std::vector<Vector3f> values, inTans, outTans;
            for (usize k = 0; k < times.size(); ++k) {
                values.push_back(random3(value));
                inTans.push_back(interp == Interp::Bezier ? values.back() + random3(handle) : random3(tangent));
                outTans.push_back(interp == Interp::Bezier ? values.back() + random3(handle) : random3(tangent));
            }
            const auto track = MakeTrack<Vector3f>(interp, times, values, inTans, outTans);
            const Vector3f def = random3(value);
            const std::array<UnityCurve, 3> curves = BakeVector(track, w, def, map);
            for (int c = 0; c < 3; ++c) {
                INFO("interp " << static_cast<u32>(interp) << ", track " << n << ", component " << c);
                CheckCurve(curves[c], w, SampleTimes(w, track.timestamps),
                           [&](i32 ms) {
                               const Vector3f v = map(io::EvaluateTrackVec3(track, ms, w.startMs, w.endMs, def));
                               return c == 0 ? v.x : c == 1 ? v.y : v.z;
                           },
                           [](f32) { return 1e-5f; });
            }
        }
    }
}

TEST_CASE("step tracks hold the lower key", "[unity]") {
    std::mt19937 rng(42);
    std::uniform_int_distribution<u32> textureId(0, 7);
    for (const Interp interp : {Interp::None, Interp::Linear}) {
        for (int n = 0; n < 50; ++n) {
            const SeqWindow w = RandomWindow(rng);
            const std::vector<i32> times = RandomWindowTimes(rng, w);
            std::vector<u32> values;
            for (usize k = 0; k < times.size(); ++k)
                values.push_back(textureId(rng));
            const auto track = MakeTrack<u32>(interp, times, values);
            const UnityCurve curve = BakeStep(track, w, 9u);
            INFO("interp " << static_cast<u32>(interp) << ", track " << n);
            CheckCurve(curve, w, SampleTimes(w, track.timestamps),
                       [&](i32 ms) { return static_cast<f32>(io::EvaluateTrackU32(track, ms, w.startMs, w.endMs, 9u)); },
                       [](f32) { return 0.0f; });
        }
    }
}

TEST_CASE("default value when keys live only in another sequence", "[unity]") {
    const SeqWindow stand{0, 1000};
    const SeqWindow birth{2000, 3000};
    const auto alpha = MakeTrack<f32>(Interp::Linear, {0, 500, 1000}, {0.0f, 0.5f, 0.25f});
    REQUIRE(io::EvaluateTrackF32(alpha, 2500, birth.startMs, birth.endMs, 1.0f) == 1.0f);

    const UnityCurve curve = BakeScalar(alpha, birth, 1.0f);
    REQUIRE(curve.size() == 1);
    CHECK(curve[0].time == 0.0f);
    CHECK(curve[0].value == 1.0f);

    CHECK(BakeScalar(alpha, stand, 1.0f).size() > 1);
    const UnityCurve zeroLength = BakeScalar(alpha, {500, 500}, 1.0f);
    REQUIRE(zeroLength.size() == 1);
    CHECK(zeroLength[0].value == 0.5f);
    const mdx::Track<f32> unused;
    const UnityCurve none = BakeScalar(unused, stand, 0.75f);
    REQUIRE(none.size() == 1);
    CHECK(none[0].value == 0.75f);
}

TEST_CASE("keys outside the window are ignored, edges wrap", "[unity]") {
    const SeqWindow w{1000, 2000};
    const auto track = MakeTrack<f32>(Interp::Hermite, {100, 900, 1200, 1600, 1900, 2100, 2500},
                                      {9.0f, -9.0f, 1.0f, -0.5f, 0.75f, 9.0f, -9.0f},
                                      {3.0f, 3.0f, 0.5f, -1.0f, 2.0f, 3.0f, 3.0f},
                                      {-3.0f, -3.0f, 1.5f, 0.25f, -2.0f, -3.0f, -3.0f});
    const UnityCurve curve = BakeScalar(track, w, 0.0f);
    REQUIRE(curve.size() >= 2);
    CHECK(curve.front().time == 0.0f);
    CHECK(curve.front().value == Approx(io::EvaluateTrackF32(track, w.startMs, w.startMs, w.endMs, 0.0f)));
    CHECK(curve.back().time == ClipTime(w, w.endMs));
    CHECK(curve.back().value == Approx(io::EvaluateTrackF32(track, w.endMs, w.startMs, w.endMs, 0.0f)));
    for (const UnityKey& key : curve) {
        CHECK(key.time >= 0.0f);
        CHECK(key.time <= ClipTime(w, w.endMs));
    }
    CheckCurve(curve, w, SampleTimes(w, track.timestamps),
               [&](i32 ms) { return io::EvaluateTrackF32(track, ms, w.startMs, w.endMs, 0.0f); },
               RelativeTolerance);

    // The jumps: onto a first key one millisecond in, and past two keys sharing a time.
    for (const Interp interp : {Interp::Linear, Interp::Hermite, Interp::Bezier}) {
        const auto jumps = MakeTrack<f32>(interp, {500, 1001, 1500, 1500, 1800}, {5.0f, 0.5f, -0.25f, 0.75f, 0.0f},
                                          {1.0f, 0.25f, 0.5f, -0.5f, 0.0f}, {-1.0f, 0.75f, 0.0f, 1.0f, 0.5f});
        std::vector<i32> every;
        for (i32 ms = w.startMs; ms <= w.endMs; ++ms)
            every.push_back(ms);
        INFO("interp " << static_cast<u32>(interp));
        CheckCurve(BakeScalar(jumps, w, 0.0f), w, every,
                   [&](i32 ms) { return io::EvaluateTrackF32(jumps, ms, w.startMs, w.endMs, 0.0f); },
                   RelativeTolerance);
    }
}

TEST_CASE("global sequence window", "[unity]") {
    const std::vector<u32> globalSequences{1700};
    auto track = MakeTrack<f32>(Interp::Bezier, {200, 800, 1500}, {0.25f, 1.0f, -0.5f},
                                {0.0f, 1.5f, -1.0f}, {0.75f, 0.5f, 0.0f});
    track.globalSequenceId = 0;
    const SeqWindow gs{0, static_cast<i32>(globalSequences[0])};
    const UnityCurve curve = BakeScalar(track, gs, 0.5f);

    // The playing sequence's window does not reach the track; the global clock runs
    // over three loops and the looping clip plays it from the wrapped time.
    std::vector<i32> clock;
    for (i64 i = 0; i < 1000; ++i)
        clock.push_back(static_cast<i32>(i * 3 * gs.endMs / 1000));
    usize misses = 0;
    for (const i32 ms : clock) {
        const io::TrackTime tt = io::GlobalSequenceTime(track.globalSequenceId, globalSequences, ms, 5000, 6000, -1, false);
        REQUIRE(tt.start == gs.startMs);
        REQUIRE(tt.end == gs.endMs);
        const f32 want = io::EvaluateTrackF32(track, tt.time, tt.start, tt.end, 0.5f);
        const f32 got = uf::EvalUnityCurve(curve, ClipTime(gs, tt.time));
        if (!(std::abs(got - want) <= RelativeTolerance(want)))
            ++misses;
    }
    CHECK(misses == 0);

    // A clock held at the loop's end samples the end, which the curve's last key holds.
    const io::TrackTime end = io::GlobalSequenceTime(track.globalSequenceId, globalSequences, gs.endMs, 5000, 6000, -1, true);
    REQUIRE(end.time == gs.endMs);
    CHECK(curve.back().time == ClipTime(gs, gs.endMs));
    CHECK(curve.back().value == Approx(io::EvaluateTrackF32(track, end.time, end.start, end.end, 0.5f)).epsilon(0).margin(1e-6));
}

// ---- Clips: node curves per sequence and per global sequence ------------------

namespace {

constexpr f64 kPi = 3.14159265358979323846;

/// A key component as CurveToJson writes it: a number, or "inf" / "-inf" for a constant tangent.
f32 KeyNumber(const json::Value& v) {
    if (v.isString()) {
        REQUIRE((v.asString() == "inf" || v.asString() == "-inf"));
        return v.asString() == "inf" ? std::numeric_limits<f32>::infinity() : -std::numeric_limits<f32>::infinity();
    }
    return static_cast<f32>(v.asNumber());
}

UnityCurve CurveFromJson(const json::Value& keys) {
    UnityCurve curve;
    for (usize k = 0; k < keys.size(); ++k) {
        const json::Value& key = keys.at(k);
        REQUIRE(key.size() == 4);
        curve.push_back({KeyNumber(key.at(0)), KeyNumber(key.at(1)), KeyNumber(key.at(2)), KeyNumber(key.at(3))});
    }
    return curve;
}

const char* const kProps[10] = {"localPosition.x", "localPosition.y", "localPosition.z", "localRotation.x",
                                "localRotation.y", "localRotation.z", "localRotation.w", "localScale.x",
                                "localScale.y",    "localScale.z"};

/// One clip of the `.effect.json`: its curves by node and property (index in kProps).
struct ClipCurves {
    std::map<std::pair<u32, int>, UnityCurve> curves;
    const UnityCurve* Find(u32 node, int prop) const {
        const auto it = curves.find({node, prop});
        return it == curves.end() ? nullptr : &it->second;
    }
};

ClipCurves ReadClip(const json::Value& clip) {
    ClipCurves out;
    const json::Value& curves = clip.arrayOf("curves");
    for (usize c = 0; c < curves.size(); ++c) {
        const json::Value& entry = curves.at(c);
        const std::string prop = entry.stringOf("prop");
        const auto at = std::find_if(std::begin(kProps), std::end(kProps), [&](const char* p) { return prop == p; });
        REQUIRE(at != std::end(kProps));
        const u32 node = static_cast<u32>(entry.numberOf("node"));
        const int index = static_cast<int>(at - std::begin(kProps));
        REQUIRE(out.curves.count({node, index}) == 0);
        out.curves[{node, index}] = CurveFromJson(entry.arrayOf("keys"));
    }
    return out;
}

using Vec3d = std::array<f64, 3>;
using Mat3d = std::array<Vec3d, 3>; // [row][column]

/// Column-vector affine map, x -> L x + p.
struct Affine {
    Mat3d L{};
    Vec3d p{};
};

Mat3d QuatMatrix(f64 x, f64 y, f64 z, f64 w) {
    return {{{1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)},
             {2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)},
             {2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)}}};
}

Mat3d MulM(const Mat3d& a, const Mat3d& b) {
    Mat3d m{};
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j)
            for (int k = 0; k < 3; ++k)
                m[i][j] += a[i][k] * b[k][j];
    return m;
}

Vec3d MulV(const Mat3d& a, const Vec3d& v) {
    return {a[0][0] * v[0] + a[0][1] * v[1] + a[0][2] * v[2], a[1][0] * v[0] + a[1][1] * v[1] + a[1][2] * v[2],
            a[2][0] * v[0] + a[2][1] * v[1] + a[2][2] * v[2]};
}

// Unity's basis from Warcraft III's, (x, y, z) -> (-y, z, x), and back.
Vec3d ToU(const Vec3d& v) {
    return {-v[1], v[2], v[0]};
}
Vec3d FromU(const Vec3d& u) {
    return {u[2], -u[0], u[1]};
}

/// A Warcraft III frame (row-vector, rows the axes, row 3 the origin) as a Unity world map.
Affine UnityFromFrame(const Matrix44f& frame, f64 unitScale) {
    Affine out;
    for (int j = 0; j < 3; ++j) {
        Vec3d e{};
        e[j] = 1;
        const Vec3d x = FromU(e);
        Vec3d ax{};
        for (int i = 0; i < 3; ++i)
            for (int c = 0; c < 3; ++c)
                ax[c] += x[i] * frame.data[i][c];
        const Vec3d col = ToU(ax);
        for (int i = 0; i < 3; ++i)
            out.L[i][j] = col[i];
    }
    out.p = ToU({frame.data[3][0] * unitScale, frame.data[3][1] * unitScale, frame.data[3][2] * unitScale});
    return out;
}

/// The rotation of a Unity linear part, through the exporter's own polar decomposition.
Quaternion PolarRotation(const Mat3d& L) {
    Matrix44f m = Matrix44f::identity();
    for (int i = 0; i < 3; ++i) {
        Vec3d e{};
        e[i] = 1;
        const Vec3d row = FromU(MulV(L, ToU(e)));
        for (int c = 0; c < 3; ++c)
            m.data[i][c] = static_cast<f32>(row[c]);
    }
    return DecomposeToUnity(UnitySpace{1.0f}, m).r;
}

f64 Norm(const Mat3d& L) {
    f64 n = 0;
    for (const Vec3d& row : L)
        for (const f64 x : row)
            n += x * x;
    return std::sqrt(n);
}

} // namespace

TEST_CASE("node world transforms match the hierarchy", "[unity]") {
    TempDir temp;
    Exported e = ExportedModel(uf::AnimatedEffect(), temp.path);
    const json::Value doc = ReadJson(temp.path / "quad.effect.json");
    const json::Value& nodes = doc.arrayOf("nodes");
    const mdx::Model& model = e.adapter.SourceModel();
    REQUIRE(nodes.size() == 10);
    const json::Value& sequences = doc.arrayOf("sequences");
    const json::Value& globals = doc.arrayOf("globalSequences");
    REQUIRE(sequences.size() == model.sequences.size());
    REQUIRE(globals.size() == model.globalSequences.size());
    std::vector<ClipCurves> globalClips;
    for (usize k = 0; k < globals.size(); ++k)
        globalClips.push_back(ReadClip(globals.at(k)));

    io::MdxHierarchy hierarchy;
    hierarchy.Build(model);
    const f64 unitScale = UnityExportOptions{}.unitScale;
    std::vector<i32> hierarchyIndex(nodes.size()), parents(nodes.size());
    std::vector<std::array<f32, 10>> bind(nodes.size());
    for (usize i = 0; i < nodes.size(); ++i) {
        hierarchyIndex[i] = hierarchy.ObjectIdToNodeIndex(static_cast<i32>(i));
        REQUIRE(hierarchyIndex[i] >= 0);
        parents[i] = static_cast<i32>(nodes.at(i).numberOf("parent"));
        REQUIRE(parents[i] < static_cast<i32>(i));
        const json::Value& b = Obj(nodes.at(i), "bind");
        for (int c = 0; c < 3; ++c) {
            bind[i][c] = static_cast<f32>(b.arrayOf("t").at(c).asNumber());
            bind[i][7 + c] = static_cast<f32>(b.arrayOf("s").at(c).asNumber());
        }
        for (int c = 0; c < 4; ++c)
            bind[i][3 + c] = static_cast<f32>(b.arrayOf("r").at(c).asNumber());
    }

    for (usize q = 0; q < model.sequences.size(); ++q) {
        const mdx::Sequence& seq = model.sequences[q];
        const i32 start = static_cast<i32>(seq.intervalStart), end = static_cast<i32>(seq.intervalEnd);
        const ClipCurves clip = ReadClip(sequences.at(q));
        std::vector<Matrix44f> bones, all;
        f64 worstPos = 0, worstAngle = 0;
        usize misses = 0;
        std::string firstMiss;
        for (i64 n = 0; n < 1000; ++n) {
            const i32 tau = static_cast<i32>(n * (end - start) / 999);
            const i32 global = static_cast<i32>((n * 37) % 5000); // a clock of its own
            hierarchy.Evaluate(start + tau, start, end, model.globalSequences, bones, all, nullptr, global);
            std::vector<Affine> world(nodes.size());
            for (usize i = 0; i < nodes.size(); ++i) {
                // The node's local T, R, S: from this clip, else the global sequence's, else bind.
                std::array<f64, 10> v{};
                for (int p = 0; p < 10; ++p) {
                    v[p] = bind[i][p];
                    if (const UnityCurve* c = clip.Find(static_cast<u32>(i), p)) {
                        v[p] = uf::EvalUnityCurve(*c, static_cast<f32>(tau) / 1000.0f);
                        continue;
                    }
                    for (usize k = 0; k < globalClips.size(); ++k) {
                        if (const UnityCurve* c = globalClips[k].Find(static_cast<u32>(i), p)) {
                            const io::TrackTime gt = io::GlobalSequenceTime(static_cast<u32>(k), model.globalSequences,
                                                                            start + tau, start, end, global);
                            v[p] = uf::EvalUnityCurve(*c, static_cast<f32>(gt.time) / 1000.0f);
                        }
                    }
                }
                const f64 qn = std::sqrt(v[3] * v[3] + v[4] * v[4] + v[5] * v[5] + v[6] * v[6]);
                REQUIRE(qn > 0.5);
                Mat3d L = QuatMatrix(v[3] / qn, v[4] / qn, v[5] / qn, v[6] / qn);
                for (int r = 0; r < 3; ++r)
                    for (int c = 0; c < 3; ++c)
                        L[r][c] *= v[7 + c];
                const Vec3d t{v[0], v[1], v[2]};
                if (parents[i] < 0) {
                    world[i] = {L, t};
                } else {
                    const Affine& parent = world[static_cast<usize>(parents[i])];
                    const Vec3d moved = MulV(parent.L, t);
                    world[i] = {MulM(parent.L, L),
                                {parent.p[0] + moved[0], parent.p[1] + moved[1], parent.p[2] + moved[2]}};
                }

                const io::HierarchyNode& h = hierarchy.Nodes()[static_cast<usize>(hierarchyIndex[i])];
                const Affine want = UnityFromFrame(io::FrameFromSkin(all[static_cast<usize>(hierarchyIndex[i])], h.pivot),
                                                   unitScale);
                f64 pos = 0;
                for (int c = 0; c < 3; ++c)
                    pos = std::max(pos, std::abs(world[i].p[c] - want.p[c]));
                const f64 angle = AngleDeg(PolarRotation(world[i].L), PolarRotation(want.L));
                // The linear part as a whole, scale included: a 0.05 degree turn of it moves an entry by |L| * 0.05 deg.
                f64 linear = 0;
                for (int r = 0; r < 3; ++r)
                    for (int c = 0; c < 3; ++c)
                        linear = std::max(linear, std::abs(world[i].L[r][c] - want.L[r][c]));
                const bool ok = pos <= 1e-5 && angle <= 0.05 && linear <= Norm(want.L) * 0.05 * kPi / 180 + 1e-5;
                worstPos = std::max(worstPos, pos);
                worstAngle = std::max(worstAngle, angle);
                if (!ok && misses++ == 0)
                    firstMiss = nodes.at(i).stringOf("name") + " at " + std::to_string(tau) + " ms: position " +
                                std::to_string(pos) + ", angle " + std::to_string(angle) + ", linear " +
                                std::to_string(linear);
            }
        }
        INFO(seq.name << ": worst position " << worstPos << ", worst angle " << worstAngle << "; first miss "
                      << firstMiss);
        CHECK(misses == 0);
    }
}

TEST_CASE("a resampled jump holds between the milliseconds", "[unity]") {
    // Free (DontInherit, resampled) jumps onto its first translation key at 100 ms of
    // Birth. Between the samples either side Unity must hold, not swing past both.
    TempDir temp;
    ExportedModel(uf::AnimatedEffect(), temp.path);
    const json::Value doc = ReadJson(temp.path / "quad.effect.json");
    const ClipCurves birth = ReadClip(doc.arrayOf("sequences").at(0));
    const f32 before = 0.099f, after = 0.100f;
    std::mt19937 rng(7);
    std::uniform_real_distribution<f32> fraction(0.0f, 1.0f);
    std::vector<f32> times{0.0995f};
    for (int n = 0; n < 16; ++n)
        times.push_back(before + (after - before) * fraction(rng));
    f64 jump = 0;
    for (int p = 0; p < 3; ++p) {
        const UnityCurve* c = birth.Find(4, p);
        REQUIRE(c != nullptr);
        const f64 a = uf::EvalUnityCurve(*c, before), b = uf::EvalUnityCurve(*c, after);
        jump = std::max(jump, std::abs(b - a));
        for (const f32 t : times) {
            const f64 v = uf::EvalUnityCurve(*c, t);
            INFO("localPosition " << p << " at " << t << " s: " << v << ", sides " << a << " and " << b);
            CHECK(v >= std::min(a, b) - 1e-6);
            CHECK(v <= std::max(a, b) + 1e-6);
            CHECK(v == a); // a step: the renderer shows the earlier sample until the next millisecond
        }
    }
    REQUIRE(jump > 1e-3); // the fixture still has its jump
}

TEST_CASE("rotation reduction stays within tolerance", "[unity]") {
    const UnityExportOptions options;
    const SeqWindow w{1000, 3000};
    const auto quat = [](Vector3f axis, f32 deg) { return uf::AxisAngle(axis, deg); };
    const std::vector<i32> times{1000, 1400, 1900, 2300, 3000};
    const std::vector<Quaternion> values{quat({0, 0, 1}, 0), quat({0, 0, 1}, 80), quat({1, 1, 0}, 120),
                                         quat({1, 0, 1}, -60), quat({0, 1, 0}, 30)};
    std::vector<Quaternion> inTans, outTans;
    for (usize k = 0; k < values.size(); ++k) {
        inTans.push_back(Mul(values[k], quat({1, 0, 0}, 15)));
        outTans.push_back(Mul(values[k], quat({0, 1, 0}, -20)));
    }
    for (const Interp interp : {Interp::Linear, Interp::Hermite, Interp::Bezier}) {
        INFO("interp " << static_cast<u32>(interp));
        const auto track = MakeTrack<Quaternion>(interp, times, values, inTans, outTans);
        const std::array<UnityCurve, 4> curves = BakeRotation(track, w, options);
        const usize samples = static_cast<usize>((w.endMs - w.startMs) * options.rotationSampleHz / 1000) + 1;
        for (const UnityCurve& c : curves) {
            REQUIRE(c.size() == curves[0].size());
            CHECK(c.size() < samples);
        }
        f32 worst = 0;
        for (i64 n = 0; n < 1000; ++n) {
            const i32 ms = w.startMs + static_cast<i32>(n * (w.endMs - w.startMs) / 999);
            const f32 t = ClipTime(w, ms);
            const Quaternion got{uf::EvalUnityCurve(curves[0], t), uf::EvalUnityCurve(curves[1], t),
                                 uf::EvalUnityCurve(curves[2], t), uf::EvalUnityCurve(curves[3], t)};
            const f32 len = std::sqrt(got.x * got.x + got.y * got.y + got.z * got.z + got.w * got.w);
            const Quaternion unit{got.x / len, got.y / len, got.z / len, got.w / len};
            const Quaternion want =
                ToUnityRotation(io::EvaluateTrackQuat(track, ms, w.startMs, w.endMs, Quaternion{0, 0, 0, 1}));
            worst = std::max(worst, AngleDeg(unit, want));
        }
        INFO("worst " << worst << " deg over " << curves[0].size() << " keys");
        CHECK(worst <= options.rotationToleranceDeg);
    }
}

TEST_CASE("zero-length sequences bake to a constant clip", "[unity]") {
    TempDir temp;
    mdx::Model model = uf::AnimatedEffect();
    model.sequences[1].intervalStart = model.sequences[1].intervalEnd = 1500;
    model.globalSequences.push_back(0);
    mdx::Track<Vector3f>& scale = model.bones[2].node.scalingTracks; // Hand
    scale.globalSequenceId = 1;
    ExportedModel(std::move(model), temp.path);
    const json::Value doc = ReadJson(temp.path / "quad.effect.json");
    const auto check = [](const json::Value& clip) {
        INFO(clip.stringOf("name"));
        CHECK(clip.numberOf("length") == Approx(1.0 / 60.0).epsilon(0).margin(1e-7));
        const json::Value& curves = clip.arrayOf("curves");
        CHECK(curves.size() > 0);
        for (usize c = 0; c < curves.size(); ++c) {
            const UnityCurve curve = CurveFromJson(curves.at(c).arrayOf("keys"));
            REQUIRE(curve.size() == 1);
            CHECK(std::isfinite(curve[0].time));
            CHECK(std::isfinite(curve[0].value));
            CHECK(std::isfinite(curve[0].inSlope));
            CHECK(std::isfinite(curve[0].outSlope));
        }
    };
    check(doc.arrayOf("sequences").at(1));
    REQUIRE(doc.arrayOf("globalSequences").size() == 2);
    check(doc.arrayOf("globalSequences").at(1));
}

TEST_CASE("sequence metadata", "[unity]") {
    TempDir temp;
    ExportedModel(uf::AnimatedEffect(), temp.path);
    const json::Value doc = ReadJson(temp.path / "quad.effect.json");
    const json::Value& sequences = doc.arrayOf("sequences");
    REQUIRE(sequences.size() == 2);
    const json::Value& birth = sequences.at(0);
    const json::Value& stand = sequences.at(1);
    CHECK(birth.stringOf("name") == "Birth");
    CHECK_FALSE(birth.boolOf("loop"));
    CHECK(birth.numberOf("length") == Approx(1.0).epsilon(0).margin(1e-7));
    CHECK(birth.numberOf("rarity") == Approx(0.25).epsilon(0).margin(1e-7));
    CHECK(birth.numberOf("moveSpeed") == Approx(150.0).epsilon(0).margin(1e-5));
    CHECK(stand.stringOf("name") == "Stand");
    CHECK(stand.boolOf("loop"));
    CHECK(stand.numberOf("length") == Approx(2.0).epsilon(0).margin(1e-7));
    CHECK(stand.numberOf("rarity") == Approx(0.0).epsilon(0).margin(1e-7));
    CHECK(stand.numberOf("moveSpeed") == Approx(270.0).epsilon(0).margin(1e-5));
    CHECK(birth.arrayOf("materialCurves").size() == 0);

    const json::Value& globals = doc.arrayOf("globalSequences");
    REQUIRE(globals.size() == 1);
    CHECK(globals.at(0).stringOf("name") == "globalSequence_0");
    CHECK(globals.at(0).boolOf("loop"));
    CHECK(globals.at(0).numberOf("length") == Approx(1.2).epsilon(0).margin(1e-7));
    // Spin (node 5) runs on the global sequence alone; Base (node 0) on the sequences alone.
    const ClipCurves global = ReadClip(globals.at(0));
    const ClipCurves birthCurves = ReadClip(birth);
    CHECK(global.Find(5, 0) != nullptr);
    CHECK(global.Find(5, 3) != nullptr);
    CHECK(birthCurves.Find(5, 0) == nullptr);
    CHECK(birthCurves.Find(5, 3) == nullptr);
    CHECK(birthCurves.Find(0, 0) != nullptr);
    CHECK(global.Find(0, 0) == nullptr);
    // Free (node 4) has DontInheritRotation: every property is resampled.
    for (int p = 0; p < 10; ++p)
        CHECK(birthCurves.Find(4, p) != nullptr);
}

TEST_CASE("clip picks drop and rename sequences", "[unity]") {
    TempDir temp;
    Exported e(uf::AnimatedEffect());
    ExportSubject subject;
    subject.source = &e.adapter;
    subject.provider = &e.provider;
    subject.outPath = temp.path;
    subject.modelName = "quad";
    UnityExportOptions options;
    options.legacy = true;
    options.clips = {{0, false, {}}, {1, true, "Idle"}};
    const UnityExportResult result = ExportModelAsUnity(subject, options);
    INFO(result.error);
    REQUIRE(result.ok);
    const json::Value doc = ReadJson(temp.path / "quad.effect.json");
    const json::Value& sequences = doc.arrayOf("sequences");
    REQUIRE(sequences.size() == 1);
    CHECK(sequences.at(0).stringOf("name") == "Idle");
    CHECK(sequences.at(0).numberOf("length") == Approx(2.0).epsilon(0).margin(1e-7));
}

TEST_CASE("a step key round-trips through the json", "[unity]") {
    const f32 inf = std::numeric_limits<f32>::infinity();
    const UnityCurve curve{{0.0f, 1.0f, 0.0f, inf}, {0.5f, 2.0f, -inf, 0.25f}};
    const json::ParseResult parsed = json::Parse(json::Write(CurveToJson(curve)));
    REQUIRE(parsed.ok());
    const json::Value& keys = *parsed.value;
    REQUIRE(keys.size() == 2);
    REQUIRE(keys.at(0).at(3).isString());
    CHECK(keys.at(0).at(3).asString() == "inf");
    REQUIRE(keys.at(1).at(2).isString());
    CHECK(keys.at(1).at(2).asString() == "-inf");
    CHECK(keys.at(1).at(3).isNumber());
    const UnityCurve back = CurveFromJson(keys);
    REQUIRE(back.size() == 2);
    CHECK(back[0].outSlope == inf);
    CHECK(back[1].inSlope == -inf);
    CHECK(back[1].outSlope == 0.25f);
    CHECK(back[1].value == 2.0f);
    // The step holds the first key over the span.
    CHECK(uf::EvalUnityCurve(back, 0.4f) == 1.0f);
}

// ---- Material layers ------------------------------------------------------

namespace {

/// `layers[j]` for (geoset, material, layer), and its index.
std::pair<usize, const json::Value*> LayerAt(const json::Value& layers, u32 geoset, u32 material, u32 layer) {
    for (usize j = 0; j < layers.size(); ++j) {
        const json::Value& entry = layers.at(j);
        if (entry.u32Of("geoset") == geoset && entry.u32Of("material") == material && entry.u32Of("layer") == layer)
            return {j, &entry};
    }
    return {0, nullptr};
}

/// The `materialCurves` entry of @p clip for layer @p j and @p prop, as a curve.
std::optional<UnityCurve> MaterialCurve(const json::Value& clip, usize j, const std::string& prop) {
    const json::Value& curves = clip.arrayOf("materialCurves");
    std::optional<UnityCurve> found;
    for (usize c = 0; c < curves.size(); ++c) {
        const json::Value& entry = curves.at(c);
        if (entry.u32Of("layer") != j || entry.stringOf("prop") != prop)
            continue;
        REQUIRE_FALSE(found.has_value());
        found = CurveFromJson(entry.arrayOf("keys"));
    }
    return found;
}

f32 Component(const Vector3f& v, int c) {
    return c == 0 ? v.x : c == 1 ? v.y : v.z;
}

std::vector<u32> Timestamps(std::initializer_list<const std::vector<u32>*> tracks) {
    std::vector<u32> out;
    for (const std::vector<u32>* t : tracks)
        out.insert(out.end(), t->begin(), t->end());
    return out;
}

json::Value LayeredExport(const fs::path& folder) {
    Exported e(uf::LayeredEffect());
    for (int i = 0; i < 7; ++i)
        e.provider.files[i == 0 ? "Textures\\Quad.blp" : "Textures\\Quad" + std::to_string(i + 1) + ".blp"] =
            uf::SolidPng();
    const UnityExportResult result = Export(e, folder);
    INFO(result.error);
    REQUIRE(result.ok);
    return ReadJson(folder / "quad.effect.json");
}

} // namespace

TEST_CASE("layer state comes from the renderer tables", "[unity]") {
    TempDir temp;
    const json::Value doc = LayeredExport(temp.path);
    const json::Value& layers = doc.arrayOf("layers");
    REQUIRE(layers.size() == 9);
    const char* const gx[7] = {"Opaque", "AlphaKey", "Blend", "Add", "Add", "Modulate", "Modulate2X"};
    const char* const src[7] = {"One", "One", "SrcAlpha", "SrcAlpha", "SrcAlpha", "DstColor", "DstColor"};
    const char* const dst[7] = {"Zero", "Zero", "OneMinusSrcAlpha", "One", "One", "Zero", "SrcColor"};
    const f64 ref[7] = {0.0, 192.0 / 255.0, 4.0 / 255.0, 4.0 / 255.0, 4.0 / 255.0, 4.0 / 255.0, 4.0 / 255.0};
    for (u32 i = 0; i < 7; ++i) {
        INFO("layer " << i);
        const json::Value* layer = LayerAt(layers, 0, 0, i).second;
        REQUIRE(layer != nullptr);
        CHECK(layer->u32Of("filterMode") == i);
        CHECK(layer->stringOf("gxAlpha") == gx[i]);
        CHECK(layer->stringOf("srcBlend") == src[i]);
        CHECK(layer->stringOf("dstBlend") == dst[i]);
        CHECK(layer->numberOf("alphaRef") == Approx(ref[i]).epsilon(0).margin(1e-7));
        // TwoSided, NoDepthTest, NoDepthSet, Unshaded, Unfogged on layers 0-4.
        CHECK(layer->stringOf("cull") == (i == 0 ? "Off" : "Back"));
        CHECK(layer->stringOf("zTest") == (i == 1 ? "Always" : "LessEqual"));
        CHECK(layer->boolOf("zWrite") == (i < 2));
        CHECK(layer->boolOf("unshaded") == (i == 3));
        // Additive and the modulates are unfogged by mode, as the renderer has them.
        CHECK(layer->boolOf("unfogged") == (i >= 3));
    }
    // Draw order: layer order within a geoset, the priority plane between materials.
    for (u32 i = 1; i < 7; ++i)
        CHECK(LayerAt(layers, 0, 0, i).second->numberOf("renderQueueOffset") >
              LayerAt(layers, 0, 0, i - 1).second->numberOf("renderQueueOffset"));
    CHECK(LayerAt(layers, 1, 1, 0).second->numberOf("renderQueueOffset") >
          LayerAt(layers, 0, 0, 6).second->numberOf("renderQueueOffset"));
}

TEST_CASE("promotion state matches ResolveLayerMaterial", "[unity]") {
    TempDir temp;
    const json::Value doc = LayeredExport(temp.path);
    const json::Value& layers = doc.arrayOf("layers");
    const json::Value* key = LayerAt(layers, 0, 0, 1).second;
    REQUIRE(key != nullptr);
    CHECK(key->boolOf("promotable"));
    const json::Value& promoted = Obj(*key, "promoted");
    CHECK(promoted.stringOf("gxAlpha") == "Blend");
    CHECK(promoted.numberOf("alphaRef") == Approx(192.0 / 255.0).epsilon(0).margin(1e-7));
    CHECK(promoted.stringOf("srcBlend") == "SrcAlpha");
    CHECK(promoted.stringOf("dstBlend") == "OneMinusSrcAlpha");
    const json::Value* opaque = LayerAt(layers, 0, 0, 0).second;
    CHECK(opaque->boolOf("promotable"));
    CHECK(Obj(*opaque, "promoted").stringOf("gxAlpha") == "Blend");
    CHECK(Obj(*opaque, "promoted").numberOf("alphaRef") == Approx(4.0 / 255.0).epsilon(0).margin(1e-7));
    CHECK_FALSE(LayerAt(layers, 0, 0, 2).second->boolOf("promotable"));
}

TEST_CASE("alpha reference resolves as the renderer's constant buffer", "[unity]") {
    using renderer::bls::GxMatAlpha;
    for (const GxMatAlpha mode : {GxMatAlpha::Opaque, GxMatAlpha::AlphaKey, GxMatAlpha::Blend, GxMatAlpha::Add,
                                  GxMatAlpha::Modulate, GxMatAlpha::Modulate2X})
        for (const f32 explicitRef : {-1.0f, 0.3f}) {
            renderer::bls::MatParams mat;
            mat.alpha = mode;
            mat.alphaRef = explicitRef;
            renderer::bls::SdPsCbA cb;
            renderer::bls::BuildSdPsCbA(cb, renderer::bls::FrameInputs{}, mat);
            CHECK(renderer::bls::ResolveAlphaRef(mat) == cb.alphaRef);
        }
}

TEST_CASE("material curves match the adapter", "[unity]") {
    TempDir temp;
    const json::Value doc = LayeredExport(temp.path);
    const mdx::Model model = uf::LayeredEffect();
    io::MdxModelAdapter adapter{uf::LayeredEffect()};
    const json::Value& layers = doc.arrayOf("layers");
    const usize j = LayerAt(layers, 0, 0, 2).first;
    const json::Value* layer = LayerAt(layers, 0, 0, 2).second;
    REQUIRE(layer != nullptr);
    const mdx::GeosetAnimation& ga = model.geosetAnimations[0];
    const mdx::Track<f32>& layerAlpha = model.materials[0].layers[2].alphaTracks;
    const std::vector<u32> keyTimes =
        Timestamps({&ga.alphaTracks.timestamps, &ga.colorTracks.timestamps, &layerAlpha.timestamps});
    const json::Value& sequences = doc.arrayOf("sequences");
    REQUIRE(sequences.size() == model.sequences.size());
    for (usize q = 0; q < sequences.size(); ++q) {
        const json::Value& clip = sequences.at(q);
        INFO(clip.stringOf("name"));
        const SeqWindow w{static_cast<i32>(model.sequences[q].intervalStart),
                          static_cast<i32>(model.sequences[q].intervalEnd)};
        const std::vector<i32> times = SampleTimes(w, keyTimes);
        const auto frame = [&](i32 ms) {
            ClipRef ref{static_cast<i32>(q), ms};
            const PoseRequest request = PoseRequest::OneClip(ref);
            return adapter.Evaluate(request);
        };
        const auto alphaTolerance = [](f32 v) { return RelativeTolerance(v); };
        const auto colourTolerance = [](f32) { return 1.0f / 255.0f; };

        const std::optional<UnityCurve> la = MaterialCurve(clip, j, "_LayerAlpha");
        REQUIRE(la.has_value());
        CheckCurve(*la, w, times,
                   [&](i32 ms) {
                       for (const auto& s : frame(ms).layerAlphas)
                           if (s.materialId == 0 && s.layerIndex == 2)
                               return s.alpha;
                       return -1.0f;
                   },
                   alphaTolerance);
        const std::optional<UnityCurve> gaCurve = MaterialCurve(clip, j, "_GeosetAlpha");
        REQUIRE(gaCurve.has_value());
        CheckCurve(*gaCurve, w, times, [&](i32 ms) { return frame(ms).geosetAlphas[0]; }, alphaTolerance);
        const char* const channels[3] = {"_GeosetColor.r", "_GeosetColor.g", "_GeosetColor.b"};
        for (int c = 0; c < 3; ++c) {
            INFO(channels[c]);
            const std::optional<UnityCurve> colour = MaterialCurve(clip, j, channels[c]);
            REQUIRE(colour.has_value());
            CheckCurve(*colour, w, times, [&](i32 ms) { return Component(frame(ms).geosetColors[0], c); }, colourTolerance);
        }
        // A layer without an alpha track has no curve; the static value rides `static`.
        CHECK_FALSE(MaterialCurve(clip, LayerAt(layers, 0, 0, 3).first, "_LayerAlpha").has_value());
    }
    const json::Value& still = Obj(*layer, "static");
    CHECK(still.numberOf("layerAlpha") == Approx(1.0).epsilon(0).margin(1e-7));
    CHECK(still.numberOf("geosetAlpha") == Approx(1.0).epsilon(0).margin(1e-7));
    CHECK(still.arrayOf("geosetColor").size() == 3);
}

TEST_CASE("uv animation and texture flipbook", "[unity]") {
    TempDir temp;
    const json::Value doc = LayeredExport(temp.path);
    const mdx::Model model = uf::LayeredEffect();
    const json::Value& layers = doc.arrayOf("layers");
    const usize uvLayer = LayerAt(layers, 0, 0, 5).first;
    const usize flipLayer = LayerAt(layers, 0, 0, 6).first;
    CHECK(layers.at(uvLayer).numberOf("uvAnimation") == 0);
    CHECK(layers.at(flipLayer).numberOf("uvAnimation") == -1);
    const mdx::TextureAnimation& uv = model.textureAnimations[0];
    const mdx::Track<u32>& flip = model.materials[0].layers[6].textureIdTracks;
    const json::Value& sequences = doc.arrayOf("sequences");
    for (usize q = 0; q < sequences.size(); ++q) {
        const json::Value& clip = sequences.at(q);
        INFO(clip.stringOf("name"));
        const SeqWindow w{static_cast<i32>(model.sequences[q].intervalStart),
                          static_cast<i32>(model.sequences[q].intervalEnd)};
        const std::vector<i32> times =
            SampleTimes(w, Timestamps({&uv.translationTracks.timestamps, &uv.scalingTracks.timestamps,
                                       &flip.timestamps}));
        const char* const axes[3] = {".x", ".y", ".z"};
        for (int c = 0; c < 3; ++c) {
            const std::optional<UnityCurve> t = MaterialCurve(clip, uvLayer, std::string("_UvT") + axes[c]);
            REQUIRE(t.has_value());
            CheckCurve(*t, w, times,
                       [&](i32 ms) {
                           return Component(io::EvaluateTrackVec3(uv.translationTracks, ms, w.startMs, w.endMs, {0, 0, 0}), c);
                       },
                       RelativeTolerance);
            const std::optional<UnityCurve> s = MaterialCurve(clip, uvLayer, std::string("_UvS") + axes[c]);
            REQUIRE(s.has_value());
            CheckCurve(*s, w, times,
                       [&](i32 ms) {
                           return Component(io::EvaluateTrackVec3(uv.scalingTracks, ms, w.startMs, w.endMs, {1, 1, 1}), c);
                       },
                       RelativeTolerance);
        }
        // The rotation runs on global sequence 0, not on the sequences.
        CHECK_FALSE(MaterialCurve(clip, uvLayer, "_UvR.w").has_value());
        const std::optional<UnityCurve> index = MaterialCurve(clip, flipLayer, "_TexIndex");
        REQUIRE(index.has_value());
        CheckCurve(*index, w, times,
                   [&](i32 ms) {
                       return static_cast<f32>(io::EvaluateTrackU32(flip, ms, w.startMs, w.endMs,
                                                                   model.materials[0].layers[6].textureId));
                   },
                   [](f32) { return 0.0f; });
    }
    const json::Value& global = doc.arrayOf("globalSequences").at(0);
    for (const char* prop : {"_UvR.x", "_UvR.y", "_UvR.z", "_UvR.w"})
        CHECK(MaterialCurve(global, uvLayer, prop).has_value());
    CHECK_FALSE(MaterialCurve(global, uvLayer, "_UvT.x").has_value());
}

TEST_CASE("wrap flags follow the sampler", "[unity]") {
    TempDir temp;
    const json::Value doc = LayeredExport(temp.path);
    const json::Value& textures = doc.arrayOf("textures");
    REQUIRE(textures.size() == 9);
    CHECK(textures.at(0).boolOf("wrapU"));
    CHECK_FALSE(textures.at(0).boolOf("wrapV"));
    CHECK_FALSE(textures.at(1).boolOf("wrapU"));
    CHECK_FALSE(textures.at(1).boolOf("wrapV"));
}

TEST_CASE("layer textures pair with the written files", "[unity]") {
    TempDir temp;
    const json::Value doc = LayeredExport(temp.path);
    const json::Value& layers = doc.arrayOf("layers");
    const json::Value& textures = doc.arrayOf("textures");
    REQUIRE(layers.size() == 9);
    REQUIRE(textures.size() == 9);
    for (usize j = 0; j < layers.size(); ++j) {
        INFO("layer " << j);
        const i64 t = static_cast<i64>(layers.at(j).numberOf("texture", -1));
        REQUIRE(t >= 0);
        REQUIRE(static_cast<usize>(t) < textures.size());
        const std::string png = textures.at(static_cast<usize>(t)).stringOf("png");
        REQUIRE_FALSE(png.empty());
        CHECK(fs::exists(temp.path / io::FsPathFromUtf8(png)));
        CHECK(layers.at(j).numberOf("replaceable") == textures.at(static_cast<usize>(t)).numberOf("replaceable"));
    }
    CHECK(textures.at(1).stringOf("png") == "quad_Texture_Quad2.png");
    CHECK(LayerAt(layers, 0, 0, 1).second->numberOf("texture") == 1);
    // Every texture the flipbook can show, its static one included, sorted.
    const json::Value& ids = LayerAt(layers, 0, 0, 6).second->arrayOf("textureIds");
    const u32 expected[5] = {0, 1, 2, 3, 6};
    REQUIRE(ids.size() == 5);
    for (u32 k = 0; k < 5; ++k)
        CHECK(ids.at(k).asU32() == expected[k]);

    // Team colour: player 0's red, a 4x4 swatch as the viewer bakes it.
    const json::Value* team = LayerAt(layers, 1, 1, 0).second;
    REQUIRE(team != nullptr);
    CHECK(team->numberOf("replaceable") == 1);
    const std::string teamPng = textures.at(static_cast<usize>(team->numberOf("texture"))).stringOf("png");
    const std::string bytes = ReadText(temp.path / io::FsPathFromUtf8(teamPng));
    const std::optional<textures::Texture> image =
        textures::png::Parser().parse({reinterpret_cast<const u8*>(bytes.data()), bytes.size()});
    REQUIRE(image.has_value());
    REQUIRE(image->mipData(0).size() >= 4);
    CHECK(image->mipData(0)[0] == 255);
    CHECK(image->mipData(0)[1] == 3);
    CHECK(image->mipData(0)[2] == 3);
    CHECK(textures.at(8).numberOf("replaceable") == 2);
    CHECK(fs::exists(temp.path / io::FsPathFromUtf8(textures.at(8).stringOf("png"))));
}

namespace {

std::vector<u8> ColourPng(u8 r, u8 g, u8 b) {
    textures::Texture texture = textures::Texture::create2D(textures::PixelFormat::RGBA8, 4, 4, 1);
    const std::span<u8> pixels = texture.mipData(0);
    for (usize p = 0; p < pixels.size(); p += 4) {
        pixels[p] = r;
        pixels[p + 1] = g;
        pixels[p + 2] = b;
        pixels[p + 3] = 255;
    }
    return textures::png::Writer().write(texture);
}

std::array<u8, 3> FirstPixel(const fs::path& png) {
    const std::string bytes = ReadText(png);
    const std::optional<textures::Texture> image =
        textures::png::Parser().parse({reinterpret_cast<const u8*>(bytes.data()), bytes.size()});
    REQUIRE(image.has_value());
    REQUIRE(image->mipData(0).size() >= 3);
    return {image->mipData(0)[0], image->mipData(0)[1], image->mipData(0)[2]};
}

/// The file the FBX's diffuse texture names for the mesh @p mesh: Model -> Material -> Texture -> Video.
std::string FbxFileOfMesh(const fbx::File& file, const std::string& mesh) {
    const fbx::Node* objects = file.find("Objects");
    const fbx::Node* connections = file.find("Connections");
    REQUIRE(objects != nullptr);
    REQUIRE(connections != nullptr);
    std::map<i64, const fbx::Node*> byId;
    i64 model = 0;
    for (const fbx::Node& node : objects->children) {
        byId[node.properties.at(0).integer] = &node;
        const std::string& full = node.properties.at(1).text;
        if (node.name == "Model" && full.substr(0, full.find('\0')) == mesh)
            model = node.properties.at(0).integer;
    }
    REQUIRE(model != 0);
    const auto childOf = [&](i64 parent, const char* kind) -> i64 {
        for (const fbx::Node& c : connections->children) {
            const i64 child = c.properties.at(1).integer;
            if (c.properties.at(2).integer == parent && byId.count(child) && byId[child]->name == kind)
                return child;
        }
        return 0;
    };
    const i64 material = childOf(model, "Material");
    REQUIRE(material != 0);
    const i64 texture = childOf(material, "Texture");
    REQUIRE(texture != 0);
    const i64 video = childOf(texture, "Video");
    REQUIRE(video != 0);
    const fbx::Node* name = byId[video]->child("RelativeFilename");
    REQUIRE(name != nullptr);
    return name->properties.at(0).text;
}

} // namespace

TEST_CASE("fbx images and the effectJson textures name the same files", "[unity]") {
    // Two `fire.blp` from different folders; the FBX meets the second first.
    mdx::Model model = uf::QuadEffect(2);
    model.textures[0].fileName = "A\\fire.blp";
    model.textures[1].fileName = "B\\fire.blp";
    model.materials[0].layers.resize(1);
    model.materials[0].layers[0].textureId = 1;
    mdx::Material second = model.materials[0];
    second.layers[0].textureId = 0;
    model.materials.push_back(second);
    mdx::Geoset other = model.geosets[0];
    other.materialId = 1;
    model.geosets.push_back(std::move(other));
    const std::array<std::array<u8, 3>, 2> colours = {{{250, 10, 10}, {10, 10, 250}}};

    TempDir temp;
    Exported e(model);
    e.provider.files["A\\fire.blp"] = ColourPng(colours[0][0], colours[0][1], colours[0][2]);
    e.provider.files["B\\fire.blp"] = ColourPng(colours[1][0], colours[1][1], colours[1][2]);
    const UnityExportResult result = Export(e, temp.path);
    INFO(result.error);
    REQUIRE(result.ok);
    const json::Value doc = ReadJson(temp.path / "quad.effect.json");
    const json::Value& textures = doc.arrayOf("textures");
    const json::Value& geosets = doc.arrayOf("geosets");
    REQUIRE(textures.size() == 2);
    REQUIRE(geosets.size() == 2);
    const fbx::File file = ReadFbx(temp.path / "quad.fbx");
    for (usize g = 0; g < 2; ++g) {
        INFO("geoset " << g);
        const u32 t = model.materials[model.geosets[g].materialId].layers[0].textureId;
        const std::string fbxName = FbxFileOfMesh(file, geosets.at(g).stringOf("mesh"));
        CHECK(textures.at(t).stringOf("png") == fbxName);
        CHECK(FirstPixel(temp.path / io::FsPathFromUtf8(fbxName)) == colours[t]);
    }
}

namespace {

/// A device that only records texture uploads, for the viewer's swatch path.
class RecordingDevice final : public gfx::IGFXDevice {
public:
    struct Upload {
        gfx::TextureDesc desc;
        std::vector<u8> pixels;
    };
    std::vector<Upload> uploads;

    gfx::TextureHandle CreateTexture(const gfx::TextureDesc& desc, const void* initialPixels) override {
        Upload upload{desc, {}};
        if (initialPixels != nullptr) {
            const u8* bytes = static_cast<const u8*>(initialPixels);
            upload.pixels.assign(bytes, bytes + static_cast<usize>(desc.width) * desc.height * 4);
        }
        uploads.push_back(std::move(upload));
        return static_cast<gfx::TextureHandle>(uploads.size());
    }
    gfx::BufferHandle CreateBuffer(const gfx::BufferDesc&, const void*) override { return {}; }
    gfx::ShaderHandle CreateShader(gfx::ShaderStage, const void*, usize) override { return {}; }
    gfx::PipelineHandle CreateGraphicsPipeline(const gfx::GraphicsPipelineDesc&) override { return {}; }
    gfx::PipelineHandle CreateComputePipeline(const gfx::ComputePipelineDesc&) override { return {}; }
    gfx::SamplerHandle CreateSampler(const gfx::SamplerDesc&) override { return {}; }
    void Destroy(gfx::BufferHandle) override {}
    void Destroy(gfx::TextureHandle) override {}
    void Destroy(gfx::ShaderHandle) override {}
    void Destroy(gfx::PipelineHandle) override {}
    void Destroy(gfx::SamplerHandle) override {}
    void UpdateBuffer(gfx::BufferHandle, const void*, usize) override {}
    void* MapBuffer(gfx::BufferHandle) override { return nullptr; }
    void UnmapBuffer(gfx::BufferHandle) override {}
    gfx::SwapChainHandle CreateSwapChain(void*, i32, i32, gfx::Format) override { return {}; }
    void ResizeSwapChain(gfx::SwapChainHandle, i32, i32) override {}
    void DestroySwapChain(gfx::SwapChainHandle) override {}
    void Present(gfx::SwapChainHandle) override {}
    void WaitIdle() override {}
    gfx::TextureHandle GetSwapChainBackBuffer(gfx::SwapChainHandle) override { return {}; }
    gfx::TextureHandle GetSwapChainBackBufferLinear(gfx::SwapChainHandle) override { return {}; }
    gfx::Format GetSwapChainFormat(gfx::SwapChainHandle) const override { return gfx::Format::R8G8B8A8_UNORM; }
    gfx::TextureHandle CreateColorTarget(i32, i32, gfx::Format) override { return {}; }
    gfx::TextureHandle CreateDepthTarget(i32, i32, gfx::Format) override { return {}; }
    bool IsTextureSrgb(gfx::TextureHandle) const override { return false; }
    gfx::IGFXCommandList* GetImmediateContext() override { return nullptr; }
    GfxApi GetApi() const override { return GfxApi::D3D11; }
    const char* GetDeviceName() const override { return "recording"; }
    gfx::Format PreferredDepthStencilFormat() const override { return gfx::Format::D32_FLOAT; }
};

} // namespace

TEST_CASE("the team swatch helper is what the viewer bakes and uploads", "[unity]") {
    namespace assets = ::whiteout::flakes::renderer::assets;
    RecordingDevice device;
    assets::TextureAssetManager textureAssets(device);
    assets::ReplaceableTextureManager replaceables(device, textureAssets);
    u32 handle = 0;
    for (const std::array<u8, 3>& c : {std::array<u8, 3>{255, 3, 3}, std::array<u8, 3>{0, 66, 255}, std::array<u8, 3>{12, 200, 77}}) {
        INFO(int(c[0]) << "," << int(c[1]) << "," << int(c[2]));
        const assets::TeamTexturePixels swatch = assets::BakeTeamColorSwatch(c[0], c[1], c[2]);

        // The staged path (BakeSlot).
        renderer::model::Actor actor;
        actor.handle = ++handle; // its own slot entry, not a respawn of the last
        actor.SetTeamColor(c[0], c[1], c[2]);
        replaceables.RegisterModelSlot(actor, 0, 1);
        const auto& staged = actor.render.stagedTextures.at(0);
        CHECK(staged.width == swatch.width);
        CHECK(staged.height == swatch.height);
        CHECK(staged.pixels == swatch.pixels);

        // The SD upload path, with the alpha its only caller ORs in.
        const u32 rgba = u32(c[0]) | (u32(c[1]) << 8) | (u32(c[2]) << 16) | 0xFF000000u;
        const usize before = device.uploads.size();
        replaceables.GetSdTeamColorTextureFor(rgba);
        REQUIRE(device.uploads.size() == before + 1);
        const RecordingDevice::Upload& upload = device.uploads.back();
        CHECK(upload.desc.width == swatch.width);
        CHECK(upload.desc.height == swatch.height);
        CHECK(upload.desc.format == gfx::Format::R8G8B8A8_UNORM);
        CHECK(upload.pixels == swatch.pixels);
    }
}

TEST_CASE("an unresolved replaceable texture is reported without a png", "[unity]") {
    TempDir temp;
    mdx::Model model = uf::QuadEffect();
    model.textures[0].fileName.clear();
    model.textures[0].replaceableId = 11;
    Exported e(std::move(model));
    const UnityExportResult result = Export(e, temp.path);
    INFO(result.error);
    REQUIRE(result.ok);
    const json::Value doc = ReadJson(temp.path / "quad.effect.json");
    REQUIRE(doc.arrayOf("textures").size() == 1);
    const json::Value& texture = doc.arrayOf("textures").at(0);
    CHECK(texture.numberOf("replaceable") == 11);
    CHECK(texture.find("png") == nullptr);
    CHECK(std::any_of(result.report.begin(), result.report.end(),
                      [](const std::string& line) { return line.find("replaceable 11") != std::string::npos; }));
}

TEST_CASE("gamma error estimate", "[unity]") {
    using renderer::bls::GxMatAlpha;
    const f32 b = UnityExportOptions{}.gammaBackground;
    CHECK(EstimateGammaError(GxMatAlpha::Opaque, 0.5f).maxAbs8 < 0.5f);
    CHECK(EstimateGammaError(GxMatAlpha::Add, b, b).maxAbs8 < 0.5f);
    CHECK(EstimateGammaError(GxMatAlpha::Add, 0.5f, b).maxAbs8 > 1.0f);
    CHECK(EstimateGammaError(GxMatAlpha::Blend, 0.0f, b).maxAbs8 > 1.0f);
    const GammaError blend = EstimateGammaError(GxMatAlpha::Blend, 0.0f, b);
    CHECK(blend.mean8 <= blend.maxAbs8);
    CHECK(blend.mean8 > 0.0f);
    for (int i = 0; i < 1000; ++i) {
        const f32 x = static_cast<f32>(i) / 999.0f;
        CHECK(SrgbToLinear(LinearToSrgb(x)) == Approx(x).epsilon(0).margin(1e-6));
    }
    CHECK(SrgbToLinear(0.5f) == Approx(0.214041).epsilon(0).margin(1e-6));
}

TEST_CASE("camera is exported in unity space", "[unity]") {
    TempDir temp;
    mdx::Model model = uf::QuadEffect();
    mdx::Camera camera;
    camera.name = "Camera01";
    camera.position = Vector3f{100, 0, 50};
    camera.targetPosition = Vector3f{0, 20, 10};
    camera.fieldOfView = 0.9f;
    camera.nearClippingPlane = 16.0f;
    camera.farClippingPlane = 2560.0f;
    model.cameras.push_back(camera);
    mdx::Camera second = camera;
    second.name = "Camera02";
    second.targetPositionTracks = uf::FixtureTrack<Vector3f>(mdx::InterpolationType::Linear, {0, 100},
                                                             {Vector3f{0, 0, 0}, Vector3f{1, 1, 1}});
    model.cameras.push_back(second);
    Exported e(std::move(model));
    const UnityExportResult result = Export(e, temp.path);
    INFO(result.error);
    REQUIRE(result.ok);

    const json::Value doc = ReadJson(temp.path / "quad.effect.json");
    const json::Value& cameras = doc.arrayOf("cameras");
    REQUIRE(cameras.size() == 2);
    const UnitySpace space{UnityExportOptions{}.unitScale};
    const json::Value& c = cameras.at(0);
    CHECK(c.stringOf("name") == "Camera01");
    const Vector3f wantPos = ToUnityPosition(space, Vector3f{100, 0, 50});
    const Vector3f wantTarget = ToUnityPosition(space, Vector3f{0, 20, 10});
    const Vector3f pos = ArrayVec3(c.arrayOf("position")), target = ArrayVec3(c.arrayOf("target"));
    CHECK(pos.x == Approx(wantPos.x).epsilon(0).margin(1e-6));
    CHECK(pos.y == Approx(wantPos.y).epsilon(0).margin(1e-6));
    CHECK(pos.z == Approx(wantPos.z).epsilon(0).margin(1e-6));
    CHECK(target.x == Approx(wantTarget.x).epsilon(0).margin(1e-6));
    CHECK(target.y == Approx(wantTarget.y).epsilon(0).margin(1e-6));
    CHECK(target.z == Approx(wantTarget.z).epsilon(0).margin(1e-6));
    CHECK(c.f32Of("fovDiagonal") == 0.9f);
    CHECK(c.f32Of("near") == Approx(16.0 / 128.0).epsilon(0).margin(1e-6));
    CHECK(c.f32Of("far") == Approx(2560.0 / 128.0).epsilon(0).margin(1e-6));

    // An animated track is not exported: the report says so, and only for that camera.
    const auto& report = result.report;
    const auto says = [&](const char* name) {
        return std::any_of(report.begin(), report.end(), [&](const std::string& line) {
            return line.find(name) != std::string::npos && line.find("animation not exported (target position)") != std::string::npos;
        });
    };
    CHECK(says("Camera02"));
    CHECK_FALSE(says("Camera01"));
}

// ----------------------------------------------------------------------------
// The Unity testbed's fixtures. Hidden: it writes real files into
// $EFFECT_FIXTURE_DIR and skips when that is unset. Per model one folder holding
//   <name>.mdx, Textures\*.blp  the model and its textures, for the viewer;
//   <name>.fbx/.effect.json, <name>_Texture_*.png, <name>_Report.txt  the export;
//   expected.json  the renderer's own numbers for the Unity tests to meet.
// The viewer opens the folder as it is: the BLPs sit where the MDX names them.
// The export reads the same texture through a memory provider (as a PNG), as
// every test here does. Where the file system ignores case `Textures/` and the
// export's `textures/` are one folder; the file names differ, so nothing clashes.
// ----------------------------------------------------------------------------

namespace {

json::Value Arr3(const Vector3f& v) {
    json::Value out = json::Value::array();
    for (const f32 c : {v.x, v.y, v.z})
        out.push(json::Value::number(c));
    return out;
}

json::Value Arr4(const Quaternion& q) {
    json::Value out = json::Value::array();
    for (const f32 c : {q.x, q.y, q.z, q.w})
        out.push(json::Value::number(c));
    return out;
}

Vector3f Normalized(const Vector3f& v) {
    const f32 n = std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z);
    return {v.x / n, v.y / n, v.z / n};
}

bool IsBillboard(const json::Value& node) {
    const json::Value* billboard = node.find("billboard");
    return billboard != nullptr && billboard->stringOf("mode") != "none";
}

/// The goldens of one exported model. Times are seconds into the sequence;
/// global sequences run on the same clock (`globalTimeMs` = time into the sequence).
json::Value ExpectedJson(const mdx::Model& model, const json::Value& effectJson, f32 unitScale) {
    const UnitySpace space{unitScale};
    const json::Value& nodes = effectJson.arrayOf("nodes");
    io::MdxHierarchy hierarchy;
    hierarchy.Build(model);

    // The world pose of every node of the table, in Unity space, as the renderer evaluates it.
    struct Pose {
        Vector3f t;
        Quaternion r;
        Mat3d L;
    };
    const auto poses = [&](i32 timeMs, i32 start, i32 end, const io::MdxBillboardCamera* camera) {
        std::vector<Matrix44f> bones, all;
        hierarchy.Evaluate(start + timeMs, start, end, model.globalSequences, bones, all, camera, timeMs);
        std::vector<Pose> out;
        for (usize i = 0; i < nodes.size(); ++i) {
            const i32 index = hierarchy.ObjectIdToNodeIndex(static_cast<i32>(i));
            REQUIRE(index >= 0);
            const io::HierarchyNode& h = hierarchy.Nodes()[static_cast<usize>(index)];
            const Affine world = UnityFromFrame(io::FrameFromSkin(all[static_cast<usize>(index)], h.pivot), unitScale);
            out.push_back({{static_cast<f32>(world.p[0]), static_cast<f32>(world.p[1]), static_cast<f32>(world.p[2])},
                           PolarRotation(world.L), world.L});
        }
        return out;
    };

    const io::MdxBillboardCamera cameras[3] = {
        {{500, -300, 200}, Normalized({-500, 300, -200}), {0, 0, 1}},
        {{-200, 400, 100}, Normalized({200, -400, -60}), {0, 0, 1}},
        {{0, -600, 900}, Normalized({0, 600, -900}), {0, 0, 1}},
    };
    bool anyBillboard = false;
    for (usize i = 0; i < nodes.size(); ++i)
        anyBillboard = anyBillboard || IsBillboard(nodes.at(i));

    json::Value nodeWorld = json::Value::array(), billboard = json::Value::array();
    for (usize q = 0; q < model.sequences.size(); ++q) {
        const i32 start = static_cast<i32>(model.sequences[q].intervalStart);
        const i32 end = static_cast<i32>(model.sequences[q].intervalEnd);
        for (int k = 0; k <= 8; ++k) {
            const i32 tau = (end - start) * k / 8;
            const f64 seconds = tau / 1000.0;
            const std::vector<Pose> plain = poses(tau, start, end, nullptr);
            for (usize i = 0; i < nodes.size(); ++i) {
                json::Value entry = json::Value::object();
                entry.set("seq", json::Value::number(static_cast<f64>(q)));
                entry.set("time", json::Value::number(seconds));
                entry.set("node", json::Value::string(nodes.at(i).stringOf("name")));
                entry.set("t", Arr3(plain[i].t));
                entry.set("r", Arr4(plain[i].r));
                nodeWorld.push(std::move(entry));
            }
            if (!anyBillboard)
                continue;
            for (const io::MdxBillboardCamera& camera : cameras) {
                const std::vector<Pose> faced = poses(tau, start, end, &camera);
                for (usize i = 0; i < nodes.size(); ++i) {
                    json::Value entry = json::Value::object();
                    entry.set("camEye", Arr3(ToUnityPosition(space, camera.eye)));
                    entry.set("camForward", Arr3(ToUnityDirection(camera.forward)));
                    entry.set("camUp", Arr3(ToUnityDirection(camera.up)));
                    entry.set("seq", json::Value::number(static_cast<f64>(q)));
                    entry.set("time", json::Value::number(seconds));
                    entry.set("node", json::Value::string(nodes.at(i).stringOf("name")));
                    entry.set("r", Arr4(faced[i].r));
                    entry.set("t", Arr3(faced[i].t));
                    // The images of Unity's local X, Y, Z: `r` drops the mirror of an X-locked node.
                    json::Value axes = json::Value::array();
                    for (int j = 0; j < 3; ++j)
                        for (int c = 0; c < 3; ++c)
                            axes.push(json::Value::number(faced[i].L[c][j]));
                    entry.set("axes", std::move(axes));
                    billboard.push(std::move(entry));
                }
            }
        }
    }

    // The projection's vertical field of view, from the camera the renderer builds from the model's.
    const f32 fovDiagonal = model.cameras.empty() ? 0.9f : model.cameras[0].fieldOfView;
    renderer::Camera camera;
    camera.SetFovDiagonal(fovDiagonal);
    json::Value fov = json::Value::array();
    for (const f32 aspect : {0.5f, 1.0f, 4.0f / 3.0f, 16.0f / 9.0f, 2.0f, 21.0f / 9.0f}) {
        json::Value entry = json::Value::object();
        entry.set("aspect", json::Value::number(aspect));
        entry.set("fovDiagonal", json::Value::number(fovDiagonal));
        entry.set("rad", json::Value::number(camera.VerticalFovAt(aspect)));
        fov.push(std::move(entry));
    }

    // Warcraft III's blend in 8-bit gamma, from the renderer's blend factors.
    using renderer::bls::GxMatAlpha;
    json::Value gamma = json::Value::array();
    const Vector3f sources[] = {{0, 0, 0}, {1, 1, 1}, {0.5f, 0.5f, 0.5f}, {1, 0.25f, 0}, {0.2f, 0.6f, 0.9f}};
    for (const GxMatAlpha mode : {GxMatAlpha::Opaque, GxMatAlpha::Blend, GxMatAlpha::Add, GxMatAlpha::Modulate,
                                  GxMatAlpha::Modulate2X})
        for (const f32 background : {0.0f, 0.16f, 0.5f, 1.0f})
            for (const Vector3f& s : sources)
                for (const f32 a : {0.0f, 0.25f, 0.5f, 1.0f}) {
                    json::Value entry = json::Value::object();
                    entry.set("mode", json::Value::string(GxAlphaName(mode)));
                    entry.set("background", json::Value::number(background));
                    entry.set("s", Arr3(s));
                    entry.set("a", json::Value::number(a));
                    json::Value expected = json::Value::array();
                    for (const f32 c : {s.x, s.y, s.z})
                        expected.push(json::Value::number(std::round(Wc3GammaBlend(mode, c, a, background) * 255.0f)));
                    entry.set("expected8", std::move(expected));
                    gamma.push(std::move(entry));
                }

    // Stage 4 (R27): what the viewer's event pool fires at 60 Hz, step by step, on every clip: a fresh actor
    // playing the clip (a loop twice, else once and held), its global clock starting with it. An SND fires once
    // a tick, the rest as many times as they cross keys; an unknown kind never.
    json::Value events = json::Value::array();
    if (!model.eventObjects.empty()) {
        io::MdxModelAdapter adapter{mdx::Model(model)};
        const auto configs = adapter.GetEventObjects();
        using Kind = renderer::model::EventObjectConfig::Kind;
        for (usize q = 0; q < model.sequences.size(); ++q) {
            const mdx::Sequence& seq = model.sequences[q];
            const i32 start = static_cast<i32>(seq.intervalStart);
            const i32 len = std::max(0, static_cast<i32>(seq.intervalEnd) - start);
            const bool loop = !mdx::hasFlag(seq.flags, mdx::Sequence::Flag::NonLooping) && len > 0;
            const i32 runMs = loop ? 2 * len : len + 500;
            const u32 steps = static_cast<u32>((static_cast<i64>(runMs) * 60 + 999) / 1000);
            std::vector<i32> last(configs.size(), -1);
            for (u32 step = 0; step < steps; ++step) {
                const i32 elapsed = static_cast<i32>(std::lround((step + 1) * 1000.0 / 60.0));
                const i32 local = loop ? start + elapsed % len : start + std::min(elapsed, len);
                for (usize i = 0; i < configs.size(); ++i) {
                    const auto& cfg = configs[i];
                    if (cfg.kind == Kind::Unknown || cfg.eventTrackTimes.empty())
                        continue;
                    i32 frame = local, lo = start, hi = start + len;
                    if (cfg.globalSequenceId != 0xFFFFFFFFu && cfg.globalSequenceId < model.globalSequences.size()) {
                        const i32 dur = static_cast<i32>(model.globalSequences[cfg.globalSequenceId]);
                        if (dur == 0)
                            continue;
                        frame = elapsed % dur;
                        lo = 0;
                        hi = dur - 1;
                    }
                    if (last[i] < 0)
                        last[i] = lo - 1;
                    i32 n = renderer::effects::CrossedKeyCount(cfg.eventTrackTimes, last[i], frame, lo, hi);
                    last[i] = frame;
                    if (n > 0 && cfg.kind == Kind::SND)
                        n = 1;
                    if (n <= 0)
                        continue;
                    json::Value v = json::Value::object();
                    v.set("seq", json::Value::number(static_cast<f64>(q)));
                    v.set("step", json::Value::number(step));
                    v.set("name", json::Value::string(cfg.name));
                    v.set("count", json::Value::number(n));
                    events.push(std::move(v));
                }
            }
        }
    }

    json::Value out = json::Value::object();
    out.set("events", std::move(events));
    out.set("nodeWorld", std::move(nodeWorld));
    out.set("billboard", std::move(billboard));
    out.set("fovVertical", std::move(fov));
    out.set("gamma", std::move(gamma));
    return out;
}

} // namespace

TEST_CASE("unity fixtures are written", "[.fixtures]") {
    const char* dir = std::getenv("EFFECT_FIXTURE_DIR");
    if (dir == nullptr || *dir == '\0')
        SKIP("EFFECT_FIXTURE_DIR is not set");

    // A pair of current default exports alongside the editable legacy fixtures below.
    Exported sample(uf::SpriteBlendEffect());
    sample.provider.files["Textures\\Quad.blp"] = uf::SolidPng();
    for (const auto* name : {"First", "Second"}) {
        ExportSubject subject;
        subject.source = &sample.adapter;
        subject.provider = &sample.provider;
        subject.modelName = name;
        subject.outPath = io::FsPathFromUtf8(dir) / "Transfer~" / name;
        UnityExportOptions options;
        options.batch = true;
        REQUIRE(ExportModelAsUnity(subject, options).ok);
    }

    struct Fixture {
        const char* name;
        mdx::Model model;
        /// More files the provider serves (child models, SpawnData.slk), written beside the MDX for the viewer too.
        std::map<std::string, std::vector<u8>> files;
    };
    std::vector<Fixture> fixtures;
    fixtures.push_back({"QuadEffect", uf::QuadEffect()});
    fixtures.push_back({"HierarchyEffect", uf::HierarchyEffect()});
    fixtures.push_back({"BillboardEffect", uf::BillboardEffect()});
    fixtures.push_back({"AnimatedEffect", uf::AnimatedEffect()});
    fixtures.push_back({"LayeredEffect", uf::LayeredEffect()});
    fixtures.push_back({"CompareEffect", uf::CompareEffect()});
    fixtures.push_back({"SpriteBlendEffect", uf::SpriteBlendEffect()});
    fixtures.push_back({"SpriteAnimatedEffect", uf::SpriteAnimatedEffect()});
    fixtures.push_back({"SpriteSquirtEffect", uf::SpriteSquirtEffect()});
    fixtures.push_back({"SpriteGlobalVisibilityEffect", uf::SpriteGlobalVisibilityEffect()});
    fixtures.push_back({"SpritePixelEffect", uf::SpritePixelEffect()});
    fixtures.push_back({"SpriteSingleEffect", uf::SpriteSingleEffect()});
    fixtures.push_back({"SpriteOrientEffect", uf::SpriteOrientEffect()});
    fixtures.push_back({"SpriteCompareEffect", uf::SpriteCompareEffect()});
    fixtures.push_back({"RibbonEffect", uf::RibbonEffect()});

    // Stage 4: model emitter children, events with an SPN model, a tree past the depth cap, a tree past the instance cap.
    mdx::Writer childWriter;
    {
        Fixture f{"ModelEmitterEffect", uf::ModelEmitterEffect(), {}};
        f.files["Effects\\Child.mdx"] = childWriter.write(uf::QuadEffect());
        f.files["Effects\\Drop.mdl"] = childWriter.write(uf::QuadEffect(), mdx::MDLXFormat::MDL);
        fixtures.push_back(std::move(f));
    }
    {
        // The MDX writer drops an event with no keys, so on disk FPTxStep keeps one past every clip: still never fires.
        Fixture f{"EventEffect", uf::EventEffect(), {}};
        for (mdx::EventObject& ev : f.model.eventObjects)
            if (ev.eventTrackTimes.empty())
                ev.eventTrackTimes = {3000};
        f.files["Splats\\SpawnData.slk"] = uf::SpawnDataSlk();
        f.files["Objects\\Spawnmodels\\Blood\\Blood.mdl"] = childWriter.write(uf::QuadEffect(), mdx::MDLXFormat::MDL);
        fixtures.push_back(std::move(f));
    }
    {
        // Root -> L1 -> L2 -> L3 -> L4: the L3 instances sit at depth 3 and spawn no L4.
        Fixture f{"ModelEmitterDeepEffect", uf::SpawnerEffect({"Deep\\L1.mdx"}), {}};
        f.files["Deep\\L1.mdx"] = childWriter.write(uf::SpawnerEffect({"Deep\\L2.mdx"}));
        f.files["Deep\\L2.mdx"] = childWriter.write(uf::SpawnerEffect({"Deep\\L3.mdx"}));
        f.files["Deep\\L3.mdx"] = childWriter.write(uf::SpawnerEffect({"Deep\\L4.mdx"}));
        f.files["Deep\\L4.mdx"] = childWriter.write(uf::QuadEffect());
        fixtures.push_back(std::move(f));
    }
    {
        // 400 a second for 0.9 s: about 360 alive, past the cap of 256 instances.
        Fixture f{"ModelEmitterCapEffect", uf::SpawnerEffect({"Cap\\Leaf.mdx"}), {}};
        f.model.particleEmitters[0].emissionRate = 400.0f;
        f.files["Cap\\Leaf.mdx"] = childWriter.write(uf::QuadEffect());
        fixtures.push_back(std::move(f));
    }

    const textures::Texture gradient = uf::GradientTexture();
    const textures::Texture cells = uf::CellsTexture();
    for (Fixture& fixture : fixtures) {
        INFO(fixture.name);
        const fs::path folder = fs::path(dir) / fixture.name;
        fs::create_directories(folder);

        // The model and its BLPs, where the MDX names them, for the viewer.
        Exported e(fixture.model);
        for (const auto& [path, bytes] : fixture.files) {
            e.provider.files[path] = bytes;
            std::string relative = path;
            std::replace(relative.begin(), relative.end(), '\\', '/');
            const fs::path file = folder / io::FsPathFromUtf8(relative);
            fs::create_directories(file.parent_path());
            std::ofstream(file, std::ios::binary).write(reinterpret_cast<const char*>(bytes.data()),
                                                        static_cast<std::streamsize>(bytes.size()));
        }
        for (const mdx::Texture& texture : fixture.model.textures) {
            if (texture.replaceableId != 0 || texture.fileName.empty())
                continue;
            const textures::Texture& image = texture.fileName == uf::kCellsTexture ? cells : gradient;
            e.provider.files[texture.fileName] = textures::png::Writer().write(image);
            std::string relative = texture.fileName;
            std::replace(relative.begin(), relative.end(), '\\', '/');
            const fs::path blp = folder / io::FsPathFromUtf8(relative);
            fs::create_directories(blp.parent_path());
            const std::vector<u8> bytes = textures::blp::Writer().write(image);
            REQUIRE_FALSE(bytes.empty());
            std::ofstream(blp, std::ios::binary).write(reinterpret_cast<const char*>(bytes.data()),
                                                       static_cast<std::streamsize>(bytes.size()));
        }
        mdx::Writer writer;
        REQUIRE(writer.write(io::PathToUtf8(folder / (std::string(fixture.name) + ".mdx")), fixture.model));

        // The viewer's way in: the MDX parser, then the adapter. The file must load
        // and keep the source model's nodes, geosets and cameras.
        {
            mdx::Parser parser;
            mdx::Model loaded = parser.parse(io::PathToUtf8(folder / (std::string(fixture.name) + ".mdx")));
            REQUIRE_FALSE(parser.lastParseFailed());
            const mdx::Model& src = fixture.model;
            const auto nodeCount = [](const mdx::Model& m) {
                return m.bones.size() + m.helpers.size() + m.attachments.size() + m.particleEmitters2.size() +
                       m.ribbonEmitters.size() + m.particleEmitters.size() + m.eventObjects.size();
            };
            CHECK(nodeCount(loaded) == nodeCount(src));
            CHECK(loaded.geosets.size() == src.geosets.size());
            CHECK(loaded.cameras.size() == src.cameras.size());
            io::MdxModelAdapter viewerAdapter(std::move(loaded));
            CHECK(viewerAdapter.GetCameraPresets().size() == src.cameras.size());
        }

        ExportSubject subject;
        subject.source = &e.adapter;
        subject.provider = &e.provider;
        subject.outPath = folder;
        subject.modelName = fixture.name;
        UnityExportOptions options;
        options.reference = true;
        options.legacy = true;
        const UnityExportResult result = ExportModelAsUnity(subject, options);
        INFO(result.error);
        REQUIRE(result.ok);

        const json::Value effectJson = ReadJson(folder / (std::string(fixture.name) + ".effect.json"));
        const std::string expected = json::Write(ExpectedJson(fixture.model, effectJson, options.unitScale));
        std::ofstream out(folder / "expected.json", std::ios::binary);
        out << expected;
        REQUIRE(out.good());
    }
}

TEST_CASE("every animated camera track is reported by name", "[unity]") {
    TempDir temp;
    mdx::Model model = uf::QuadEffect();
    const auto track = [] {
        return uf::FixtureTrack<f32>(mdx::InterpolationType::Linear, {0, 100}, {0.0f, 1.0f});
    };
    const auto make = [&](const char* name) {
        mdx::Camera camera;
        camera.name = name;
        camera.fieldOfView = 0.9f;
        return camera;
    };
    mdx::Camera vis = make("Vis");
    vis.visibilityTracks = track();
    mdx::Camera focus = make("Focus");
    focus.focusDistanceTracks = track();
    focus.fStopTracks = track();
    mdx::Camera lens = make("Lens");
    lens.focalLengthTracks = track();
    mdx::Camera still = make("Still");
    for (const mdx::Camera& c : {vis, focus, lens, still})
        model.cameras.push_back(c);
    Exported e(std::move(model));
    const UnityExportResult result = Export(e, temp.path);
    REQUIRE(result.ok);
    const auto has = [&](const std::string& line) {
        return std::find(result.report.begin(), result.report.end(), line) != result.report.end();
    };
    CHECK(has("camera Vis: animation not exported (visibility)"));
    CHECK(has("camera Focus: animation not exported (focus distance, f-stop)"));
    CHECK(has("camera Lens: animation not exported (focal length)"));
    CHECK(std::none_of(result.report.begin(), result.report.end(),
                       [](const std::string& line) { return line.find("Still") != std::string::npos; }));
}

TEST_CASE("cine cameras keep the adapter's vertical fov", "[unity]") {
    TempDir temp;
    mdx::Model model = uf::QuadEffect();
    mdx::Camera shot;
    shot.name = "CAM_Intro";
    shot.fieldOfView = 0.9f;
    mdx::Camera plain;
    plain.name = "Portrait";
    plain.fieldOfView = 0.9f;
    model.cameras = {plain, shot};
    Exported e(std::move(model));
    // A model with a CAM_ camera keeps those alone as cine cameras; the adapter decides which.
    const auto presets = e.adapter.GetCameraPresets();
    REQUIRE(presets.size() == 2);
    REQUIRE(presets[1].fovVertical > 0.0f);
    REQUIRE(presets[0].fovVertical == 0.0f);
    REQUIRE(Export(e, temp.path).ok);
    const json::Value doc = ReadJson(temp.path / "quad.effect.json");
    const json::Value& cameras = doc.arrayOf("cameras");
    REQUIRE(cameras.size() == 2);
    CHECK(cameras.at(0).find("fovVertical") == nullptr);
    REQUIRE(cameras.at(1).find("fovVertical") != nullptr);
    CHECK(cameras.at(1).f32Of("fovVertical") == presets[1].fovVertical);
    CHECK(cameras.at(1).f32Of("fovDiagonal") == 0.9f);

    // Without a CAM_ camera every camera is plain.
    mdx::Model none = uf::QuadEffect();
    none.cameras = {plain};
    Exported f(std::move(none));
    TempDir other;
    REQUIRE(Export(f, other.path).ok);
    CHECK(ReadJson(other.path / "quad.effect.json").arrayOf("cameras").at(0).find("fovVertical") == nullptr);
}

TEST_CASE("cli exports a unity package", "[unity]") {
    TempDir temp;
    const std::string out = io::PathToUtf8(temp.path / "pkg");
    const cli::ParseResult parsed = cli::Parse(std::vector<std::string>{
        "quad.mdx", "--export-unity", out, "--unity-scale", "0.5", "--unity-rot-tol", "0.2"});
    REQUIRE_FALSE(parsed.exitCode.has_value());
    CHECK(cli::SelectRunMode(parsed.options) == cli::RunMode::ExportUnity);
    const cli::ConvertOptions& convert = parsed.options.convert;
    CHECK(io::PathToUtf8(convert.unityPath) == out);
    CHECK(convert.unity.unitScale == 0.5f);
    CHECK(convert.unity.rotationToleranceDeg == 0.2f);

    // What the service hands the exporter: the CLI's folder and options.
    Exported e(uf::QuadEffect());
    ExportSubject subject;
    subject.source = &e.adapter;
    subject.provider = &e.provider;
    subject.outPath = convert.unityPath;
    subject.modelName = "quad";
    const UnityExportResult result = ExportModelAsUnity(subject, convert.unity);
    INFO(result.error);
    REQUIRE(result.ok);
    CHECK(ReadJson(convert.unityPath / "quad.effect.json").boolOf("temporary"));
    CHECK(fs::exists(convert.unityPath / "quad.fbx"));
}

namespace {

namespace particle = renderer::particle;

Vector3f Vec3Of(const json::Value& a) {
    REQUIRE(a.size() == 3);
    return {a.at(0).asF32(), a.at(1).asF32(), a.at(2).asF32()};
}

/// The static half of a `.effect.json` emitter, back into the struct the HLSL mirror reads.
UnityEmitter EmitterFromJson(const json::Value& e) {
    UnityEmitter out;
    out.name = e.stringOf("name");
    out.node = e.stringOf("node");
    out.blend = e.stringOf("blend");
    out.modelSpace = e.boolOf("modelSpace");
    out.squirt = e.boolOf("squirt");
    out.midTime = e.f32Of("midTime");
    out.lifeSpan = e.f32Of("lifeSpan");
    const json::Value& color = e.arrayOf("color");
    REQUIRE(color.size() == 3);
    for (usize k = 0; k < 3; ++k) {
        const json::Value& c = color.at(k);
        REQUIRE(c.size() == 4);
        out.color[k] = {c.at(0).asF32(), c.at(1).asF32(), c.at(2).asF32(), c.at(3).asF32()};
    }
    out.size = Vec3Of(e.arrayOf("size"));
    out.headLife = Vec3Of(e.arrayOf("headLife"));
    out.headDecay = Vec3Of(e.arrayOf("headDecay"));
    out.tailLife = Vec3Of(e.arrayOf("tailLife"));
    out.tailDecay = Vec3Of(e.arrayOf("tailDecay"));
    const json::Value* local = e.find("local");
    REQUIRE(local != nullptr);
    out.local.t = Vec3Of(local->arrayOf("t"));
    const json::Value& r = local->arrayOf("r");
    REQUIRE(r.size() == 4);
    out.local.r = Quaternion{r.at(0).asF32(), r.at(1).asF32(), r.at(2).asF32(), r.at(3).asF32()};
    out.local.s = Vec3Of(local->arrayOf("s"));
    return out;
}

/// Emitter @p i of the sprite fixture @p model exported, and the desc the renderer builds for it.
struct SpriteExport {
    json::Value doc;
    std::vector<std::shared_ptr<const particle::EmitterDesc>> descs;
    std::vector<std::string> report;
};

SpriteExport ExportSprite(const mdx::Model& model, const fs::path& folder, const UnityExportOptions& options = {}) {
    Exported e(model);
    e.provider.files["Textures\\Quad.blp"] = uf::SolidPng();
    const UnityExportResult result = Export(e, folder, options);
    INFO(result.error);
    REQUIRE(result.ok);
    SpriteExport out;
    out.doc = ReadJson(folder / "quad.effect.json");
    for (const ParticleEmitterConfig& cfg : e.adapter.GetParticleConfigs())
        out.descs.push_back(particle::DescFromWc3Config(cfg));
    out.report = result.report;
    return out;
}

/// 1000 ages across [0, 1), the mid key and its neighbours.
std::vector<f32> Ages(f32 midTime) {
    std::vector<f32> u;
    for (int k = 0; k < 1000; ++k)
        u.push_back(static_cast<f32>(k) / 1000.0f);
    for (const f32 t : {std::nextafter(midTime, 0.0f), midTime, std::nextafter(midTime, 1.0f)})
        if (t >= 0.0f && t < 1.0f)
            u.push_back(t);
    return u;
}

/// The parameter curve @p prop of clip @p clip of a `.effect.json` emitter, if written.
std::optional<UnityCurve> ParamCurve(const json::Value& clip, const char* prop) {
    const json::Value* keys = clip.find(prop);
    if (keys == nullptr)
        return std::nullopt;
    return CurveFromJson(*keys);
}

} // namespace

TEST_CASE("sprite blend maps through DescFromWc3Config", "[unity]") {
    TempDir temp;
    const mdx::Model model = uf::SpriteBlendEffect();
    const SpriteExport x = ExportSprite(model, temp.path);
    CHECK(x.doc.u32Of("schemaVersion") == 5);
    const json::Value& emitters = x.doc.arrayOf("spriteEmitters");
    REQUIRE(emitters.size() == 5);
    const char* const names[5] = {"Blend", "Additive", "Modulate", "Mod2X", "AlphaKey"};
    const auto nameOf = [](particle::FilterMode mode) -> std::string {
        switch (mode) {
        case particle::FilterMode::Blend:
            return "Blend";
        case particle::FilterMode::Additive:
            return "Additive";
        case particle::FilterMode::Modulate:
            return "Modulate";
        case particle::FilterMode::Modulate2X:
            return "Mod2X";
        case particle::FilterMode::AlphaKey:
            return "AlphaKey";
        default:
            return "?";
        }
    };
    for (usize i = 0; i < 5; ++i) {
        const json::Value& e = emitters.at(i);
        const particle::EmitterDesc& desc = *x.descs[i];
        INFO(e.stringOf("name"));
        CHECK(e.stringOf("blend") == names[i]);
        CHECK(e.stringOf("blend") == nameOf(desc.material.filterMode));
        CHECK(e.stringOf("node") == model.particleEmitters2[i].node.name);
        CHECK(e.boolOf("headOn") == desc.hasHead);
        CHECK(e.boolOf("tailOn") == desc.hasTail);
        CHECK(e.boolOf("sort") == desc.sortZ);
        CHECK(e.boolOf("modelSpace") == desc.modelSpace);
        CHECK(e.boolOf("xyQuad") == desc.xyQuads);
        CHECK(e.boolOf("lineEmitter") == (desc.longitude == 0.0f));
        CHECK(e.f32Of("longitude") == desc.longitude);
        CHECK(e.u32Of("rows") == desc.sheet.rows);
        CHECK(e.u32Of("cols") == desc.sheet.cols);
        CHECK(e.numberOf("texture") == desc.material.textureId);
        CHECK(e.f32Of("lifeSpan") == desc.lifeSpan);
        CHECK(e.f32Of("tailLength") == desc.tailLength);
        CHECK(e.u32Of("tier") == 128);
        CHECK(e.stringOf("template") ==
              std::string("Sprite_") + names[i] + (desc.modelSpace ? "_Local_" : "_World_") + "128");
    }
    CHECK(emitters.at(1).boolOf("tailOn"));
    CHECK_FALSE(emitters.at(1).boolOf("headOn"));
    CHECK(emitters.at(3).boolOf("lineEmitter"));
    CHECK(emitters.at(4).stringOf("template") == "Sprite_AlphaKey_Local_128");
}

namespace {

/// The exported lifetime colour, alpha and size of every emitter of @p model against ParticleCurve.
void CheckLifetimes(const mdx::Model& model) {
    TempDir temp;
    const SpriteExport x = ExportSprite(model, temp.path);
    const f32 unitScale = UnityExportOptions{}.unitScale;
    const json::Value& emitters = x.doc.arrayOf("spriteEmitters");
    for (usize i = 0; i < emitters.size(); ++i) {
        const UnityEmitter e = EmitterFromJson(emitters.at(i));
        const particle::LifetimeCurves& curves = x.descs[i]->curves;
        INFO(e.name << " midTime " << e.midTime);
        usize colourMisses = 0, sizeMisses = 0;
        for (const f32 u : Ages(e.midTime)) {
            const Vector3f rgb = curves.color.Evaluate(u);
            const particle::ImVector want =
                particle::ImVector::FromUnitFloat(rgb.x, rgb.y, rgb.z, curves.alpha.Evaluate(u));
            const Vector4f c = uf::SpriteLifetime(e, u);
            const particle::ImVector got = particle::ImVector::FromUnitFloat(c.x, c.y, c.z, c.w);
            const auto off = [](u8 a, u8 b) { return std::abs(static_cast<int>(a) - static_cast<int>(b)) > 1; };
            if (off(got.r, want.r) || off(got.g, want.g) || off(got.b, want.b) || off(got.a, want.a))
                ++colourMisses;
            const f32 size = curves.size.Evaluate(u).x * 2.0f * unitScale;
            if (std::abs(uf::SpriteSize(e, u) - size) > 1e-5f)
                ++sizeMisses;
        }
        CHECK(colourMisses == 0);
        CHECK(sizeMisses == 0);
    }
}

/// The exported head and tail cells of every emitter of @p model against CellAnimTrack.
void CheckCells(const mdx::Model& model) {
    TempDir temp;
    const SpriteExport x = ExportSprite(model, temp.path);
    const json::Value& emitters = x.doc.arrayOf("spriteEmitters");
    for (usize i = 0; i < emitters.size(); ++i) {
        const UnityEmitter e = EmitterFromJson(emitters.at(i));
        const particle::LifetimeCurves& curves = x.descs[i]->curves;
        INFO(e.name << " midTime " << e.midTime);
        usize misses = 0;
        for (const f32 u : Ages(e.midTime)) {
            if (uf::SpriteCell(e.headLife, e.headDecay, e.midTime, u) != curves.headCells.Evaluate(u))
                ++misses;
            if (uf::SpriteCell(e.tailLife, e.tailDecay, e.midTime, u) != curves.tailCells.Evaluate(u))
                ++misses;
        }
        CHECK(misses == 0);
    }
}

/// SpriteBlendEffect with a middle-key time before 0 and past 1, which MDX allows.
mdx::Model MidTimeOutOfRange() {
    mdx::Model model = uf::SpriteBlendEffect();
    model.particleEmitters2[0].time = -0.25f;
    model.particleEmitters2[1].time = 1.5f;
    return model;
}

} // namespace

TEST_CASE("sprite lifetime curves match ParticleCurve", "[unity]") {
    CheckLifetimes(uf::SpriteBlendEffect());
}

TEST_CASE("sprite lifetime curves match ParticleCurve with midTime outside [0, 1]", "[unity]") {
    CheckLifetimes(MidTimeOutOfRange());
}

TEST_CASE("sprite cells match CellAnimTrack with midTime outside [0, 1]", "[unity]") {
    CheckCells(MidTimeOutOfRange());
}

TEST_CASE("sprite cells match CellAnimTrack", "[unity]") {
    TempDir temp;
    const SpriteExport x = ExportSprite(uf::SpriteBlendEffect(), temp.path);
    const json::Value& emitters = x.doc.arrayOf("spriteEmitters");
    // Repeat 1 and 3, ascending and descending (end < start).
    const UnityEmitter key = EmitterFromJson(emitters.at(4));
    CHECK(key.headLife.x == 3.0f);
    CHECK(key.headLife.y == 0.0f);
    CHECK(key.headLife.z == 3.0f);
    CHECK(key.headDecay.z == 3.0f);
    CheckCells(uf::SpriteBlendEffect());
}

TEST_CASE("sprite param curves match Evaluate", "[unity]") {
    TempDir temp;
    const mdx::Model model = uf::SpriteAnimatedEffect();
    const SpriteExport x = ExportSprite(model, temp.path);
    const f32 unitScale = UnityExportOptions{}.unitScale;
    const json::Value& emitters = x.doc.arrayOf("spriteEmitters");
    REQUIRE(emitters.size() == 2);
    io::MdxModelAdapter adapter{uf::SpriteAnimatedEffect()};
    using State = renderer::model::FrameState::ParticleFrameState;
    struct Param {
        const char* prop;
        f32 (*read)(const State&, f32 unitScale);
    };
    const Param params[] = {
        {"rate", [](const State& s, f32) { return s.emissionRate; }},
        {"speed", [](const State& s, f32 k) { return s.speed * k; }},
        {"variation", [](const State& s, f32) { return s.variation; }},
        {"latitude", [](const State& s, f32) { return s.coneAngle; }},
        {"gravity", [](const State& s, f32 k) { return s.gravity * k; }},
        {"width", [](const State& s, f32 k) { return s.width * k; }},
        {"length", [](const State& s, f32 k) { return s.length * k; }},
        {"visible", [](const State& s, f32) { return s.visibility > 0.0f ? 1.0f : 0.0f; }},
    };
    for (usize q = 0; q < model.sequences.size(); ++q) {
        const SeqWindow w{static_cast<i32>(model.sequences[q].intervalStart),
                          static_cast<i32>(model.sequences[q].intervalEnd)};
        std::vector<i32> times;
        std::vector<std::vector<State>> states;
        for (i32 ms = w.startMs; ms <= w.endMs; ++ms) {
            ClipRef ref{static_cast<i32>(q), ms};
            times.push_back(ms);
            states.push_back(adapter.Evaluate(PoseRequest::OneClip(ref)).particleStates);
        }
        for (usize i = 0; i < emitters.size(); ++i) {
            const json::Value& clip = emitters.at(i).arrayOf("sequences").at(q);
            const bool rateOnGlobal = model.particleEmitters2[i].emissionRateTracks.globalSequenceId == 0;
            for (const Param& p : params) {
                INFO(model.sequences[q].name << " " << emitters.at(i).stringOf("name") << " " << p.prop);
                const std::optional<UnityCurve> curve = ParamCurve(clip, p.prop);
                REQUIRE(curve.has_value());
                if (rateOnGlobal && std::string(p.prop) == "rate") {
                    // The global sequence plays it; the sequence holds one key.
                    CHECK(curve->size() == 1);
                    continue;
                }
                const bool exact = std::string(p.prop) == "visible";
                const auto tolerance = [exact](f32 v) { return exact ? 0.0f : RelativeTolerance(v); };
                CheckCurve(*curve, w, times,
                           [&](i32 ms) { return p.read(states[static_cast<usize>(ms - w.startMs)][i], unitScale); },
                           tolerance);
            }
        }
    }

    // Drift's rate on global sequence 0, against the adapter driven by the global clock.
    const json::Value& globals = emitters.at(1).arrayOf("globalSequences");
    REQUIRE(globals.size() == 1);
    const std::optional<UnityCurve> rate = ParamCurve(globals.at(0), "rate");
    REQUIRE(rate.has_value());
    CHECK_FALSE(ParamCurve(globals.at(0), "speed").has_value());
    CHECK_FALSE(ParamCurve(emitters.at(0).arrayOf("globalSequences").at(0), "rate").has_value());
    const SeqWindow gw{0, 700};
    std::vector<i32> gtimes;
    for (i32 ms = 0; ms <= 700; ++ms)
        gtimes.push_back(ms);
    CheckCurve(*rate, gw, gtimes,
               [&](i32 ms) {
                   ClipRef ref{0, 0};
                   PoseRequest request = PoseRequest::OneClip(ref);
                   request.globalTimeMs = ms;
                   request.holdGlobalEnd = true;
                   return adapter.Evaluate(request).particleStates[1].emissionRate;
               },
               RelativeTolerance);
}

TEST_CASE("visibility includes the bone-ancestor gate", "[unity]") {
    TempDir temp;
    const mdx::Model model = uf::SpriteAnimatedEffect();
    const SpriteExport x = ExportSprite(model, temp.path);
    // Drift has no visibility track: only geoset 0's alpha, through bone Gate, hides it.
    REQUIRE_FALSE(model.particleEmitters2[1].visibilityTracks.isUsed);
    const json::Value& stand = x.doc.arrayOf("spriteEmitters").at(1).arrayOf("sequences").at(1);
    const std::optional<UnityCurve> visible = ParamCurve(stand, "visible");
    REQUIRE(visible.has_value());
    const SeqWindow w{333, 1333};
    const std::vector<std::pair<i32, f32>> expected{{333, 1}, {699, 1}, {700, 0}, {899, 0}, {900, 1}, {1333, 1}};
    for (const auto& [ms, want] : expected)
        CHECK(uf::EvalUnityCurve(*visible, ClipTime(w, ms)) == want);
}

TEST_CASE("sprite local transform is Pre2Frame", "[unity]") {
    TempDir temp;
    const mdx::Model model = uf::SpriteAnimatedEffect();
    const SpriteExport x = ExportSprite(model, temp.path);
    const UnitySpace space{UnityExportOptions{}.unitScale};
    io::MdxModelAdapter adapter{uf::SpriteAnimatedEffect()};
    const json::Value& emitters = x.doc.arrayOf("spriteEmitters");
    const auto fromUnity = [&](const Vector3f& u) {
        return Vector3f{u.z / space.unitScale, -u.x / space.unitScale, u.y / space.unitScale};
    };
    usize misses = 0;
    for (usize i = 0; i < emitters.size(); ++i) {
        const UnityTrs local = EmitterFromJson(emitters.at(i)).local;
        const i32 nodeIdx =
            adapter.Hierarchy().ObjectIdToNodeIndex(static_cast<i32>(model.particleEmitters2[i].node.objectId));
        REQUIRE(nodeIdx >= 0);
        const Vector3f pivot = adapter.Hierarchy().Nodes()[static_cast<usize>(nodeIdx)].pivot;
        for (usize q = 0; q < model.sequences.size(); ++q)
            for (const i32 ms : {0, 200, 400, 700, 1000, 1333, 1700, 2000}) {
                if (ms < static_cast<i32>(model.sequences[q].intervalStart) ||
                    ms > static_cast<i32>(model.sequences[q].intervalEnd))
                    continue;
                ClipRef ref{static_cast<i32>(q), ms};
                const renderer::model::FrameState fs = adapter.Evaluate(PoseRequest::OneClip(ref));
                // The Unity node stands where the renderer puts the node: its pivot, then its world.
                const Matrix44f node =
                    Matrix44f::translation(pivot) * fs.boneWorldMatrices[static_cast<usize>(nodeIdx)];
                for (const Vector3f p :
                     {Vector3f{0, 0, 0}, Vector3f{50, 0, 0}, Vector3f{0, 50, 0}, Vector3f{0, 0, 50}}) {
                    const Vector3f want = ToUnityPosition(space, transform_point(p, fs.particleStates[i].transform));
                    const Vector3f e = ToUnityPosition(space, p);
                    const Vector3f inNode =
                        local.t + Rotate(local.r, Vector3f{local.s.x * e.x, local.s.y * e.y, local.s.z * e.z});
                    const Vector3f got = ToUnityPosition(space, transform_point(fromUnity(inNode), node));
                    if (std::abs(got.x - want.x) > 1e-5f || std::abs(got.y - want.y) > 1e-5f ||
                        std::abs(got.z - want.z) > 1e-5f)
                        ++misses;
                }
            }
    }
    CHECK(misses == 0);
}

TEST_CASE("sprite squirt rate holds each key", "[unity]") {
    TempDir temp;
    const mdx::Model model = uf::SpriteSquirtEffect();
    const SpriteExport x = ExportSprite(model, temp.path);
    const json::Value& e = x.doc.arrayOf("spriteEmitters").at(0);
    CHECK(e.boolOf("squirt"));
    const std::optional<UnityCurve> rate = ParamCurve(e.arrayOf("sequences").at(1), "rate");
    REQUIRE(rate.has_value());
    const SeqWindow w{333, 1333};
    // Linear keys 12 at 500 and 0 at 700: the renderer reads 12 until 700.
    CHECK(uf::EvalUnityCurve(*rate, ClipTime(w, 600)) == 12.0f);
    CHECK(uf::EvalUnityCurve(*rate, ClipTime(w, 700)) == 0.0f);
    CHECK(uf::EvalUnityCurve(*rate, ClipTime(w, 1200)) == 8.0f);
    io::MdxModelAdapter adapter{uf::SpriteSquirtEffect()};
    std::vector<i32> times;
    for (i32 ms = w.startMs; ms <= w.endMs; ++ms)
        times.push_back(ms);
    CheckCurve(*rate, w, times,
               [&](i32 ms) {
                   ClipRef ref{1, ms};
                   return adapter.Evaluate(PoseRequest::OneClip(ref)).particleStates[0].emissionRate;
               },
               [](f32) { return 0.0f; });
}

TEST_CASE("squirt bursts over the viewer's pool are reported", "[unity]") {
    const auto poolLines = [](const SpriteExport& x) {
        std::vector<std::string> lines;
        for (const std::string& line : x.report)
            if (line.find("particle pool") != std::string::npos)
                lines.push_back(line);
        return lines;
    };
    // Stand bursts 12, 8, then 12 again while the first lives (1.2 s): 32 alive, the pool
    // at rate 12 holds 16.
    TempDir capped;
    CHECK(poolLines(ExportSprite(uf::SpriteSquirtEffect(), capped.path)) ==
          std::vector<std::string>{"emitter Burst: squirt bursts keep 32 alive, over the viewer's "
                                   "particle pool of 16: Unity emits every "
                                   "burst in full"});

    // One burst of 12 a loop, each gone (0.9 s) before the next: the pool holds 12.
    using I = mdx::InterpolationType;
    mdx::Model single = uf::SpriteSquirtEffect();
    single.particleEmitters2[0].emissionRateTracks =
        uf::FixtureTrack<f32>(I::Linear, {333, 500, 700}, {0, 12, 0});
    single.particleEmitters2[0].lifespan = 0.9f;
    TempDir uncapped;
    CHECK(poolLines(ExportSprite(single, uncapped.path)).empty());
}

TEST_CASE("unsorted blend emitters are reported as sorted in Unity", "[unity]") {
    TempDir temp;
    const SpriteExport x = ExportSprite(uf::SpriteBlendEffect(), temp.path);
    std::vector<std::string> lines;
    for (const std::string& line : x.report)
        if (line.rfind("emitter ", 0) == 0 && line.find("gamma") == std::string::npos)
            lines.push_back(line);
    // Blend is the one unsorted Blend emitter; Mod2X is sorted, the rest are not Blend.
    CHECK(lines == std::vector<std::string>{"emitter Blend: sorted by distance in Unity, unsorted in Warcraft III"});
    TempDir other;
    const SpriteExport animated = ExportSprite(uf::SpriteAnimatedEffect(), other.path);
    for (const std::string& line : animated.report)
        CHECK((line.rfind("emitter ", 0) != 0 || line.find(": gamma blend") != std::string::npos));
}

TEST_CASE("capacity tier holds the live particles", "[unity]") {
    UnityEmitter e;
    e.lifeSpan = 1.0f;
    e.sequences.push_back({});
    e.sequences[0].rate = {UnityKey{0, 100, 0, 0}};
    CHECK(CapacityTier(CapacityNeed(e, 0)) == 128);
    e.lifeSpan = 2.0f;
    CHECK(CapacityTier(CapacityNeed(e, 0)) == 512);
    e.sequences[0].rate.push_back(UnityKey{1, 800, 0, 0});
    CHECK(CapacityTier(CapacityNeed(e, 0)) == 2048);
    e.sequences[0].rate.push_back(UnityKey{2, 1000, 0, 0});
    CHECK(CapacityTier(CapacityNeed(e, 0)) == 8192);
    e.sequences[0].rate.pop_back();
    e.globalSequences.push_back({});
    e.globalSequences[0].rate = {UnityKey{0, 20000, 0, 0}};
    CHECK(CapacityTier(CapacityNeed(e, 0)) == 8192);
    // A squirt emitter adds a burst of (int)rate: 1.15 * (120.9 * 5 + 120) = 833.
    UnityEmitter burst;
    burst.squirt = true;
    burst.lifeSpan = 5.0f;
    burst.sequences.push_back({});
    burst.sequences[0].rate = {UnityKey{0, 120.9f, 0, 0}};
    CHECK(CapacityTier(CapacityNeed(burst, 0)) == 2048);
    burst.lifeSpan = 0.5f;
    CHECK(CapacityTier(CapacityNeed(burst, 0)) == 512);
    // A simulated peak above what the rate keeps alive raises the tier: 1.15 * 2000 = 2300.
    CHECK(CapacityTier(CapacityNeed(burst, 2000)) == 8192);
    burst.lifeSpan = 5.0f;
    burst.modelSpace = true;
    burst.blend = "Additive";
    burst.tier = CapacityTier(CapacityNeed(burst, 0));
    CHECK(EmitterTemplate(burst) == "Sprite_Additive_Local_2048");
}

TEST_CASE("visibility on a global sequence runs on its clock", "[unity]") {
    TempDir temp;
    const mdx::Model model = uf::SpriteGlobalVisibilityEffect();
    // Stand starts at 333: on the clip clock the global sequences would start mid-loop.
    REQUIRE(model.sequences[1].intervalStart % model.globalSequences[0] != 0);
    REQUIRE(model.sequences[1].intervalStart % model.globalSequences[1] != 0);
    const SpriteExport x = ExportSprite(model, temp.path);
    const json::Value& emitters = x.doc.arrayOf("spriteEmitters");
    REQUIRE(emitters.size() == 3);
    io::MdxModelAdapter adapter{uf::SpriteGlobalVisibilityEffect()};
    // Blink's visibility track is on global sequence 0; Flicker's gate is on 1.
    const std::pair<usize, u32> onGlobal[] = {{0, 0}, {1, 1}};
    for (const auto& [i, k] : onGlobal) {
        INFO(emitters.at(i).stringOf("name"));
        const json::Value& globals = emitters.at(i).arrayOf("globalSequences");
        REQUIRE(globals.size() == 2);
        CHECK_FALSE(ParamCurve(globals.at(1 - k), "visible").has_value());
        const std::optional<UnityCurve> visible = ParamCurve(globals.at(k), "visible");
        REQUIRE(visible.has_value());
        CHECK(visible->size() > 1);
        const i32 dur = static_cast<i32>(model.globalSequences[k]);
        std::vector<i32> times;
        for (i32 ms = 0; ms <= dur; ++ms)
            times.push_back(ms);
        CheckCurve(*visible, SeqWindow{0, dur}, times,
                   [&](i32 ms) {
                       ClipRef ref{0, 0};
                       PoseRequest request = PoseRequest::OneClip(ref);
                       request.globalTimeMs = ms;
                       request.holdGlobalEnd = true;
                       return adapter.Evaluate(request).particleStates[i].visibility > 0.0f ? 1.0f : 0.0f;
                   },
                   [](f32) { return 0.0f; });
        // Each sequence holds the global sequence's start.
        for (usize q = 0; q < model.sequences.size(); ++q) {
            const std::optional<UnityCurve> held = ParamCurve(emitters.at(i).arrayOf("sequences").at(q), "visible");
            REQUIRE(held.has_value());
            CHECK(held->size() == 1);
            CHECK(held->front().value == 1.0f);
        }
    }

    // Mixed: its visibility on global sequence 0, its gate on 1; baked per sequence and reported.
    const json::Value& mixed = emitters.at(2);
    CHECK_FALSE(ParamCurve(mixed.arrayOf("globalSequences").at(0), "visible").has_value());
    CHECK_FALSE(ParamCurve(mixed.arrayOf("globalSequences").at(1), "visible").has_value());
    const std::optional<UnityCurve> stand = ParamCurve(mixed.arrayOf("sequences").at(1), "visible");
    REQUIRE(stand.has_value());
    CHECK(stand->size() > 1);
    std::vector<std::string> lines;
    for (const std::string& line : x.report)
        if (line.find("clock") != std::string::npos)
            lines.push_back(line);
    CHECK(lines ==
          std::vector<std::string>{
              "emitter Mixed: visibility runs on more than one clock, approximated on the sequence clock"});
}

// ---- reference, tiers and budget -------------------------------------------

namespace {

/// The renderer's emitter `i` of @p adapter, seeded as the reference seeds run 0.
std::unique_ptr<particle::Emitter2> ReferenceEmitter(io::MdxModelAdapter& adapter, usize i) {
    const std::vector<ParticleEmitterConfig> configs = adapter.GetParticleConfigs();
    return particle::EmitterFactory::Create(particle::DescFromWc3Config(configs[i]), {},
                                            particle::MixSeed(particle::MixSeed(0x1234567u, 0u), static_cast<u32>(i)));
}

/// How many 1/60 s steps the reference runs sequence @p q: two loops, or the
/// sequence and @p life seconds held at its end.
u32 ReferenceSteps(const mdx::Sequence& seq, f32 life) {
    const i32 len = static_cast<i32>(seq.intervalEnd) - static_cast<i32>(seq.intervalStart);
    const bool loop = !mdx::hasFlag(seq.flags, mdx::Sequence::Flag::NonLooping) && len > 0;
    const i32 ms = loop ? 2 * len : len + static_cast<i32>(std::lround(life * 1000.0f));
    return static_cast<u32>((ms * 60 + 999) / 1000);
}

ReferenceSet SimulateOne(io::MdxModelAdapter& adapter, std::vector<UnityEmitter>& emitters) {
    const UnitySpace space{1.0f / 128.0f};
    UnityReport report;
    emitters = BuildEmitters(adapter, UnityNodeTable{}, space, report);
    return SimulateReference(adapter, emitters, space, 1);
}

std::vector<std::string> LinesStartingWith(const std::vector<std::string>& report, const std::string& prefix) {
    std::vector<std::string> out;
    for (const std::string& line : report)
        if (line.rfind(prefix, 0) == 0)
            out.push_back(line);
    return out;
}

} // namespace

TEST_CASE("reference alive count equals a hand-driven Emitter2", "[unity]") {
    // As the viewer: the clock moves first, so step k evaluates (k+1)/60 s and is labelled so.
    for (const mdx::Model& source : {uf::SpriteBlendEffect(), uf::SpriteAnimatedEffect()}) {
        io::MdxModelAdapter adapter{source};
        std::vector<UnityEmitter> emitters;
        const ReferenceSet ref = SimulateOne(adapter, emitters);
        const mdx::Model& model = adapter.SourceModel();
        REQUIRE(ref.seeds == 1);
        REQUIRE(ref.sequences.size() == model.sequences.size());
        std::vector<u32> peaks(emitters.size(), 0);
        for (u32 q = 0; q < model.sequences.size(); ++q) {
            const mdx::Sequence& seq = model.sequences[q];
            INFO(seq.name);
            const i32 start = static_cast<i32>(seq.intervalStart);
            const i32 len = static_cast<i32>(seq.intervalEnd) - start;
            const bool loop = !mdx::hasFlag(seq.flags, mdx::Sequence::Flag::NonLooping);
            const u32 steps = ReferenceSteps(seq, 1.2f);
            REQUIRE(ref.sequences[q].emitters.size() == emitters.size());
            for (usize i = 0; i < emitters.size(); ++i) {
                INFO(emitters[i].name);
                // One emitter alone in its own service: the reference's emitters must not touch each other.
                particle::ParticleService service;
                std::unique_ptr<particle::Emitter2> owned = ReferenceEmitter(adapter, i);
                particle::Emitter2* em = owned.get();
                service.AddEmitter(1, 0, std::move(owned));
                particle::SquirtEdgeState edge;
                const EmitterReference& r = ref.sequences[q].emitters[i];
                REQUIRE(r.aliveMean.size() == steps);
                u32 peak = 0;
                for (u32 k = 0; k < steps; ++k) {
                    const i32 elapsed = static_cast<i32>(std::lround((k + 1) * 1000.0 / 60.0));
                    const ClipRef clip{static_cast<i32>(q), loop ? start + elapsed % len : start + std::min(elapsed, len)};
                    PoseRequest request = PoseRequest::OneClip(clip);
                    request.globalTimeMs = elapsed;
                    const auto ps = adapter.Evaluate(request).particleStates[i];
                    em->ApplyState(ps);
                    if (ps.squirting && particle::SquirtEdge(ps.emissionRate, edge))
                        em->SetSquirtPending(true);
                    service.Simulate(1.0f / 60.0f);
                    const u32 alive = static_cast<u32>(em->TotalAlive());
                    peak = std::max(peak, alive);
                    CHECK(r.aliveMean[k] == static_cast<f32>(alive));
                    CHECK(r.aliveMin[k] == r.aliveMean[k]);
                    CHECK(r.aliveMax[k] == r.aliveMean[k]);
                    if (k % kReferenceSampleEvery == 0) {
                        const ReferenceSample& sample = r.samples[k / kReferenceSampleEvery];
                        CHECK(sample.time == Approx(static_cast<f32>(k + 1) / 60.0f));
                        CHECK(sample.count == alive);
                    }
                }
                CHECK(r.peak == peak);
                peaks[i] = std::max(peaks[i], peak);
            }
        }
        // Some clip lets every emitter emit (SpriteAnimatedEffect's Spray emits nothing in Birth).
        for (const u32 peak : peaks)
            CHECK(peak > 0);
    }
}

TEST_CASE("reference squirt times follow the rate track", "[unity]") {
    io::MdxModelAdapter adapter{uf::SpriteSquirtEffect()};
    std::vector<UnityEmitter> emitters;
    const ReferenceSet ref = SimulateOne(adapter, emitters);
    const mdx::Model& model = adapter.SourceModel();
    REQUIRE(ref.sequences.size() == 3);
    // Stand (333..1333), run twice. A squirt emitter's rate holds each key, so
    // it leaves 0 at 500 and at 1000; the seam (8 -> 0) is no edge, and the
    // second loop bursts again at 500.
    const std::vector<f32>& stand = ref.sequences[1].emitters[0].squirtTimes;
    REQUIRE(stand.size() == 4);
    const f32 expected[] = {0.167f, 0.667f, 1.167f, 1.667f};
    for (usize n = 0; n < 4; ++n)
        CHECK(stand[n] == Approx(expected[n]).margin(1e-3));
    // Every sequence: a burst at each upward crossing of the rate, and at the
    // start (SetDesc arms that one), whenever (int)rate gives particles.
    for (u32 q = 0; q < model.sequences.size(); ++q) {
        const mdx::Sequence& seq = model.sequences[q];
        INFO(seq.name);
        const i32 start = static_cast<i32>(seq.intervalStart);
        const i32 len = static_cast<i32>(seq.intervalEnd) - start;
        const bool loop = !mdx::hasFlag(seq.flags, mdx::Sequence::Flag::NonLooping);
        std::vector<f32> bursts;
        f32 last = 0.0f;
        for (u32 k = 0; k < ReferenceSteps(seq, 1.2f); ++k) {
            const i32 elapsed = static_cast<i32>(std::lround((k + 1) * 1000.0 / 60.0));
            const ClipRef clip{static_cast<i32>(q), loop ? start + elapsed % len : start + std::min(elapsed, len)};
            const f32 rate = adapter.Evaluate(PoseRequest::OneClip(clip)).particleStates[0].emissionRate;
            const bool edge = k > 0 && rate > 0.02f && last <= 0.02f;
            if ((k == 0 || edge) && static_cast<i32>(rate) >= 1)
                bursts.push_back(static_cast<f32>(k + 1) / 60.0f);
            last = rate;
        }
        const std::vector<f32>& times = ref.sequences[q].emitters[0].squirtTimes;
        REQUIRE(times.size() == bursts.size());
        for (usize n = 0; n < bursts.size(); ++n)
            CHECK(times[n] == Approx(bursts[n]));
    }
}

TEST_CASE("tier covers the peak", "[unity]") {
    for (const mdx::Model& model : {uf::SpriteBlendEffect(), uf::SpriteAnimatedEffect(), uf::SpriteSquirtEffect()}) {
        TempDir temp;
        const SpriteExport x = ExportSprite(model, temp.path);
        const json::Value& emitters = x.doc.arrayOf("spriteEmitters");
        const json::Value* budget = x.doc.find("budget");
        REQUIRE(budget != nullptr);
        const json::Value& peaks = budget->arrayOf("emitters");
        REQUIRE(peaks.size() == emitters.size());
        for (usize i = 0; i < emitters.size(); ++i) {
            const json::Value& e = emitters.at(i);
            INFO(e.stringOf("name"));
            const u32 peak = peaks.at(i).u32Of("peak");
            const u32 tier = e.u32Of("tier");
            CHECK(peak > 0);
            CHECK(peaks.at(i).u32Of("tier") == tier);
            CHECK(static_cast<f32>(tier) >= 1.15f * static_cast<f32>(peak));
            const std::string suffix = "_" + std::to_string(tier);
            const std::string name = e.stringOf("template");
            CHECK(name.compare(name.size() - suffix.size(), suffix.size(), suffix) == 0);
        }
    }
    // The peak, not the rate alone, decides when it is the larger: 1.15 * 300 = 345.
    std::vector<UnityEmitter> emitters(1);
    emitters[0].name = "Peak";
    emitters[0].lifeSpan = 1.0f;
    emitters[0].sequences.push_back({});
    emitters[0].sequences[0].rate = {UnityKey{0, 100, 0, 0}};
    ReferenceSet ref;
    ref.seeds = 1;
    ref.peak = {300};
    UnityReport report;
    AssignTiers(emitters, ref, report);
    CHECK(emitters[0].tier == 512);
    CHECK(report.Lines().empty());
}

TEST_CASE("sprite compare fixture holds what the frame comparison needs", "[unity]") {
    TempDir temp;
    const mdx::Model model = uf::SpriteCompareEffect();
    const SpriteExport x = ExportSprite(model, temp.path);
    REQUIRE(x.doc.arrayOf("cameras").size() == 1);
    const json::Value& emitters = x.doc.arrayOf("spriteEmitters");
    REQUIRE(emitters.size() == 2);
    const json::Value& smoke = emitters.at(0);
    const json::Value& glow = emitters.at(1);
    CHECK(smoke.stringOf("node") == "Smoke");
    CHECK(smoke.stringOf("blend") == "Blend");
    CHECK(smoke.boolOf("headOn"));
    CHECK_FALSE(smoke.boolOf("tailOn"));
    CHECK(smoke.boolOf("modelSpace"));
    CHECK(glow.stringOf("blend") == "Additive");
    CHECK(glow.boolOf("headOn"));
    CHECK(glow.boolOf("tailOn"));
    CHECK_FALSE(glow.boolOf("modelSpace"));
    for (const json::Value* e : {&smoke, &glow}) {
        CHECK(e->u32Of("rows") == 2);
        CHECK(e->u32Of("cols") == 2);
    }
    // Both hang off the moving bone; the quad sits behind the camera.
    CHECK(model.particleEmitters2[0].node.parentId == 1);
    CHECK(model.particleEmitters2[1].node.parentId == 1);
    for (const Vector3f& v : model.geosets[0].vertexPositions)
        CHECK(v.y < model.cameras[0].position.y);
}

TEST_CASE("capacity above the top tier warns and clamps", "[unity]") {
    TempDir temp;
    const SpriteExport x = ExportSprite(uf::SpriteFloodEffect(), temp.path);
    const json::Value& e = x.doc.arrayOf("spriteEmitters").at(0);
    CHECK(e.u32Of("tier") == 8192);
    CHECK(e.stringOf("template") == "Sprite_Blend_World_8192");
    std::vector<std::string> lines;
    for (const std::string& line : LinesStartingWith(x.report, "emitter Flood: "))
        if (line.find("tier") != std::string::npos)
            lines.push_back(line);
    REQUIRE(lines.size() == 1);
    CHECK(lines[0].find("above the largest tier (8192)") != std::string::npos);
}

TEST_CASE("shared sprite buffers use simultaneous peaks and split incompatible or oversized groups", "[unity]") {
    std::vector<UnityEmitter> sources(8);
    for (auto& e : sources) {
        e.texture = 0;
        e.lifeSpan = 1.0f;
        e.blend = "Additive";
    }
    sources[1].texture = 1;
    sources[2].headOn = false;
    sources[2].tailOn = true;
    sources[5].priorityPlane = 1;
    const std::vector<u32> peak = {18, 6, 30, 30, 18, 2, 7100, 7100};
    ReferenceSet ref;
    ref.peak = peak;
    auto& clip = ref.sequences.emplace_back();
    for (u32 n : peak)
        clip.emitters.emplace_back().aliveSeedZero = {n, 0};
    clip.emitters[2].aliveSeedZero = {0, 30};
    ref.totalPeak = 14274;
    UnityReport report;
    json::Value doc = json::Value::object();
    ReportBudget(sources, ref, {}, report, doc);
    const auto& budget = *doc.find("budget");
    const auto& groups = budget.arrayOf("groups");
    REQUIRE(groups.size() == 5);
    const auto& shared = groups.at(0);
    CHECK(shared.arrayOf("sources").size() == 4);
    CHECK(shared.u32Of("peak") == 66);
    CHECK(shared.u32Of("capacity") == 128);
    CHECK(shared.u32Of("outputs") == 2);
    CHECK(budget.u32Of("outputs") == 6);
    CHECK(groups.at(3).arrayOf("sources").size() == 1);
    CHECK(groups.at(4).arrayOf("sources").size() == 1);
}

TEST_CASE("budget lines and thresholds", "[unity]") {
    // SpriteBlendEffect: five systems, head + tail counted apart (Modulate draws both).
    TempDir temp;
    const SpriteExport x = ExportSprite(uf::SpriteBlendEffect(), temp.path);
    const json::Value* budget = x.doc.find("budget");
    REQUIRE(budget != nullptr);
    CHECK(budget->u32Of("systems") == 5);
    CHECK(budget->u32Of("outputs") == 6);
    const json::Value& emitters = budget->arrayOf("emitters");
    REQUIRE(emitters.size() == 5);
    u32 sum = 0, top = 0;
    for (usize i = 0; i < emitters.size(); ++i) {
        sum += emitters.at(i).u32Of("peak");
        top = std::max(top, emitters.at(i).u32Of("peak"));
    }
    const u32 total = budget->u32Of("peak");
    CHECK(total <= sum);
    CHECK(total >= top);
    // One 4x4 texture, shared by every emitter, at 4 bytes a texel.
    CHECK(budget->u32Of("textureBytes") == 64);
    const json::Value& tiers = budget->arrayOf("tiers");
    REQUIRE(tiers.size() == 1);
    CHECK(tiers.at(0).u32Of("tier") == 128);
    CHECK(tiers.at(0).u32Of("count") == 5);
    const std::vector<std::string> lines = LinesStartingWith(x.report, "budget ");
    REQUIRE(lines.size() == 1);
    CHECK(lines[0] == "budget model: peak " + std::to_string(total) +
                          " particles, 5 systems, 6 outputs, tiers 128 x5, textures 64 B (RGBA8, no mips or compression)");
    CHECK(budget->arrayOf("warnings").size() == 0);

    // Above 1000 particles.
    TempDir flood;
    const SpriteExport many = ExportSprite(uf::SpriteFloodEffect(), flood.path);
    const std::vector<std::string> warned = LinesStartingWith(many.report, "budget particles: ");
    REQUIRE(warned.size() == 1);
    const u32 floodPeak = many.doc.find("budget")->u32Of("peak");
    CHECK(floodPeak > 1000);
    CHECK(warned[0] == "budget particles: peak " + std::to_string(floodPeak) + " above 1000");

    // Above 8 systems.
    mdx::Model nine = uf::SpriteBlendEffect();
    for (u32 i = 0; i < 4; ++i) {
        nine.particleEmitters2.push_back(uf::FixtureSprite(("Extra" + std::to_string(i)).c_str(), 6 + i, 0));
        nine.particleEmitters2.back().priorityPlane = 100 + i;
        nine.pivotPoints.push_back(Vector3f{0, 5.0f * static_cast<f32>(i), 20.0f});
    }
    TempDir systems;
    const SpriteExport wide = ExportSprite(nine, systems.path);
    CHECK(LinesStartingWith(wide.report, "budget systems: ") ==
          std::vector<std::string>{"budget systems: 9 above 8"});
    CHECK(wide.doc.find("budget")->arrayOf("warnings").size() == 1);
}

TEST_CASE("reference file only with the flag", "[unity]") {
    TempDir temp;
    Exported e(uf::SpriteSquirtEffect());
    e.provider.files["Textures\\Quad.blp"] = uf::SolidPng();
    REQUIRE(Export(e, temp.path).ok);
    CHECK_FALSE(fs::exists(temp.path / "quad.reference.json"));

    UnityExportOptions options;
    options.reference = true;
    REQUIRE(Export(e, temp.path, options).ok);
    REQUIRE(fs::exists(temp.path / "quad.reference.json"));
    const json::Value doc = ReadJson(temp.path / "quad.reference.json");
    CHECK(doc.u32Of("seeds") == 8);
    CHECK(doc.f32Of("dt") == Approx(1.0 / 60.0));
    const json::Value& sequences = doc.arrayOf("sequences");
    REQUIRE(sequences.size() == 3);
    const mdx::Model& model = e.adapter.SourceModel();
    for (usize q = 0; q < sequences.size(); ++q) {
        const json::Value& s = sequences.at(q);
        CHECK(s.stringOf("name") == model.sequences[q].name);
        const json::Value& emitters = s.arrayOf("emitters");
        REQUIRE(emitters.size() == 1);
        const json::Value& r = emitters.at(0);
        CHECK(r.stringOf("name") == "Burst");
        const json::Value& mean = r.arrayOf("aliveMean");
        const json::Value& lo = r.arrayOf("aliveMin");
        const json::Value& hi = r.arrayOf("aliveMax");
        REQUIRE(mean.size() == ReferenceSteps(model.sequences[q], 1.2f));
        REQUIRE(lo.size() == mean.size());
        REQUIRE(hi.size() == mean.size());
        for (usize k = 0; k < mean.size(); ++k) {
            CHECK(lo.at(k).asF32() <= mean.at(k).asF32());
            CHECK(mean.at(k).asF32() <= hi.at(k).asF32());
        }
        // A sample every 6 steps, each with its 10 age bins.
        const json::Value& samples = r.arrayOf("samples");
        CHECK(samples.size() == (mean.size() + 5) / 6);
        for (usize n = 0; n < samples.size(); ++n) {
            CHECK(samples.at(n).arrayOf("binCount").size() == 10);
            CHECK(samples.at(n).arrayOf("size").size() == 10);
            CHECK(samples.at(n).arrayOf("alpha").size() == 10);
            CHECK(samples.at(n).arrayOf("color").size() == 10);
        }
    }

    // Without the flag again, the earlier file goes.
    REQUIRE(Export(e, temp.path).ok);
    CHECK_FALSE(fs::exists(temp.path / "quad.reference.json"));
}

TEST_CASE("tiers and budget do not depend on the reference flag", "[unity]") {
    // Seed 0 alone sizes them; the eight seeds of the flag only feed reference.json.
    for (const mdx::Model& model : {uf::SpriteBlendEffect(), uf::SpriteAnimatedEffect(), uf::SpriteSquirtEffect(),
                                    uf::SpriteGlobalVisibilityEffect(), uf::SpriteFloodEffect()}) {
        TempDir plain, flagged;
        UnityExportOptions options;
        options.reference = true;
        const SpriteExport a = ExportSprite(model, plain.path);
        const SpriteExport b = ExportSprite(model, flagged.path, options);
        REQUIRE(fs::exists(flagged.path / "quad.reference.json"));
        const json::Value& ea = a.doc.arrayOf("spriteEmitters");
        const json::Value& eb = b.doc.arrayOf("spriteEmitters");
        REQUIRE(ea.size() == eb.size());
        for (usize i = 0; i < ea.size(); ++i) {
            INFO(ea.at(i).stringOf("name"));
            CHECK(ea.at(i).u32Of("tier") == eb.at(i).u32Of("tier"));
            CHECK(ea.at(i).stringOf("template") == eb.at(i).stringOf("template"));
        }
        const json::Value& ba = *a.doc.find("budget");
        const json::Value& bb = *b.doc.find("budget");
        CHECK(ba.u32Of("peak") == bb.u32Of("peak"));
        for (usize i = 0; i < ba.arrayOf("emitters").size(); ++i)
            CHECK(ba.arrayOf("emitters").at(i).u32Of("peak") == bb.arrayOf("emitters").at(i).u32Of("peak"));
        CHECK(LinesStartingWith(a.report, "budget ") == LinesStartingWith(b.report, "budget "));
        // The whole package, byte for byte.
        std::ifstream fa(plain.path / "quad.effect.json", std::ios::binary), fb(flagged.path / "quad.effect.json", std::ios::binary);
        const std::string sa{std::istreambuf_iterator<char>(fa), {}}, sb{std::istreambuf_iterator<char>(fb), {}};
        CHECK(sa == sb);
    }
}

TEST_CASE("emitters report their gamma error as layers do, mod2x asks for hdr", "[unity]") {
    using A = renderer::bls::GxMatAlpha;
    TempDir temp;
    const SpriteExport x = ExportSprite(uf::SpriteBlendEffect(), temp.path);
    // Stage 1's layer rule: every blended mode, AlphaKey and Opaque not.
    const std::pair<const char*, A> modes[] = {
        {"Blend", A::Blend}, {"Additive", A::Add}, {"Modulate", A::Modulate}, {"Mod2X", A::Modulate2X}};
    for (const auto& [name, mode] : modes) {
        INFO(name);
        const std::vector<std::string> lines = LinesStartingWith(x.report, std::string("emitter ") + name + ": gamma");
        REQUIRE(lines.size() == 1);
        CHECK(lines[0] == std::string("emitter ") + name + ": " + GammaReportLine(mode, 0.16f));
        CHECK((lines[0].find("; needs an HDR colour target (values > 1)") != std::string::npos) == (mode == A::Modulate2X));
    }
    for (const std::string& line : x.report) {
        if (line.rfind("budget ", 0) == 0)
            CHECK(line.find("gamma") == std::string::npos);
        CHECK(line.rfind("emitter AlphaKey: gamma", 0) != 0);
    }
}

// ---------------------------------------------------------------------------
// Stage 3: ribbons
// ---------------------------------------------------------------------------

namespace {

struct RibbonExport {
    json::Value doc;
    std::vector<std::string> report;
};

RibbonExport ExportRibbons(const mdx::Model& model, const fs::path& folder, const UnityExportOptions& options = {}) {
    Exported e(model);
    e.provider.files["Textures\\Quad.blp"] = uf::SolidPng();
    const UnityExportResult result = Export(e, folder, options);
    INFO(result.error);
    REQUIRE(result.ok);
    return {ReadJson(folder / "quad.effect.json"), result.report};
}

bool HasLine(const std::vector<std::string>& report, const std::string& line) {
    return std::find(report.begin(), report.end(), line) != report.end();
}

} // namespace

TEST_CASE("ribbon state curves match Evaluate", "[unity][ribbon]") {
    TempDir temp;
    const mdx::Model model = uf::RibbonEffect();
    const RibbonExport x = ExportRibbons(model, temp.path);
    const f32 unitScale = UnityExportOptions{}.unitScale;
    const json::Value& ribbons = x.doc.arrayOf("ribbons");
    REQUIRE(ribbons.size() == 2);
    io::MdxModelAdapter adapter{uf::RibbonEffect()};
    using State = renderer::model::FrameState::RibbonFrameState;
    struct Param {
        const char* prop;
        f32 (*read)(const State&, f32 unitScale);
    };
    const Param params[] = {
        {"above", [](const State& s, f32 k) { return s.above * s.unitScale * k; }},
        {"below", [](const State& s, f32 k) { return s.below * s.unitScale * k; }},
        {"alpha", [](const State& s, f32) { return s.alpha; }},
        {"colorR", [](const State& s, f32) { return s.color.x; }},
        {"colorG", [](const State& s, f32) { return s.color.y; }},
        {"colorB", [](const State& s, f32) { return s.color.z; }},
        {"slot", [](const State& s, f32) { return static_cast<f32>(s.slot); }},
        {"visible", [](const State& s, f32) { return s.visibility > 0.0f ? 1.0f : 0.0f; }},
    };
    for (usize q = 0; q < model.sequences.size(); ++q) {
        const SeqWindow w{static_cast<i32>(model.sequences[q].intervalStart),
                          static_cast<i32>(model.sequences[q].intervalEnd)};
        std::vector<i32> times;
        std::vector<std::vector<State>> states;
        for (i32 ms = w.startMs; ms <= w.endMs; ++ms) {
            times.push_back(ms);
            const ClipRef ref{static_cast<i32>(q), ms};
            states.push_back(adapter.Evaluate(PoseRequest::OneClip(ref)).ribbonStates);
        }
        for (usize i = 0; i < ribbons.size(); ++i) {
            const json::Value& clip = ribbons.at(i).arrayOf("sequences").at(q);
            for (const Param& p : params) {
                INFO(model.sequences[q].name << " " << ribbons.at(i).stringOf("name") << " " << p.prop);
                const std::optional<UnityCurve> curve = ParamCurve(clip, p.prop);
                REQUIRE(curve.has_value());
                if (i == 1 && std::string(p.prop) == "alpha") {
                    // The global sequence plays it; the sequence holds one key.
                    CHECK(curve->size() == 1);
                    continue;
                }
                const bool exact = std::string(p.prop) == "visible" || std::string(p.prop) == "slot";
                const auto tolerance = [exact](f32 v) { return exact ? 0.0f : RelativeTolerance(v); };
                CheckCurve(*curve, w, times,
                           [&](i32 ms) { return p.read(states[static_cast<usize>(ms - w.startMs)][i], unitScale); },
                           tolerance);
            }
        }
    }

    // Wisp's alpha on global sequence 0, against the adapter driven by the global clock.
    const json::Value& globals = ribbons.at(1).arrayOf("globalSequences");
    REQUIRE(globals.size() == 1);
    const std::optional<UnityCurve> alpha = ParamCurve(globals.at(0), "alpha");
    REQUIRE(alpha.has_value());
    CHECK_FALSE(ParamCurve(globals.at(0), "above").has_value());
    CHECK_FALSE(ParamCurve(ribbons.at(0).arrayOf("globalSequences").at(0), "alpha").has_value());
    const SeqWindow gw{0, 700};
    std::vector<i32> gtimes;
    for (i32 ms = 0; ms <= 700; ++ms)
        gtimes.push_back(ms);
    CheckCurve(*alpha, gw, gtimes,
               [&](i32 ms) {
                   const ClipRef ref{0, 0};
                   PoseRequest request = PoseRequest::OneClip(ref);
                   request.globalTimeMs = ms;
                   request.holdGlobalEnd = true;
                   return adapter.Evaluate(request).ribbonStates[1].alpha;
               },
               RelativeTolerance);
}

TEST_CASE("ribbon statics come from the renderer", "[unity][ribbon]") {
    TempDir temp;
    const mdx::Model model = uf::RibbonEffect();
    const RibbonExport x = ExportRibbons(model, temp.path);
    CHECK(x.doc.u32Of("schemaVersion") == 5);
    const json::Value& ribbons = x.doc.arrayOf("ribbons");
    REQUIRE(ribbons.size() == 2);
    const f32 unitScale = UnityExportOptions{}.unitScale;
    const json::Value& trail = ribbons.at(0);
    CHECK(trail.stringOf("name") == "Trail");
    CHECK(trail.stringOf("node") == "Trail");
    CHECK(trail.stringOf("mode") == "Add");
    CHECK(trail.numberOf("shaderMode") == 1);
    CHECK(trail.numberOf("texture") == 0);
    CHECK(trail.u32Of("rows") == 2);
    CHECK(trail.u32Of("cols") == 3);
    CHECK(trail.numberOf("rate") == Approx(30.0));
    CHECK(trail.numberOf("lifeSpan") == Approx(0.6));
    // Positive falls: Warcraft III pulls edges down by gravity (gravitySign -1).
    CHECK(trail.numberOf("gravity") == Approx(50.0 * unitScale));
    CHECK(trail.stringOf("template") == "Ribbon_Add_" + std::to_string(trail.u32Of("tier")));
    const json::Value& wisp = ribbons.at(1);
    CHECK(wisp.stringOf("mode") == "Blend");
    CHECK(wisp.numberOf("shaderMode") == 0);
    // The simulation floors the record's 0.1 s.
    CHECK(wisp.numberOf("lifeSpan") == Approx(0.25));
    CHECK(wisp.numberOf("gravity") == 0.0);
    CHECK(HasLine(x.report, "ribbon Trail: " + GammaReportLine(renderer::bls::GxMatAlpha::Add, 0.16f)));
    CHECK(HasLine(x.report, "ribbon Wisp: " + GammaReportLine(renderer::bls::GxMatAlpha::Blend, 0.16f)));
}

TEST_CASE("ribbon modes follow the layer blend", "[unity][ribbon]") {
    namespace bls = renderer::bls;
    const std::pair<const char*, i32> want[] = {{"Opaque", 0}, {"AlphaKey", 2}, {"Blend", 0},   {"Add", 1},
                                                {"Add", 1},    {"Modulate", 3}, {"Modulate2X", 4}};
    for (u32 mode = 0; mode < 7; ++mode) {
        INFO("filter mode " << mode);
        TempDir temp;
        const RibbonExport x = ExportRibbons(uf::RibbonModeEffect(mode), temp.path);
        const json::Value& r = x.doc.arrayOf("ribbons").at(0);
        CHECK(r.stringOf("mode") == want[mode].first);
        CHECK(r.stringOf("mode") ==
              GxAlphaName(bls::FromMdxLayer(MapFilterMode(static_cast<i32>(mode)), 0, bls::GxShaderID::SD).alpha));
        CHECK(r.numberOf("shaderMode") == want[mode].second);
        CHECK(HasLine(x.report, "ribbon Mode: opaque, drawn with an alpha clip at 4/255 in Unity") == (mode == 0));
    }
}

TEST_CASE("ribbon reference equals a hand-driven RibbonEmitter", "[unity][ribbon]") {
    namespace ribbon = renderer::ribbon;
    const mdx::Model model = uf::RibbonEffect();
    io::MdxModelAdapter adapter{uf::RibbonEffect()};
    UnityReport report;
    const UnitySpace space{UnityExportOptions{}.unitScale};
    UnityNodeTable table;
    const std::vector<UnityRibbon> ribbons = BuildRibbons(adapter, table, space, report);
    const RibbonReferenceSet ref = SimulateRibbonReference(adapter, ribbons, space);
    REQUIRE(ref.sequences.size() == model.sequences.size());
    const SeqWindow stand{333, 1333};
    const RibbonSequenceReference& seq = ref.sequences[1];
    CHECK(seq.loop);
    // Two loops of Stand at 60 steps a second.
    REQUIRE(seq.ribbons.size() == 2);
    REQUIRE(seq.ribbons[0].edges.size() == 120);
    std::vector<ribbon::RibbonEmitter> sims;
    for (const RibbonEmitterConfig& cfg : adapter.GetRibbonConfigs())
        sims.emplace_back(ribbon::DescFromWc3Config(cfg));
    for (u32 step = 0; step < 120; ++step) {
        const i32 elapsed = static_cast<i32>(std::lround((step + 1) * 1000.0 / 60.0));
        const ClipRef ref{1, stand.startMs + elapsed % 1000};
        PoseRequest request = PoseRequest::OneClip(ref);
        request.globalTimeMs = elapsed;
        const auto states = adapter.Evaluate(request).ribbonStates;
        for (usize i = 0; i < sims.size(); ++i) {
            sims[i].SetState(ribbon::ToRibbonState(states[i], {}));
            sims[i].Update(1.0f / 60.0f);
            CHECK(seq.ribbons[i].edges[step] == sims[i].Edges().size());
            if (step % kRibbonSampleEvery == 0) {
                const RibbonSample& sample = seq.ribbons[i].samples[step / kRibbonSampleEvery];
                REQUIRE(sample.top.size() == sims[i].Edges().size());
                for (usize k = 0; k < sample.top.size(); ++k) {
                    const Vector3f top = ToUnityPosition(space, sims[i].Edges()[k].top);
                    CHECK(sample.top[k].x == top.x);
                    CHECK(sample.top[k].y == top.y);
                    CHECK(sample.top[k].z == top.z);
                    CHECK(sample.age[k] == sims[i].Edges()[k].age);
                }
            }
        }
    }
    // Trail hides over 800-1000 and lays nothing then; Wisp keeps (200 + 60) * 0.25 edges or so.
    CHECK(seq.ribbons[1].peak >= 60u);
    CHECK(seq.ribbons[1].peak <= 70u);
}

TEST_CASE("ribbon tier covers the peak and the per-tick head", "[unity][ribbon]") {
    TempDir temp;
    const RibbonExport x = ExportRibbons(uf::RibbonEffect(), temp.path);
    REQUIRE(x.doc.find("ribbonBudget") != nullptr);
    const json::Value& budget = *x.doc.find("ribbonBudget");
    const json::Value& list = budget.arrayOf("ribbons");
    REQUIRE(list.size() == 2);
    for (usize i = 0; i < 2; ++i) {
        const json::Value& r = x.doc.arrayOf("ribbons").at(i);
        const f64 need = 1.15 * std::max<f64>(list.at(i).numberOf("peak"),
                                               (r.numberOf("rate") + 60.0) * r.numberOf("lifeSpan") + 2.0);
        CHECK(r.u32Of("tier") >= need);
        CHECK(list.at(i).u32Of("tier") == r.u32Of("tier"));
    }
    CHECK(budget.u32Of("strips") == 2);
    bool line = false;
    for (const std::string& l : x.report)
        line = line || l.rfind("budget ribbons: peak ", 0) == 0;
    CHECK(line);
}

TEST_CASE("a ribbon above the top tier warns", "[unity][ribbon]") {
    TempDir temp;
    mdx::Model model = uf::RibbonModeEffect(2);
    model.ribbonEmitters[0].emissionRate = 5000;
    model.ribbonEmitters[0].lifespan = 2.0f;
    const RibbonExport x = ExportRibbons(model, temp.path);
    CHECK(x.doc.arrayOf("ribbons").at(0).u32Of("tier") == 8192);
    bool line = false;
    for (const std::string& l : x.report)
        line = line || (l.rfind("ribbon Mode: needs ", 0) == 0 && l.find("above the largest tier") != std::string::npos);
    CHECK(line);
}

TEST_CASE("ribbon reference is written with the flag", "[unity][ribbon]") {
    TempDir temp;
    UnityExportOptions options;
    options.reference = true;
    ExportRibbons(uf::RibbonEffect(), temp.path, options);
    const json::Value ref = ReadJson(temp.path / "quad.reference.json");
    REQUIRE(ref.find("ribbons") != nullptr);
    const json::Value& ribbons = *ref.find("ribbons");
    CHECK(ribbons.u32Of("sampleEvery") == kRibbonSampleEvery);
    const json::Value& stand = ribbons.arrayOf("sequences").at(1);
    CHECK(stand.stringOf("name") == "Stand");
    const json::Value& trail = stand.arrayOf("ribbons").at(0);
    CHECK(trail.stringOf("name") == "Trail");
    CHECK(trail.arrayOf("edges").size() == 120);
    CHECK(trail.arrayOf("samples").size() == 20);
}

namespace {

/// A node's world matrix drifting through rotations, translation and a little scale.
Matrix44f RandomRibbonMatrix(std::mt19937& rng, f32 time) {
    std::uniform_real_distribution<f32> jitter(-0.05f, 0.05f);
    const f32 yaw = time * 2.1f + jitter(rng);
    const f32 pitch = std::sin(time * 1.3f) * 0.9f + jitter(rng);
    const f32 roll = time * 0.7f;
    const f32 cy = std::cos(yaw), sy = std::sin(yaw);
    const f32 cp = std::cos(pitch), sp = std::sin(pitch);
    const f32 cr = std::cos(roll), sr = std::sin(roll);
    const f32 scale = 1.0f + 0.3f * std::sin(time * 0.5f);
    // Rows are the images of x, y, z (transform_normal multiplies the row vector).
    const f32 r[3][3] = {{cy * cp, sy * cp, -sp},
                         {cy * sp * sr - sy * cr, sy * sp * sr + cy * cr, cp * sr},
                         {cy * sp * cr + sy * sr, sy * sp * cr - cy * sr, cp * cr}};
    Matrix44f m = Matrix44f::identity();
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j)
            m.data[i][j] = r[i][j] * scale;
    m.data[3][0] = 120.0f * std::sin(time * 1.7f) + jitter(rng) * 40.0f;
    m.data[3][1] = 90.0f * std::cos(time * 0.9f);
    m.data[3][2] = 60.0f + 40.0f * std::sin(time * 2.3f);
    return m;
}

uf::RibbonPose UnityRibbonPose(const UnitySpace& space, const Matrix44f& m) {
    const auto unit = [](Vector3f v) {
        const f32 len = std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z);
        return Vector3f{v.x / len, v.y / len, v.z / len};
    };
    uf::RibbonPose p;
    p.pos = ToUnityPosition(space, whiteout::transform_point(Vector3f{0, 0, 0}, m));
    p.dir = unit(ToUnityDirection(whiteout::transform_normal(Vector3f{0, 0, 1}, m)));
    p.up = unit(ToUnityDirection(whiteout::transform_normal(Vector3f{0, 1, 0}, m)));
    return p;
}

} // namespace

TEST_CASE("ribbon template mirror equals RibbonEmitter", "[unity][ribbon]") {
    namespace ribbon = renderer::ribbon;
    const UnitySpace space{UnityExportOptions{}.unitScale};
    // Scene extent ~300 WC3 units; the mirror runs in Unity space, the renderer in WC3's.
    const f32 margin = 1e-4f * 300.0f * space.unitScale;
    struct Case {
        bool updateFirst;
        f32 gravity;
        f32 life;
        f32 rate;
    };
    const Case cases[] = {{true, 0.0f, 0.7f, 45.0f},  {false, 0.0f, 0.7f, 45.0f},
                          {true, 50.0f, 0.4f, 200.0f}, {false, 50.0f, 0.4f, 200.0f},
                          {true, -30.0f, 0.1f, 7.0f},  {false, -30.0f, 0.1f, 7.0f}};
    for (const Case& c : cases) {
        CAPTURE(c.updateFirst, c.gravity, c.life, c.rate);
        ribbon::RibbonDesc desc;
        desc.edgesPerSecond = c.rate;
        desc.edgeLifespan = c.life;
        desc.gravity = c.gravity;
        ribbon::RibbonEmitter sim(desc);

        uf::RibbonSourceMirror source;
        source.life = sim.SimLifespan();
        source.rate = desc.edgesPerSecond;
        uf::RibbonGpuMirror gpu;
        gpu.life = source.life;
        gpu.gravity = -desc.behavior.gravitySign * desc.gravity * space.unitScale;
        gpu.updateFirst = c.updateFirst;

        std::mt19937 rng(1234);
        std::uniform_int_distribution<int> roll(0, 99);
        f32 time = 0;
        usize resets = 0;
        for (int step = 0; step < 2000; ++step) {
            const int r = roll(rng);
            f32 dt = 1.0f / 60.0f;
            if (r < 3)
                dt = 0.0f;
            else if (r < 5)
                dt = 0.45f;   // a reset when the lifespan is under it
            else if (r < 10)
                dt = 1.0f / 24.0f;
            const f32 visibility = (step / 150) % 4 == 3 ? 0.0f : 1.0f;
            const f32 above = 20.0f + 10.0f * std::sin(time * 3.0f);
            const f32 below = 8.0f + 4.0f * std::cos(time * 2.0f);
            time += dt;
            const Matrix44f m = RandomRibbonMatrix(rng, time);

            ribbon::RibbonState st;
            st.transform = m;
            st.above = above;
            st.below = below;
            st.visibility = visibility;
            sim.SetState(st);
            const usize before = sim.Edges().size();
            sim.Update(dt);
            resets += dt >= source.life && before > 0 ? 1u : 0u;

            source.SetPose(UnityRibbonPose(space, m));
            gpu.Run(source.Tick(above * space.unitScale, below * space.unitScale, visibility, dt));

            const auto& edges = sim.Edges();
            REQUIRE(gpu.edges.size() == edges.size());
            for (usize k = 0; k < edges.size(); ++k) {
                const Vector3f top = ToUnityPosition(space, edges[k].top);
                const Vector3f bot = ToUnityPosition(space, edges[k].bot);
                const uf::RibbonGpuEdge& e = gpu.edges[k];
                REQUIRE(e.top.x == Catch::Approx(top.x).margin(margin));
                REQUIRE(e.top.y == Catch::Approx(top.y).margin(margin));
                REQUIRE(e.top.z == Catch::Approx(top.z).margin(margin));
                REQUIRE(e.bot.x == Catch::Approx(bot.x).margin(margin));
                REQUIRE(e.bot.y == Catch::Approx(bot.y).margin(margin));
                REQUIRE(e.bot.z == Catch::Approx(bot.z).margin(margin));
                REQUIRE(e.age == Catch::Approx(edges[k].age).margin(1e-5));
            }
        }
        if (source.life < 0.45f)
            CHECK(resets > 0);
    }
}

TEST_CASE("ribbon uv through FxParticle equals BuildStrip", "[unity][ribbon]") {
    namespace ribbon = renderer::ribbon;
    for (const auto& [rows, cols] : {std::pair{1, 1}, std::pair{2, 3}, std::pair{4, 2}}) {
        for (i32 slot = 0; slot < rows * cols; ++slot) {
            ribbon::RibbonDesc desc;
            desc.edgesPerSecond = 30;
            desc.edgeLifespan = 0.8f;
            desc.rows = rows;
            desc.cols = cols;
            ribbon::RibbonEmitter sim(desc);
            ribbon::RibbonState st;
            st.slot = slot;
            for (int step = 0; step < 30; ++step) {
                st.transform = Matrix44f::identity();
                st.transform.data[3][0] = step * 5.0f;
                sim.SetState(st);
                sim.Update(1.0f / 60.0f);
            }
            std::vector<renderer::Vertex> verts;
            REQUIRE(sim.BuildStrip(verts) > 0);
            const auto& edges = sim.Edges();
            // Each segment is top0, bot0, top1, bot0, bot1, top1.
            for (usize i = 0; i + 1 < edges.size(); ++i) {
                const renderer::Vertex* v = &verts[i * 6];
                const Vector2f top = uf::RibbonSampleUv(rows, cols, slot, edges[i].age, sim.SimLifespan(), true);
                const Vector2f bot = uf::RibbonSampleUv(rows, cols, slot, edges[i].age, sim.SimLifespan(), false);
                // Unity samples with v up: st = (u, 1 - v).
                CHECK(top.x == Catch::Approx(v[0].uv.x).margin(1e-6));
                CHECK(top.y == Catch::Approx(1.0f - v[0].uv.y).margin(1e-6));
                CHECK(bot.x == Catch::Approx(v[1].uv.x).margin(1e-6));
                CHECK(bot.y == Catch::Approx(1.0f - v[1].uv.y).margin(1e-6));
            }
        }
    }
}

// ---- Stage 4: model emitter --------------------------------------------------------

TEST_CASE("model emitter param curves match Evaluate", "[unity][model-emitters]") {
    TempDir temp;
    const mdx::Model model = uf::ModelEmitterEffect();
    const SpriteExport x = ExportSprite(model, temp.path);
    const f32 unitScale = UnityExportOptions{}.unitScale;
    const json::Value& modelEmitters = x.doc.arrayOf("modelEmitters");
    REQUIRE(modelEmitters.size() == 3);
    CHECK(modelEmitters.at(0).stringOf("name") == "Spit");
    CHECK(modelEmitters.at(0).stringOf("node") == "Spit");
    CHECK(modelEmitters.at(0).stringOf("model") == "Effects\\Child.mdx");
    CHECK(modelEmitters.at(0).f32Of("lifeSpan") == Approx(0.9f));
    CHECK(modelEmitters.at(2).stringOf("model").empty());
    io::MdxModelAdapter adapter{uf::ModelEmitterEffect()};
    using State = renderer::model::FrameState::PE1FrameState;
    struct Param {
        const char* prop;
        f32 (*read)(const State&, f32 unitScale);
    };
    const Param params[] = {
        {"rate", [](const State& s, f32) { return s.emissionRate; }},
        {"speed", [](const State& s, f32 k) { return s.speed * k; }},
        {"latitude", [](const State& s, f32) { return s.latitude; }},
        {"longitude", [](const State& s, f32) { return s.longitude; }},
        {"gravity", [](const State& s, f32 k) { return s.gravity * k; }},
        {"lifeSpan", [](const State& s, f32) { return s.lifespan; }},
        {"visible", [](const State& s, f32) { return s.visibility > 0.0f ? 1.0f : 0.0f; }},
    };
    for (usize q = 0; q < model.sequences.size(); ++q) {
        const SeqWindow w{static_cast<i32>(model.sequences[q].intervalStart),
                          static_cast<i32>(model.sequences[q].intervalEnd)};
        std::vector<i32> times;
        std::vector<std::vector<State>> states;
        for (i32 ms = w.startMs; ms <= w.endMs; ++ms) {
            ClipRef ref{static_cast<i32>(q), ms};
            times.push_back(ms);
            states.push_back(adapter.Evaluate(PoseRequest::OneClip(ref)).pe1States);
        }
        for (usize i = 0; i < modelEmitters.size(); ++i) {
            const json::Value& clip = modelEmitters.at(i).arrayOf("sequences").at(q);
            const bool rateOnGlobal = model.particleEmitters[i].emissionRateTracks.globalSequenceId == 0;
            for (const Param& p : params) {
                INFO(model.sequences[q].name << " " << modelEmitters.at(i).stringOf("name") << " " << p.prop);
                const std::optional<UnityCurve> curve = ParamCurve(clip, p.prop);
                REQUIRE(curve.has_value());
                if (rateOnGlobal && std::string(p.prop) == "rate") {
                    CHECK(curve->size() == 1);
                    continue;
                }
                const bool exact = std::string(p.prop) == "visible";
                const auto tolerance = [exact](f32 v) { return exact ? 0.0f : RelativeTolerance(v); };
                CheckCurve(*curve, w, times,
                           [&](i32 ms) { return p.read(states[static_cast<usize>(ms - w.startMs)][i], unitScale); },
                           tolerance);
            }
        }
    }

    // Drip's rate on global sequence 0, against the adapter driven by the global clock.
    const json::Value& globals = modelEmitters.at(1).arrayOf("globalSequences");
    REQUIRE(globals.size() == 1);
    const std::optional<UnityCurve> rate = ParamCurve(globals.at(0), "rate");
    REQUIRE(rate.has_value());
    CHECK_FALSE(ParamCurve(globals.at(0), "speed").has_value());
    const SeqWindow gw{0, 700};
    std::vector<i32> gtimes;
    for (i32 ms = 0; ms <= 700; ++ms)
        gtimes.push_back(ms);
    CheckCurve(*rate, gw, gtimes,
               [&](i32 ms) {
                   ClipRef ref{0, 0};
                   PoseRequest request = PoseRequest::OneClip(ref);
                   request.globalTimeMs = ms;
                   request.holdGlobalEnd = true;
                   return adapter.Evaluate(request).pe1States[1].emissionRate;
               },
               RelativeTolerance);

    // Drip shows only through bone Gate, gated by geoset 0's alpha over 700-900.
    const std::optional<UnityCurve> visible = ParamCurve(modelEmitters.at(1).arrayOf("sequences").at(1), "visible");
    REQUIRE(visible.has_value());
    CHECK(uf::EvalUnityCurve(*visible, ClipTime({333, 1333}, 750)) == 0.0f);
    CHECK(uf::EvalUnityCurve(*visible, ClipTime({333, 1333}, 950)) == 1.0f);

    const auto has = [&](const std::string& line) {
        return std::find(x.report.begin(), x.report.end(), line) != x.report.end();
    };
    CHECK(has("model emitter Mute: no spawn model: the viewer spawns nothing, nor does Unity"));
}

TEST_CASE("model emitter spawner mirror equals ChildModelEmitter", "[unity][model-emitters]") {
    // 2000 updates of random frame states and steps (some past the 0.5 s clamp,
    // some invisible, some with a negative lifespan) through the renderer's
    // ChildModelEmitter and the mirror the Unity spawner copies.
    std::mt19937 rng(20261218);
    std::uniform_real_distribution<float> u(0.0f, 1.0f);
    for (const u32 seed : {1u, 0x1234567u, 0xDEADBEEFu}) {
        renderer::model::PE1EmitterConfig cfg;
        cfg.modelPath = "Effects\\Child.mdx";
        cfg.lifespan = 0.8f;
        u32 handles = 1;
        std::unique_ptr<particle::Emitter2> owned = particle::EmitterFactory::Create(
            particle::DescFromWc3ChildModelConfig(cfg), {}, seed, {7, 0, [&handles] { return handles++; }});
        particle::ChildModelEmitter* em = owned->AsChildModel();
        REQUIRE(em != nullptr);
        uf::ModelEmitterMirror mirror(cfg.lifespan, seed);
        std::vector<particle::ChildModelEvent> events;
        u32 most = 0;
        for (int step = 0; step < 2000; ++step) {
            INFO("seed " << seed << " step " << step);
            renderer::model::FrameState::PE1FrameState st{};
            st.emitterId = 0;
            st.emissionRate = u(rng) < 0.1f ? 0.0f : 60.0f * u(rng);
            st.speed = 200.0f * u(rng);
            st.latitude = 3.0f * u(rng);
            st.longitude = 6.0f * u(rng) - 3.0f;
            st.gravity = 100.0f * u(rng) - 30.0f;
            st.lifespan = u(rng) < 0.05f ? -1.0f : 2.0f * u(rng);
            st.visibility = u(rng) < 0.8f ? 1.0f : 0.0f;
            st.transform = Matrix44f::rotation_z(6.0f * u(rng)) * Matrix44f::rotation_x(u(rng)) *
                           Matrix44f::translation({100.0f * u(rng), 50.0f * u(rng), 20.0f * u(rng)});
            const f32 dt = u(rng) < 0.02f ? 0.7f : 0.05f * u(rng);
            em->ApplyPE1State(st);
            em->Update(dt, 1.0f);
            events.clear();
            em->CollectOutputEvents(events);
            uf::ModelEmitterMirrorState ms;
            ms.rate = st.emissionRate;
            ms.speed = st.speed;
            ms.latitude = st.latitude;
            ms.longitude = st.longitude;
            ms.gravity = st.gravity;
            ms.lifeSpan = st.lifespan;
            ms.visible = st.visibility > 0.0f;
            ms.transform = st.transform;
            mirror.Apply(ms);
            mirror.Update(dt);

            const particle::ParticlePool& pool = em->Pool();
            REQUIRE(mirror.Alive().size() == pool.AliveCount());
            most = std::max(most, static_cast<u32>(pool.AliveCount()));
            const auto key = [](const Vector3f& a, const Vector3f& b) {
                return std::tie(a.x, a.y, a.z) < std::tie(b.x, b.y, b.z);
            };
            std::vector<Vector3f> want, got;
            for (usize n = 0; n < pool.AliveCount(); ++n)
                want.push_back(pool[pool.AliveAt(n)].position);
            for (const uf::ModelEmitterMirror::Particle& p : mirror.Alive())
                got.push_back(p.position);
            std::sort(want.begin(), want.end(), key);
            std::sort(got.begin(), got.end(), key);
            for (usize n = 0; n < want.size(); ++n) {
                CHECK(got[n].x == want[n].x);
                CHECK(got[n].y == want[n].y);
                CHECK(got[n].z == want[n].z);
            }
        }
        CHECK(most > 10);
    }
}

TEST_CASE("model emitter reference alive count equals a hand-driven ChildModelEmitter", "[unity][model-emitters]") {
    const mdx::Model model = uf::ModelEmitterEffect();
    io::MdxModelAdapter adapter{uf::ModelEmitterEffect()};
    UnityReport report;
    const UnityNodeTable table{};
    const UnitySpace space{UnityExportOptions{}.unitScale};
    const std::vector<UnityModelEmitter> modelEmitters = BuildModelEmitters(adapter, table, space, report);
    const ModelEmitterReferenceSet ref = SimulateModelEmitterReference(adapter, modelEmitters, space, 2);
    REQUIRE(ref.sequences.size() == 3);
    const ModelEmitterSequenceReference& stand = ref.sequences[1];
    CHECK(stand.name == "Stand");
    CHECK(stand.loop);
    REQUIRE(stand.emitters.size() == 3);

    // Seed 0 of Spit through Stand, driven by hand as the loader seeds and the actor drives it.
    renderer::model::PE1EmitterConfig cfg = adapter.GetPE1Configs()[0];
    const u32 handle = particle::MixSeed(0x1234567u, 0);
    std::unique_ptr<particle::Emitter2> owned = particle::EmitterFactory::Create(
        particle::DescFromWc3ChildModelConfig(cfg), {}, particle::MixSeed(handle, particle::kPe1SeedSalt + 0),
        {handle, 0, [] { return 1u; }});
    particle::ChildModelEmitter& em = *owned->AsChildModel();
    std::vector<particle::ChildModelEvent> events;
    const usize steps = stand.emitters[0].aliveMin.size();
    REQUIRE(steps == 120);
    u32 hi = 0;
    for (usize step = 0; step < steps; ++step) {
        const i32 elapsed = static_cast<i32>(std::lround((step + 1) * 1000.0 / 60.0));
        const ClipRef ref{1, 333 + elapsed % 1000};
        PoseRequest request = PoseRequest::OneClip(ref);
        request.globalTimeMs = elapsed;
        em.ApplyPE1State(adapter.Evaluate(request).pe1States[0]);
        em.Update(1.0f / 60.0f, 1.0f);
        events.clear();
        em.CollectOutputEvents(events);
        const f32 alive = static_cast<f32>(em.TotalAlive());
        CHECK(stand.emitters[0].aliveMin[step] <= alive);
        CHECK(stand.emitters[0].aliveMax[step] >= alive);
        // Seed 0 is kept on its own, for Unity's exact comparison.
        CHECK(stand.emitters[0].aliveSeed0[step] == static_cast<u32>(alive));
        if (step % kReferenceSampleEvery == 0) {
            const ModelEmitterSample& sample = stand.emitters[0].samples[step / kReferenceSampleEvery];
            CHECK(sample.countSeed0 == static_cast<u32>(alive));
            const particle::ParticlePool& pool = em.Pool();
            Vector3f sum{0, 0, 0};
            for (usize n = 0; n < pool.AliveCount(); ++n) {
                const Vector3f u = ToUnityPosition(space, pool[pool.AliveAt(n)].position);
                sum = {sum.x + u.x, sum.y + u.y, sum.z + u.z};
            }
            if (pool.AliveCount() > 0) {
                const f32 n = static_cast<f32>(pool.AliveCount());
                CHECK(sample.centroidSeed0.x == Catch::Approx(sum.x / n).margin(1e-6));
                CHECK(sample.centroidSeed0.y == Catch::Approx(sum.y / n).margin(1e-6));
                CHECK(sample.centroidSeed0.z == Catch::Approx(sum.z / n).margin(1e-6));
            }
        }
        hi = std::max(hi, static_cast<u32>(alive));
    }
    CHECK(hi > 0);
    CHECK(stand.emitters[0].peak >= hi);
    // Samples every kReferenceSampleEvery steps.
    CHECK(stand.emitters[0].samples.size() == (steps + kReferenceSampleEvery - 1) / kReferenceSampleEvery);
}

TEST_CASE("model emitter budget, reference file and tree caps", "[unity][model-emitters]") {
    TempDir temp;
    UnityExportOptions options;
    options.reference = true;
    const SpriteExport x = ExportSprite(uf::ModelEmitterEffect(), temp.path, options);
    REQUIRE(x.doc.find("modelEmitterBudget") != nullptr);
    const json::Value& budget = *x.doc.find("modelEmitterBudget");
    REQUIRE(budget.arrayOf("emitters").size() == 3);
    CHECK(budget.u32Of("depth") == 1);
    CHECK(budget.u32Of("instances") > 0);
    // Mute spawns nothing and adds no instances.
    CHECK(budget.arrayOf("emitters").at(2).find("instances") == nullptr);
    const json::Value ref = ReadJson(temp.path / "quad.reference.json");
    REQUIRE(ref.find("modelEmitters") != nullptr);
    const json::Value& modelEmitters = *ref.find("modelEmitters");
    REQUIRE(modelEmitters.arrayOf("sequences").size() == 3);
    CHECK(modelEmitters.arrayOf("sequences").at(1).arrayOf("emitters").size() == 3);
    const json::Value& spit = modelEmitters.arrayOf("sequences").at(1).arrayOf("emitters").at(0);
    CHECK(spit.arrayOf("aliveSeed0").size() == spit.arrayOf("aliveMean").size());
    CHECK(spit.arrayOf("samples").at(0).find("centroidSeed0") != nullptr);
    const auto has = [&](const std::string& prefix) {
        return std::any_of(x.report.begin(), x.report.end(),
                           [&](const std::string& line) { return line.rfind(prefix, 0) == 0; });
    };
    CHECK(has("budget model emitter: peak "));

    // A tree over the caps warns.
    std::vector<UnityModelEmitter> big(1);
    big[0].name = "Storm";
    big[0].model = "x.mdx";
    ModelEmitterReferenceSet heavy;
    heavy.peak = {80};
    heavy.totalPeak = 80;
    UnityReport report;
    json::Value doc = json::Value::object();
    const ModelEmitterTree tree = ReportModelEmitterBudget(big, heavy, {ModelEmitterTree{4, 3}}, report, doc);
    CHECK(tree.instances == 320);
    CHECK(tree.depth == 4);
    const std::vector<std::string> lines = report.Lines();
    const auto line = [&](const std::string& want) { return std::find(lines.begin(), lines.end(), want) != lines.end(); };
    CHECK(line("budget model emitter Storm: peak 80 children above 64"));
    CHECK(line("budget model emitter tree: 320 instances above the viewer's cap of 256: both stop spawning there"));
    CHECK(line("budget model emitter tree: depth 4 above the viewer's cap of 3: nothing spawns below it"));
}

namespace {

std::vector<u32> KeysOf(const json::Value& keys) {
    std::vector<u32> out;
    for (std::size_t i = 0; i < keys.size(); ++i)
        out.push_back(static_cast<u32>(keys.at(i).asNumber()));
    return out;
}

/// What `EffectPlayer` does for one event on the clip clock (R27): the clip's
/// keys in ms from its start, the window `[0, length]`, the cursor one short of
/// the window after a clip change.
struct PlayerEventCursor {
    i32 last = -1; // the window's start, 0, less one: a key on the clip's first ms fires
    i32 Tick(const std::vector<u32>& keys, i32 frame, i32 hi) {
        const i32 n = renderer::effects::CrossedKeyCount(keys, last, frame, 0, hi);
        last = frame;
        return n;
    }
};

} // namespace

TEST_CASE("events: kinds, keys per clip, SPN models and report", "[unity][events]") {
    TempDir temp;
    Exported e(uf::EventEffect());
    e.provider.files["Textures\\Quad.blp"] = uf::SolidPng();
    e.provider.files["Splats\\SpawnData.slk"] = uf::SpawnDataSlk();
    const UnityExportResult result = Export(e, temp.path);
    INFO(result.error);
    REQUIRE(result.ok);
    const json::Value doc = ReadJson(temp.path / "quad.effect.json");
    const json::Value& events = doc.arrayOf("events");
    REQUIRE(events.size() == 7);

    const json::Value& spn = events.at(0);
    CHECK(spn.stringOf("kind") == "SPN");
    CHECK(spn.stringOf("id") == "EBlood");
    CHECK(spn.stringOf("node") == "SPNxEBlood");
    CHECK(spn.numberOf("global") == -1);
    // SpawnData.slk's id matched with its case ignored, `.mdl` read as `.mdx`.
    CHECK(spn.stringOf("model") == "Objects\\Spawnmodels\\Blood\\Blood.mdx");
    REQUIRE(spn.arrayOf("sequences").size() == 3);
    CHECK(KeysOf(spn.arrayOf("sequences").at(0)) == std::vector<u32>{0, 200, 333});
    CHECK(KeysOf(spn.arrayOf("sequences").at(1)) == std::vector<u32>{0, 567, 1000});
    CHECK(KeysOf(spn.arrayOf("sequences").at(2)) == std::vector<u32>{0});

    const json::Value& snd = events.at(1);
    CHECK(snd.stringOf("kind") == "SND");
    CHECK(KeysOf(snd.arrayOf("sequences").at(1)) == std::vector<u32>{167, 167});

    const json::Value& spl = events.at(2);
    CHECK(spl.stringOf("kind") == "SPL");
    CHECK(spl.numberOf("global") == 0);
    CHECK(spl.arrayOf("sequences").size() == 0);
    CHECK(KeysOf(spl.arrayOf("globalKeys")) == std::vector<u32>{0, 250, 499});

    CHECK(events.at(5).stringOf("kind") == "unknown");
    CHECK(events.at(6).find("model") == nullptr);

    const std::vector<std::string>& r = result.report;
    const auto has = [&](const std::string& line) { return std::find(r.begin(), r.end(), line) != r.end(); };
    CHECK(has("event FPTxStep: no key in the exported clips: it never fires"));
    CHECK(has("event UBRxScar: no key in the exported clips: it never fires"));
    CHECK(has("event XYZxWhat: unknown kind: neither the viewer nor Unity fires it"));
    CHECK(has("event SPNxNope: SPN id 'Nope' is not in SpawnData.slk: the viewer spawns nothing, nor does Unity"));
    CHECK(has("event SNDxFoot: SND Foot: a signal only, Unity plays no sound (EffectPlayer.EventFired)"));
    CHECK(has("event SPLxBlot: SPL Blot: a signal only, Unity draws no splat (EffectPlayer.EventFired)"));
    CHECK(std::none_of(r.begin(), r.end(), [](const std::string& line) {
        return line.find("not exported in stage 1") != std::string::npos;
    }));

    // A kept clip list drops the others' keys.
    TempDir picked;
    UnityExportOptions options;
    options.clips = {ClipPick{0, false}, ClipPick{2, false}};
    Exported e2(uf::EventEffect());
    e2.provider.files["Textures\\Quad.blp"] = uf::SolidPng();
    REQUIRE(Export(e2, picked.path, options).ok);
    const json::Value doc2 = ReadJson(picked.path / "quad.effect.json");
    REQUIRE(doc2.arrayOf("events").at(0).arrayOf("sequences").size() == 1);
    CHECK(KeysOf(doc2.arrayOf("events").at(0).arrayOf("sequences").at(0)) == std::vector<u32>{0, 567, 1000});
    // No SpawnData.slk: said once.
    const auto& r2 = Export(e2, picked.path, options).report;
    CHECK(std::count(r2.begin(), r2.end(),
                     std::string("events SpawnData.slk: unreadable: no SPN spawns a model, the viewer's events need "
                                 "the same table")) == 1);
}

TEST_CASE("events: the player's firing equals the viewer's on every clip and clock", "[unity][events]") {
    Exported e(uf::EventEffect());
    UnityNodeTable table;
    UnityReport report;
    const std::vector<UnityEvent> events = BuildEvents(e.adapter, table, nullptr, report);
    const auto configs = e.adapter.GetEventObjects();
    const mdx::Model& model = e.adapter.SourceModel();
    std::mt19937 rng(7);
    std::uniform_int_distribution<i32> step(0, 90);

    for (usize i = 0; i < configs.size(); ++i) {
        if (configs[i].kind == renderer::model::EventObjectConfig::Kind::Unknown)
            continue;
        INFO(configs[i].name);
        if (events[i].global >= 0) {
            const i32 dur = static_cast<i32>(model.globalSequences[events[i].global]);
            i32 viewerLast = -1, playerLast = -1;
            i32 clock = 0;
            for (int k = 0; k < 3000; ++k) {
                clock += step(rng);
                const i32 frame = clock % dur;
                const i32 viewer = renderer::effects::CrossedKeyCount(configs[i].eventTrackTimes, viewerLast, frame, 0, dur - 1);
                const i32 player = renderer::effects::CrossedKeyCount(events[i].globalKeys, playerLast, frame, 0, dur - 1);
                viewerLast = playerLast = frame;
                REQUIRE(viewer == player);
            }
            continue;
        }
        for (usize q = 0; q < model.sequences.size(); ++q) {
            const mdx::Sequence& seq = model.sequences[q];
            const i32 start = static_cast<i32>(seq.intervalStart), end = static_cast<i32>(seq.intervalEnd);
            const i32 len = end - start;
            i32 viewerLast = start - 1;
            PlayerEventCursor player;
            i32 t = 0;
            i32 fired = 0;
            for (int k = 0; k < 2000; ++k) {
                t += step(rng);
                // As `WindowSequence` loops a clip: the window's start plus the time past it, modulo its length.
                const i32 rel = t % len;
                const i32 viewer =
                    renderer::effects::CrossedKeyCount(configs[i].eventTrackTimes, viewerLast, start + rel, start, end);
                viewerLast = start + rel;
                const i32 mine = player.Tick(events[i].sequences[q], rel, len);
                REQUIRE(viewer == mine);
                fired += mine;
            }
            if (!events[i].sequences[q].empty())
                CHECK(fired > 0);
        }
    }
}

TEST_CASE("child packages: keys, identities and relative paths", "[unity][children]") {
    std::set<std::string> taken;
    CHECK(ChildKey("Effects\\Blood.mdx", taken) == "Blood");
    CHECK(ChildKey("Other/blood.MDL", taken) == "blood_2");
    CHECK(ChildKey("Weird Name!.mdx", taken) == "Weird_Name_");
    CHECK(ChildKey("", taken) == "child");
    CHECK(ChildIdentity("Effects/Blood.MDL") == "effects\\blood.mdx");
    CHECK(ChildIdentity("effects\\blood.mdx") == ChildIdentity("Effects/Blood.MDL"));
}

TEST_CASE("child packages: chains, duplicates, cycles, MDL, missing and stale", "[unity][children]") {
    TempDir temp;
    std::ofstream(temp.path / "quad_Child_Stale.effect.json")
        << R"({"generator":"WhiteoutFlakes","parentEffect":"quad"})";
    std::ofstream(temp.path / "quad_Child_Own.effect.json") << R"({"generator":"WhiteoutFlakes"})";
    std::ofstream(temp.path / "quad_Child_Stale.prefab") << "keep";
    Exported e(uf::SpawnerEffect(
        {"Effects\\B.mdx", "Other\\B.mdx", "Effects\\Missing.mdx", "effects/b.mdl"}, {"other"}));
    mdx::Writer writer;
    e.provider.files["Textures\\Quad.blp"] = uf::SolidPng();
    e.provider.files["Splats\\SpawnData.slk"] = uf::SpawnDataSlk();
    // B spawns C, an MDL; C spawns B again, spelled otherwise.
    e.provider.files["Effects\\B.mdx"] = writer.write(uf::SpawnerEffect({"Effects\\C.mdl"}));
    e.provider.files["Effects\\C.mdl"] =
        writer.write(uf::SpawnerEffect({"Effects\\b.MDX"}), mdx::MDLXFormat::MDL);
    e.provider.files["Other\\B.mdx"] = writer.write(uf::SpawnerEffect({}));
    e.provider.files["Objects\\Other.mdx"] = writer.write(uf::QuadEffect());
    const UnityExportResult result = Export(e, temp.path);
    INFO(result.error);
    REQUIRE(result.ok);

    std::vector<std::string> folders;
    for (const fs::path& folder : result.children)
        folders.push_back(fs::relative(folder, temp.path).generic_string());
    // In the order finished: C before B, which spawns it.
    CHECK(folders == std::vector<std::string>{"quad_Child_C.effect.json", "quad_Child_B.effect.json",
                                             "quad_Child_B_2.effect.json", "quad_Child_Other.effect.json"});
    CHECK_FALSE(fs::exists(temp.path / "quad_Child_Stale.effect.json"));
    CHECK(fs::exists(temp.path / "quad_Child_Stale.prefab"));
    CHECK(fs::exists(temp.path / "quad_Child_Own.effect.json"));

    const json::Value root = ReadJson(temp.path / "quad.effect.json");
    const json::Value& modelEmitters = root.arrayOf("modelEmitters");
    REQUIRE(modelEmitters.size() == 4);
    CHECK(modelEmitters.at(0).stringOf("child") == "quad_Child_B.effect.json");
    CHECK(modelEmitters.at(1).stringOf("child") == "quad_Child_B_2.effect.json");
    CHECK(modelEmitters.at(2).find("child") == nullptr);
    CHECK(modelEmitters.at(3).stringOf("child") == "quad_Child_B.effect.json");
    CHECK(root.arrayOf("events").at(0).stringOf("child") == "quad_Child_Other.effect.json");
    // Root -> B -> C, and C's way back is cut.
    CHECK(root.find("modelEmitterBudget")->u32Of("depth") == 3);

    const json::Value b = ReadJson(temp.path / "quad_Child_B.effect.json");
    CHECK(b.arrayOf("modelEmitters").at(0).stringOf("child") == "quad_Child_C.effect.json");
    CHECK(fs::exists(temp.path / "quad_Child_B.fbx"));
    CHECK(fs::exists(temp.path / "quad_Child_B_Texture_Quad.png"));
    const json::Value c = ReadJson(temp.path / "quad_Child_C.effect.json");
    CHECK(c.arrayOf("modelEmitters").at(0).find("child") == nullptr);
    CHECK(ReadText(temp.path / "quad_Child_C_Report.txt").find("the cycle is cut here") != std::string::npos);

    const auto has = [&](const std::string& line) {
        return std::find(result.report.begin(), result.report.end(), line) != result.report.end();
    };
    CHECK(has("child model emitter Spawn2: 'Effects\\Missing.mdx' not found: nothing spawns in Unity"));

    // A second export into the same folder writes the same children and nothing more.
    const UnityExportResult again = Export(e, temp.path);
    REQUIRE(again.ok);
    CHECK(again.children.size() == 4);
    CHECK(fs::exists(temp.path / "quad_Child_Own.effect.json"));
}

TEST_CASE("batch: the list file, the folders and the summary", "[unity][batch]") {
    TempDir temp;
    fs::create_directories(temp.path / "lists");
    const fs::path list = temp.path / "lists" / "effects.txt";
    std::ofstream(list, std::ios::binary) << "\xEF\xBB\xBF# effects for the hero\r\n"
                                          << "  a/Fire.mdx  \r\n"
                                          << "\r\n"
                                          << "# a second comment\n"
                                          << "b/fire.mdl\n"
                                          << io::PathToUtf8(temp.path / "Ice.mdx") << "\n";
    std::string error;
    const std::vector<fs::path> models = ReadUnityExportList(list, error);
    CHECK(error.empty());
    REQUIRE(models.size() == 3);
    CHECK(models[0] == temp.path / "lists" / "a/Fire.mdx");
    CHECK(models[1] == temp.path / "lists" / "b/fire.mdl");
    CHECK(models[2] == temp.path / "Ice.mdx");
    CHECK(ReadUnityExportList(temp.path / "missing.txt", error).empty());
    CHECK_FALSE(error.empty());

    const fs::path out = temp.path / "out";
    CHECK(UnityBatchFolders(out, {fs::path("x/Fire.mdx")}) == std::vector<fs::path>{out});
    CHECK(UnityBatchFolders(out, models) == std::vector<fs::path>{out / "Fire", out / "fire_2", out / "Ice"});
    CHECK(UnityBatchSummary(2, 1) == "[unity] 2 exported, 1 failed");

    // The CLI: positionals and the list, in the order given.
    const std::string listArg = io::PathToUtf8(list);
    const cli::ParseResult parsed = cli::Parse(std::vector<std::string>{
        "first.mdx", "--export-unity", io::PathToUtf8(out), "--export-unity-list", listArg, "--unity-reference"});
    REQUIRE_FALSE(parsed.exitCode.has_value());
    CHECK(cli::SelectRunMode(parsed.options) == cli::RunMode::ExportUnity);
    CHECK(parsed.options.model == fs::path("first.mdx"));
    CHECK(parsed.options.extraModels == models);
    CHECK(parsed.options.convert.unity.reference);
    const cli::ParseResult listOnly = cli::Parse(std::vector<std::string>{"--export-unity-list", listArg});
    REQUIRE_FALSE(listOnly.exitCode.has_value());
    CHECK(listOnly.options.model == models[0]);
    CHECK(listOnly.options.extraModels.size() == 2);
    const cli::ParseResult missing =
        cli::Parse(std::vector<std::string>{"--export-unity-list", io::PathToUtf8(temp.path / "missing.txt")});
    REQUIRE(missing.exitCode.has_value());
    CHECK(*missing.exitCode == 1);
}
