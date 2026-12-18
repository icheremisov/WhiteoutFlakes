#include "unity_events.h"
#include "unity_nodes.h"
#include "unity_report.h"

#include "io/mdx_model_adapter.h"
#include "io/slk.h"
#include "whiteout/flakes/content_provider.h"
#include "whiteout/flakes/model_types.h"

#include <whiteout/models/mdx/mdx.h>

#include <algorithm>
#include <cctype>

namespace whiteout::flakes::tools::unity_export {

namespace {

namespace json = ::whiteout::models::gltf::json;
using Kind = renderer::model::EventObjectConfig::Kind;

const char* KindName(Kind kind) {
    switch (kind) {
    case Kind::SPN:
        return "SPN";
    case Kind::SPL:
        return "SPL";
    case Kind::UBR:
        return "UBR";
    case Kind::FPT:
        return "FPT";
    case Kind::SND:
        return "SND";
    default:
        return "unknown";
    }
}

std::string Lower(std::string_view s) {
    std::string out(s);
    for (char& c : out)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

std::string Trimmed(std::string_view s) {
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t'))
        s.remove_suffix(1);
    return std::string(s);
}

json::Value Keys(const std::vector<u32>& keys) {
    json::Value out = json::Value::array();
    for (u32 k : keys)
        out.push(json::Value::number(static_cast<f64>(k)));
    return out;
}

} // namespace

std::vector<std::string> SpawnModels(const std::vector<u8>& slk, const std::vector<std::string>& ids) {
    std::vector<std::string> out(ids.size());
    const io::SlkTable t = io::ParseSlk(std::span<const u8>(slk.data(), slk.size()));
    i32 colModel = t.FindColumn("Model");
    if (colModel < 0)
        return out;
    for (usize r = 1; r < t.RowCount(); ++r) {
        const std::string id = Lower(Trimmed(t.Cell(r, 0)));
        std::string model(t.Cell(r, colModel));
        if (id.empty() || model.empty())
            continue;
        if (model.size() >= 4 && Lower(model.substr(model.size() - 4)) == ".mdl")
            model.back() = 'x';
        // A later row of the same id wins, as the viewer's insert_or_assign.
        for (usize i = 0; i < ids.size(); ++i)
            if (Lower(ids[i]) == id)
                out[i] = model;
    }
    return out;
}

std::vector<UnityEvent> BuildEvents(const io::MdxModelAdapter& adapter, const UnityNodeTable& table,
                                    io::IContentProvider* provider, UnityReport& report,
                                    const UnityExportOptions& options) {
    const mdx::Model& model = adapter.SourceModel();
    std::vector<UnityEvent> out;
    if (model.eventObjects.empty())
        return out;
    const std::vector<renderer::model::EventObjectConfig> configs =
        const_cast<io::MdxModelAdapter&>(adapter).GetEventObjects();
    const std::vector<u32>& globals = model.globalSequences;

    std::vector<std::string> spnIds;
    for (const auto& cfg : configs) {
        if (cfg.kind == Kind::SPN)
            spnIds.push_back(cfg.id);
    }
    std::vector<std::string> spnModels(spnIds.size());
    bool slkRead = false;
    if (!spnIds.empty() && provider) {
        if (auto bytes = provider->ReadFile("Splats\\SpawnData.slk", nullptr)) {
            spnModels = SpawnModels(*bytes, spnIds);
            slkRead = true;
        }
    }
    if (!spnIds.empty() && !slkRead)
        report.Add("events", "SpawnData.slk",
                   "unreadable: no SPN spawns a model, the viewer's events need the same table");

    usize spn = 0;
    for (usize i = 0; i < configs.size(); ++i) {
        const auto& cfg = configs[i];
        const mdx::EventObject& source = model.eventObjects[i];
        UnityEvent e;
        e.name = cfg.name;
        e.kind = KindName(cfg.kind);
        e.id = cfg.id;
        if (const auto found = table.byObjectId.find(source.node.objectId); found != table.byObjectId.end())
            e.node = table.nodes[found->second].name;
        if (cfg.kind == Kind::SPN)
            e.model = spnModels[spn++];

        bool fires = false;
        if (cfg.globalSequenceId != 0xFFFFFFFFu && cfg.globalSequenceId < globals.size()) {
            e.global = static_cast<i32>(cfg.globalSequenceId);
            const u32 length = globals[cfg.globalSequenceId];
            // `EventEmitterPool::Tick` skips a zero-length clock; its window is [0, length - 1].
            for (u32 t : cfg.eventTrackTimes)
                if (length > 0 && t < length)
                    e.globalKeys.push_back(t);
            fires = !e.globalKeys.empty();
        } else {
            for (u32 q = 0; q < model.sequences.size(); ++q) {
                bool keep = true;
                for (const ClipPick& pick : options.clips)
                    if (pick.clip == q)
                        keep = pick.keep;
                if (!keep)
                    continue;
                const mdx::Sequence& seq = model.sequences[q];
                const u32 start = seq.intervalStart;
                const u32 end = std::max(seq.intervalEnd, seq.intervalStart);
                std::vector<u32> keys;
                for (u32 t : cfg.eventTrackTimes)
                    if (t >= start && t <= end)
                        keys.push_back(t - start);
                std::sort(keys.begin(), keys.end());
                fires = fires || !keys.empty();
                e.sequences.push_back(std::move(keys));
            }
        }

        if (cfg.kind == Kind::Unknown)
            report.Add("event", e.name, "unknown kind: neither the viewer nor Unity fires it");
        else if (!fires)
            report.Add("event", e.name, "no key in the exported clips: it never fires");
        else if (cfg.kind == Kind::SPN && e.model.empty() && slkRead)
            report.Add("event", e.name,
                       "SPN id '" + e.id + "' is not in SpawnData.slk: the viewer spawns nothing, nor does Unity");
        else if (cfg.kind == Kind::SPL || cfg.kind == Kind::UBR || cfg.kind == Kind::FPT)
            report.Add("event", e.name, std::string(e.kind) + " " + e.id +
                                            ": a signal only, Unity draws no splat (Wc3EffectPlayer.EventFired)");
        else if (cfg.kind == Kind::SND)
            report.Add("event", e.name,
                       "SND " + e.id + ": a signal only, Unity plays no sound (Wc3EffectPlayer.EventFired)");
        out.push_back(std::move(e));
    }
    return out;
}

json::Value EventsJson(const std::vector<UnityEvent>& events) {
    json::Value out = json::Value::array();
    for (const UnityEvent& e : events) {
        json::Value v = json::Value::object();
        v.set("name", json::Value::string(e.name));
        v.set("kind", json::Value::string(e.kind));
        v.set("id", json::Value::string(e.id));
        v.set("node", json::Value::string(e.node));
        v.set("global", json::Value::number(e.global));
        json::Value sequences = json::Value::array();
        for (const std::vector<u32>& keys : e.sequences)
            sequences.push(Keys(keys));
        v.set("sequences", std::move(sequences));
        v.set("globalKeys", Keys(e.globalKeys));
        if (!e.model.empty())
            v.set("model", json::Value::string(e.model));
        if (!e.child.empty())
            v.set("child", json::Value::string(e.child));
        out.push(std::move(v));
    }
    return out;
}

} // namespace whiteout::flakes::tools::unity_export
