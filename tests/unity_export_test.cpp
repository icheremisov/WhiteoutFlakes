// ============================================================================
// Export to Unity: the package ExportModelAsUnity writes for a hand-built model.
//
// Device-free: textures come from memory, every file lands in a temporary folder.
// ============================================================================

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "export/unity/unity_export.h"
#include "unity_export_fixtures.h"

#include "whiteout/flakes/util/path_utf8.h"

#include <whiteout/models/fbx/fbx.h>
#include <whiteout/models/gltf/json.h>

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iterator>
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
