#include "unity_gamma.h"

#include "renderer/bls/bls_mat_params.h"
#include "renderer/bls/bls_pso_builder.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace whiteout::flakes::tools::unity_export {

namespace {

using renderer::bls::GxMatAlpha;

f64 Lin(f64 g) {
    return g <= 0.04045 ? g / 12.92 : std::pow((g + 0.055) / 1.055, 2.4);
}

f64 Gam(f64 l) {
    return l <= 0.0031308 ? l * 12.92 : 1.055 * std::pow(l, 1.0 / 2.4) - 0.055;
}

/// A blend factor on grey source @p s of alpha @p a over an opaque grey @p d.
f64 Factor(gfx::BlendFactor f, f64 s, f64 a, f64 d) {
    using F = gfx::BlendFactor;
    switch (f) {
    case F::Zero:
        return 0;
    case F::One:
        return 1;
    case F::SrcAlpha:
        return a;
    case F::InvSrcAlpha:
        return 1 - a;
    case F::SrcColor:
        return s;
    case F::DstColor:
        return d;
    case F::InvSrcColor:
        return 1 - s;
    case F::InvDstColor:
        return 1 - d;
    case F::DstAlpha:
        return 1;
    case F::InvDstAlpha:
        return 0;
    }
    return 0;
}

/// Warcraft III's result: the renderer's blend state, applied to gamma values.
f64 Reference(const gfx::BlendDesc& blend, f64 s, f64 a, f64 d) {
    if (!blend.enable)
        return s;
    return std::clamp(s * Factor(blend.srcColor, s, a, d) + d * Factor(blend.dstColor, s, a, d), 0.0, 1.0);
}

/// What the `EffectKit/Layer` shader and its linear blend make of it (spec §6.10).
f64 Emulated(GxMatAlpha mode, f64 s, f64 a, f64 d, f64 b) {
    f64 l = 0;
    switch (mode) {
    case GxMatAlpha::Opaque:
    case GxMatAlpha::AlphaKey:
        l = Lin(s);
        break;
    case GxMatAlpha::Modulate:
        l = Lin(d) * Lin(s);
        break;
    case GxMatAlpha::Modulate2X:
        l = Lin(d) * Lin(2 * s);
        break;
    case GxMatAlpha::Add:
        l = Lin(d) + Lin(b + s * a) - Lin(b);
        break;
    case GxMatAlpha::AddNoAlpha:
        l = Lin(d) + Lin(b + s) - Lin(b);
        break;
    case GxMatAlpha::Blend:
    case GxMatAlpha::BlendKeepDst:
        l = Lin(d) * (1 - a) + Lin(s) * a;
        break;
    case GxMatAlpha::PremulBlend:
        l = Lin(d) * (1 - a) + Lin(s);
        break;
    }
    return Gam(std::clamp(l, 0.0, 1.0));
}

} // namespace

f32 SrgbToLinear(f32 g) {
    return static_cast<f32>(Lin(g));
}

f32 LinearToSrgb(f32 l) {
    return static_cast<f32>(Gam(l));
}

f32 Wc3GammaBlend(GxMatAlpha mode, f32 source, f32 alpha, f32 background) {
    return static_cast<f32>(Reference(renderer::bls::BlendFor(mode), source, alpha, background));
}

GammaError EstimateGammaError(GxMatAlpha mode, f32 background, f32 fittedBackground) {
    const gfx::BlendDesc blend = renderer::bls::BlendFor(mode);
    constexpr int kSteps = 32;
    f64 worst = 0, sum = 0;
    for (int i = 0; i <= kSteps; ++i)
        for (int k = 0; k <= kSteps; ++k) {
            const f64 s = static_cast<f64>(i) / kSteps;
            const f64 a = static_cast<f64>(k) / kSteps;
            const f64 diff = std::abs(Emulated(mode, s, a, background, fittedBackground) -
                                      Reference(blend, s, a, background)) * 255.0;
            worst = std::max(worst, diff);
            sum += diff;
        }
    return {static_cast<f32>(worst), static_cast<f32>(sum / ((kSteps + 1) * (kSteps + 1)))};
}

std::string GammaReportLine(GxMatAlpha mode, f32 fittedBackground) {
    std::string text = "gamma blend emulated in linear, error in 8-bit steps (max/mean):";
    const f32 backgrounds[3] = {0.0f, fittedBackground, 0.5f};
    for (usize i = 0; i < 3; ++i) {
        const GammaError e = EstimateGammaError(mode, backgrounds[i], fittedBackground);
        char buffer[96];
        std::snprintf(buffer, sizeof(buffer), "%s background %.2f: %.2f/%.2f", i == 0 ? "" : ";", backgrounds[i],
                      e.maxAbs8, e.mean8);
        text += buffer;
    }
    if (mode == GxMatAlpha::Modulate2X)
        text += "; needs an HDR colour target (values > 1)";
    return text;
}

} // namespace whiteout::flakes::tools::unity_export
