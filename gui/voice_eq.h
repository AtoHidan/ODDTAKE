#pragma once

// Audition-only PCM16 equalization. Filters and gain calculations do not
// depend on Windows or on the voice synthesis provider.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <numbers>
#include <span>
#include <vector>

namespace oddtake::voiceeq {

inline constexpr int sampleRate = 24000;
inline constexpr int minLowCutHz=60,maxLowCutHz=180;
constexpr int lowCutFrequency(int hz) {return hz<=0?0:std::clamp(hz,minLowCutHz,maxLowCutHz);}
inline constexpr int minDb = -9, maxDb = 9;
inline constexpr double bassHz = 160.0, presenceHz = 3000.0, airHz = 6400.0;
inline constexpr double fullScale = 32768.0, peakTarget = 29204.0; // -1 dBFS

struct Settings {
    int lowCut = 0, bass = 0, presence = 0, air = 0;
    bool bypass = false;
};

inline bool active(const Settings& s) {
    return !s.bypass && (s.lowCut > 0 || s.bass || s.presence || s.air);
}

namespace detail {
enum class Kind { highPass, lowShelf, peak, highShelf };

struct Biquad {
    double b0{}, b1{}, b2{}, a1{}, a2{};
    double z1{}, z2{};
    double step(double x) {
        const double y = b0 * x + z1;
        z1 = b1 * x - a1 * y + z2;
        z2 = b2 * x - a2 * y;
        // Flush subnormal tails; they make filtering long quiet passages slow.
        if (std::abs(z1) < 1e-20) z1 = 0;
        if (std::abs(z2) < 1e-20) z2 = 0;
        return y;
    }
    double responseDb(double radians) const {
        const double c = std::cos(radians), s = std::sin(radians);
        const double c2 = std::cos(2 * radians), s2 = std::sin(2 * radians);
        const double numerator = std::hypot(b0 + b1*c + b2*c2, b1*s + b2*s2);
        const double denominator = std::hypot(1 + a1*c + a2*c2, a1*s + a2*s2);
        return 20 * std::log10(std::max(1e-12, numerator / denominator));
    }
};

inline Biquad design(Kind kind, double hz, double db = 0) {
    const double w = 2 * std::numbers::pi_v<double> * hz / sampleRate;
    const double cosine = std::cos(w), sine = std::sin(w);
    const double a = std::pow(10.0, db / 40);
    double b0{}, b1{}, b2{}, a0{}, a1{}, a2{};
    switch (kind) {
    case Kind::highPass: {  // Butterworth 12 dB/octave.
        const double alpha = sine / std::numbers::sqrt2_v<double>;
        b0 = b2 = (1 + cosine) / 2; b1 = -(1 + cosine);
        a0 = 1 + alpha; a1 = -2 * cosine; a2 = 1 - alpha;
        break;
    }
    case Kind::peak: {
        const double alpha = sine / (2 * 0.9);
        b0 = 1 + alpha*a; b1 = a1 = -2*cosine; b2 = 1 - alpha*a;
        a0 = 1 + alpha/a; a2 = 1 - alpha/a;
        break;
    }
    case Kind::lowShelf: { // Monotonic shelves (slope = 1).
        const double p = a + 1, m = a - 1, cross = std::sqrt(2*a) * sine;
        b0 = a*(p - m*cosine + cross); b1 = 2*a*(m - p*cosine); b2 = a*(p - m*cosine - cross);
        a0 = p + m*cosine + cross; a1 = -2*(m + p*cosine); a2 = p + m*cosine - cross;
        break;
    }
    case Kind::highShelf: {
        const double p = a + 1, m = a - 1, cross = std::sqrt(2*a) * sine;
        b0 = a*(p + m*cosine + cross); b1 = -2*a*(m + p*cosine); b2 = a*(p + m*cosine - cross);
        a0 = p - m*cosine + cross; a1 = 2*(m - p*cosine); a2 = p - m*cosine - cross;
        break;
    }
    }
    return {b0/a0, b1/a0, b2/a0, a1/a0, a2/a0};
}
struct Chain {
    std::array<Biquad, 4> filters{};
    std::size_t n = 0;

    explicit Chain(const Settings& s) {
        if (s.bypass) return;
        const int cutoff = lowCutFrequency(s.lowCut);
        if (cutoff) filters[n++] = design(Kind::highPass, cutoff);
        if (s.bass) filters[n++] = design(Kind::lowShelf, bassHz, std::clamp(s.bass, minDb, maxDb));
        if (s.presence) filters[n++] = design(Kind::peak, presenceHz, std::clamp(s.presence, minDb, maxDb));
        if (s.air) filters[n++] = design(Kind::highShelf, airHz, std::clamp(s.air, minDb, maxDb));
    }
    double step(double x) {
        for (std::size_t i = 0; i < n; ++i) x = filters[i].step(x);
        return x;
    }
    double responseDb(double hz) const {
        const double radians = 2 * std::numbers::pi_v<double> * hz / sampleRate;
        double db = 0;
        for (std::size_t i = 0; i < n; ++i) db += filters[i].responseDb(radians);
        return db;
    }
};
} // namespace detail

struct Response {
    detail::Chain chain;
    explicit Response(const Settings& s) : chain(s) {}
    double db(double hz) const { return chain.responseDb(hz); }
};

struct Processed {
    std::vector<std::int16_t> pcm;
    double trimDb = 0;
};

// Active processing uses a separate PCM buffer. Automatic headroom is a
// constant trim only when needed, never a limiter/compressor on the voice.
// For normal auditions this is one pass; an over-target take is re-filtered
// with the correct gain, so the intermediate cannot clip or require extra RAM.
inline Processed render(std::span<const std::int16_t> dry, const Settings& settings) {
    if (!active(settings)) return {{dry.begin(), dry.end()}, 0};
    Processed output{std::vector<std::int16_t>(dry.size()), 0};
    const detail::Chain base(settings);
    auto renderPass = [&](double gain) {
        auto chain = base;
        double peak = 0;
        for (std::size_t i = 0; i < dry.size(); ++i) {
            const double n = chain.step(double(dry[i])) * gain;
            peak = std::max(peak, std::abs(n));
            output.pcm[i] = static_cast<std::int16_t>(std::lround(std::clamp(n, -fullScale, fullScale - 1)));
        }
        return peak;
    };
    const double peak = renderPass(1);
    if (peak > peakTarget) {
        const double gain = peakTarget / peak;
        renderPass(gain);
        output.trimDb = 20 * std::log10(gain);
    }
    return output;
}
} // namespace oddtake::voiceeq
