// ============================================================================
// Export to Unity: the package ExportModelAsUnity writes for a hand-built model.
//
// Device-free: textures come from memory, every file lands in a temporary folder.
// ============================================================================

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "export/unity/unity_curves.h"
#include "export/unity/unity_export.h"
#include "export/unity/unity_nodes.h"
#include "export/unity/unity_space.h"
#include "io/mdx_animation.h"
#include "unity_curve_eval.h"
#include "unity_export_fixtures.h"

#include "whiteout/flakes/util/path_utf8.h"

#include <whiteout/models/fbx/fbx.h>
#include <whiteout/models/gltf/json.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <random>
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

UnityExportResult Export(Exported& e, const fs::path& folder) {
    ExportSubject subject;
    subject.source = &e.adapter;
    subject.provider = &e.provider;
    subject.outPath = folder;
    subject.modelName = "quad";
    return ExportModelAsUnity(subject, UnityExportOptions{});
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

TEST_CASE("package has fbx, wc3fx, png and report", "[unity]") {
    TempDir temp;
    Exported e(uf::QuadEffect());
    e.provider.files["Textures\\Quad.blp"] = uf::SolidPng();
    const UnityExportResult result = Export(e, temp.path);
    INFO(result.error);
    REQUIRE(result.ok);
    CHECK(result.folder == temp.path);

    REQUIRE(fs::exists(temp.path / "quad.fbx"));
    REQUIRE(fs::exists(temp.path / "quad.wc3fx"));
    REQUIRE(fs::exists(temp.path / "report.txt"));
    CHECK(PngsIn(temp.path / "textures") == std::vector<std::string>{"Quad.png"});

    const json::Value doc = ReadJson(temp.path / "quad.wc3fx");
    CHECK(doc.u32Of("schemaVersion") == 1);
    CHECK(doc.stringOf("generator") == "WhiteoutFlakes");
    CHECK(doc.f32Of("unitScale") == Approx(1.0 / 128.0));
    for (const char* key : {"textures", "nodes", "geosets", "layers", "sequences", "globalSequences", "cameras", "report"})
        CHECK(doc.arrayOf(key).isArray());

    // Bind pose only: the animation lives in the .wc3fx.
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
        CHECK(PngsIn(temp.path / "textures") == std::vector<std::string>{"Quad.png", "Quad2.png"});
    }
    std::ofstream(temp.path / "textures" / "keep.txt") << "mine";
    Exported one(uf::QuadEffect(1));
    one.provider.files["Textures\\Quad.blp"] = uf::SolidPng();
    REQUIRE(Export(one, temp.path).ok);

    CHECK(PngsIn(temp.path / "textures") == std::vector<std::string>{"Quad.png"});
    CHECK(fs::exists(temp.path / "textures" / "keep.txt"));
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
    const std::string text = ReadText(temp.path / "report.txt");
    CHECK(text.find("Textures\\Quad.blp") != std::string::npos);
    const json::Value doc = ReadJson(temp.path / "quad.wc3fx");
    std::vector<std::string> lines;
    for (usize i = 0; i < doc.arrayOf("report").size(); ++i)
        lines.push_back(doc.arrayOf("report").at(i).asString());
    CHECK(mentions(lines));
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
    CHECK(ReadJson(temp.path / "quad.wc3fx").boolOf("uvFlipV") == flipped);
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

TEST_CASE("emitters are listed as not exported", "[unity]") {
    TempDir temp;
    Exported e(uf::QuadEffectWithEmitters());
    e.provider.files["Textures\\Quad.blp"] = uf::SolidPng();
    const UnityExportResult result = Export(e, temp.path);
    REQUIRE(result.ok);
    const auto has = [&](const std::string& line) {
        return std::find(result.report.begin(), result.report.end(), line) != result.report.end();
    };
    CHECK(has("node PE2 Sparks: not exported in stage 1"));
    CHECK(has("node ribbon Trail: not exported in stage 1"));
    CHECK(ReadText(temp.path / "report.txt").find("ribbon Trail: not exported in stage 1") != std::string::npos);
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
    const json::Value doc = ReadJson(temp.path / "quad.wc3fx");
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
    const json::Value doc = ReadJson(temp.path / "quad.wc3fx");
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
    const json::Value doc = ReadJson(temp.path / "quad.wc3fx");
    const json::Value& geosets = doc.arrayOf("geosets");
    REQUIRE(geosets.size() == 1);
    const auto models = FbxModels(ReadFbx(temp.path / "quad.fbx"));
    for (usize g = 0; g < geosets.size(); ++g) {
        const std::string mesh = geosets.at(g).stringOf("mesh");
        CHECK(std::any_of(models.begin(), models.end(),
                          [&](const auto& m) { return m.first == mesh && m.second == "Mesh"; }));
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
    const json::Value doc = ReadJson(temp.path / "quad.wc3fx");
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
