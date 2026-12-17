#pragma once
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <limits>
#include <vector>
#include "Rng.h"

// Poomse Fracture: a glitch and corruption effect for any track.
//  - the GLITCH engine listens to the sound all the time and, on the grid of the song, breaks it: it stutters, freezes, reverses, scratches, scatters,
//    stops like a tape, drops an octave or climbs one, rolls, gates, smears. Which step is broken, and how, is decided by the version (the seed):
//    the same version breaks the same steps the same way.
//  - the CORRUPTION engine damages the signal like a digital medium would: crushed bits, decimation, a skipping disc, lost packets, flipped bits,
//    ring modulation, an old codec.
//  - four LFOs, synchronised to the tempo, can move any of the main settings.
namespace fr
{
inline uint32_t mixHash (uint32_t a, uint32_t b, uint32_t c, uint32_t d = 0)
{
    uint32_t h = a * 0x9E3779B1u ^ (b + 0x7F4A7C15u) * 0x85EBCA6Bu ^ (c + 0x165667B1u) * 0xC2B2AE35u ^ (d + 0x27D4EB2Fu) * 0x9E3779B1u;
    h ^= h >> 15; h *= 0x2C1B3C6Du; h ^= h >> 12; h *= 0x297A2D39u; h ^= h >> 15;
    return h;
}
inline float unitOf (uint32_t h) { return (float) (h >> 8) * (1.0f / 16777216.0f); }

enum Mode { Stutter = 0, Freeze, Reverse, Scratch, Scatter, TapeStop, OctDown, OctUp, Roll, Gate, Smear, numModes };
inline constexpr const char* kModeNames[numModes] = { "Stutter", "Freeze", "Reverse", "Scratch", "Scatter", "Tape stop", "Octave down", "Octave up", "Roll", "Gate", "Smear" };
enum Corrupt { Bits = 0, Decimate, CdSkip, Packets, BitFlip, Ring, Codec, numCorrupt };
inline constexpr const char* kCorruptNames[numCorrupt] = { "Crush", "Decimate", "Disc skip", "Lost packets", "Bit flip", "Ring", "Old codec" };
inline constexpr double kGridQ[4] = { 1.0, 0.5, 0.25, 0.125 };                     // a step, in quarter notes: 1/4, 1/8, 1/16, 1/32
inline constexpr const char* kGridNames[4] = { "1/4", "1/8", "1/16", "1/32" };
enum Target { TNone = 0, TGlitch, TLength, TCorrupt, TMix, TTone, TChaos, numTargets };
inline constexpr const char* kTargetNames[numTargets] = { "None", "Glitch", "Length", "Corrupt", "Mix", "Tone", "Chaos" };
inline constexpr double kLfoBeats[8] = { 32.0, 16.0, 8.0, 4.0, 2.0, 1.0, 0.5, 0.25 };
inline constexpr const char* kLfoRateNames[8] = { "8 bars", "4 bars", "2 bars", "1 bar", "1/2", "1/4", "1/8", "1/16" };
enum Shape { Sine = 0, Triangle, Saw, Square, Random, numShapes };
inline constexpr const char* kShapeNames[numShapes] = { "Sine", "Triangle", "Saw", "Square", "Random" };

struct LfoParams { int rate = 3; int shape = 0; float depth = 0.f; int target = 0; };

struct Params
{
    float glitch = 0.5f;      // how often a step is broken
    int mode = 0;             // 0 = all of them, 1.. = one of the modes (1 + Mode)
    int grid = 1;             // index into kGridQ
    float length = 0.4f;      // how many steps a glitch lasts
    float chaos = 0.3f;       // 0: the modes come one after the other, in order. 1: any mode, any length, any time
    int corrupt = 0;          // the kind of corruption
    float corruptAmt = 0.f;
    bool freeze = false;      // the input is not listened to any more: the last moments loop
    float mix = 1.f;          // 0 dry .. 1 everything goes through the effect
    float tone = 1.f;         // 1 = open
    int seed = 1;
    std::array<LfoParams, 4> lfo {};
};

struct EventLog { long step; int mode, steps; };

class Engine
{
public:
    static constexpr int ringSize = 64;

    void prepare (double sampleRate)
    {
        sr = sampleRate; N = (int) (14.0 * sr);
        for (auto& b : buf) b.assign ((size_t) N, 0.f);
        hist.assign (2, std::vector<float> ((size_t) (sr * 1.0), 0.f));
        reset();
    }
    void reset()
    {
        for (auto& b : buf) std::fill (b.begin(), b.end(), 0.f);
        for (auto& h : hist) std::fill (h.begin(), h.end(), 0.f);
        wi = 0; ev = Ev{}; lastStep = std::numeric_limits<long>::min(); counter = 0; sampleCount = 0;
        holdL = holdR = 0.f; dphase = 1.0; toneL = toneR = 0.f; skip = Skip{}; pkt = Pkt{};
        for (auto& r : ring) r.store (-1);
        eventsSeen.store (0);
    }
    void setLog (std::vector<EventLog>* l) { log = l; }

    void process (int num, const Params& base, double beat0, double bpm, const float* inL, const float* inR, float* outL, float* outR)
    {
        const double spb = sr * 60.0 / std::clamp (bpm, 20.0, 400.0);
        Params p = base;
        for (int i = 0; i < num; ++i)
        {
            const double beat = beat0 + (double) i / spb;
            if ((i & 31) == 0) modulate (base, p, beat);
            const double grid = kGridQ[std::clamp (p.grid, 0, 3)];
            const double S = std::min (spb * grid, (double) N / 12.0);

            // the memory listens, unless it is frozen
            if (! p.freeze) { buf[0][(size_t) (wi % N)] = inL[i]; buf[1][(size_t) (wi % N)] = inR[i]; ++wi; }

            // the grid: a new step begins
            const long step = (long) std::floor (beat / grid + 1e-9);
            if (step != lastStep)
            {
                const bool first = lastStep == std::numeric_limits<long>::min();
                lastStep = step;
                if (ev.on) { if (--ev.stepsLeft <= 0) ev.on = false; }
                if (! ev.on && ! first) maybeStart (step, p, S);
                pushRing (ev.on ? ev.mode : -1);                                    // what the interface shows: one cell per step
            }

            float l = inL[i], r = inR[i];
            if (! p.freeze && ev.on && ev.steps >= (1 << 19)) ev.on = false;          // the button is let go
            if (p.freeze && ! ev.on) startFreeze (S);
            if (ev.on) { float a, b; if (readEvent (p, S, inL[i], inR[i], a, b)) { l = a; r = b; } }

            // corruption, then the tone, then the mix
            histL (l, r);
            corruptStage (p, spb, l, r);
            if (p.tone < 0.995f)
            {
                const float fc = 300.f * std::pow (60.f, std::clamp (p.tone, 0.f, 1.f)), k = 1.f - std::exp (-6.2831853f * fc / (float) sr);
                toneL += k * (l - toneL); toneR += k * (r - toneR); l = toneL; r = toneR;
            }
            const float w = std::sin (std::clamp (p.mix, 0.f, 1.f) * 1.5707963f), d = std::cos (std::clamp (p.mix, 0.f, 1.f) * 1.5707963f);
            outL[i] = (p.mix >= 0.999f ? l : inL[i] * d + l * w);
            outR[i] = (p.mix >= 0.999f ? r : inR[i] * d + r * w);
            ++sampleCount;
        }
    }

    // what the interface shows: the mode of the last steps (-1 = nothing)
    int shownMode (int i) const { return ring[(size_t) (((eventsSeen.load() - 1 - i) % ringSize + ringSize) % ringSize)].load(); }
    int stepsSeen() const { return eventsSeen.load(); }
    bool eventOn() const { return ev.on; }
    int currentMode() const { return ev.on ? ev.mode : -1; }

private:
    struct Ev { bool on = false; int mode = 0, steps = 1, stepsLeft = 0, div = 1; double t = 0.0, D = 0.0, L = 0.0; long capEnd = 0; uint32_t h = 1; };
    struct Skip { bool on = false; long start = 0; int reps = 0; double len = 0.0; };
    struct Pkt { long idx = -1; int kind = 0; };

    // ---- the LFOs
    float lfoValue (const LfoParams& l, int index, double beat) const
    {
        const double ph = beat / kLfoBeats[std::clamp (l.rate, 0, 7)];
        const double f = ph - std::floor (ph);
        switch (std::clamp (l.shape, 0, 4))
        {
            case Sine:     return (float) std::sin (6.2831853 * ph);
            case Triangle: return (float) (f < 0.5 ? 4.0 * f - 1.0 : 3.0 - 4.0 * f);
            case Saw:      return (float) (2.0 * f - 1.0);
            case Square:   return f < 0.5 ? 1.f : -1.f;
            default:       return unitOf (mixHash (777u + (uint32_t) index, (uint32_t) (long) std::floor (ph), 3u)) * 2.f - 1.f;
        }
    }
    void modulate (const Params& b, Params& p, double beat) const
    {
        p = b;
        for (int i = 0; i < 4; ++i)
        {
            const auto& l = b.lfo[(size_t) i];
            if (l.target == TNone || l.depth <= 0.f) continue;
            const float v = l.depth * lfoValue (l, i, beat);
            switch (l.target)
            {
                case TGlitch:  p.glitch     = std::clamp (p.glitch + 0.8f * v, 0.f, 1.f); break;
                case TLength:  p.length     = std::clamp (p.length + 0.8f * v, 0.f, 1.f); break;
                case TCorrupt: p.corruptAmt = std::clamp (p.corruptAmt + 0.8f * v, 0.f, 1.f); break;
                case TMix:     p.mix        = std::clamp (p.mix + 0.6f * v, 0.f, 1.f); break;
                case TTone:    p.tone       = std::clamp (p.tone + 0.8f * v, 0.f, 1.f); break;
                case TChaos:   p.chaos      = std::clamp (p.chaos + 0.8f * v, 0.f, 1.f); break;
                default: break;
            }
        }
    }

    // ---- the glitch engine
    void maybeStart (long step, const Params& p, double S)
    {
        const uint32_t seed = (uint32_t) p.seed * 2654435761u + 31u;
        if (unitOf (mixHash (seed, (uint32_t) step, 1u)) >= p.glitch * p.glitch * 0.9f + p.glitch * 0.1f) return;
        int mode;
        if (p.mode > 0) mode = p.mode - 1;
        else
        {
            mode = (int) (counter % numModes);                                                              // in order...
            if (unitOf (mixHash (seed, (uint32_t) step, 2u)) < p.chaos) mode = (int) (mixHash (seed, (uint32_t) step, 3u) % (uint32_t) numModes);   // ...or not
        }
        static const int lens[4] = { 1, 1, 2, 4 };
        const float lf = std::clamp (p.length + p.chaos * 0.5f * (unitOf (mixHash (seed, (uint32_t) step, 4u)) - 0.3f), 0.f, 0.999f);
        int steps = lens[(int) (lf * 4.f)];
        if (mode == TapeStop || mode == OctUp || mode == OctDown) steps = std::max (steps, 2);
        ++counter;
        ev = Ev{};
        ev.on = true; ev.mode = mode; ev.steps = ev.stepsLeft = steps; ev.t = 0.0; ev.D = (double) steps * S;
        ev.capEnd = wi; ev.h = mixHash (seed, (uint32_t) step, 5u);
        ev.div = 1 << (int) (mixHash (seed, (uint32_t) step, 6u) % 4u);                                         // 1, 2, 4, 8
        if (ev.D > (double) N / 3.0) { ev.D = (double) N / 3.0; }
        if (log) log->push_back ({ step, mode, steps });
    }
    void startFreeze (double S)
    {
        ev = Ev{}; ev.on = true; ev.mode = Freeze; ev.steps = ev.stepsLeft = 1 << 20; ev.t = 0.0; ev.D = 1e12; ev.capEnd = wi; ev.h = 7u; (void) S;
    }
    void pushRing (int m) { const int c = eventsSeen.load(); ring[(size_t) (c % ringSize)].store (m); eventsSeen.store (c + 1); }

    float at (int ch, double pos) const
    {
        const double lo = (double) wi - (double) N + 4.0;
        if (pos < lo) pos = lo;
        const double fl = std::floor (pos); const float fr_ = (float) (pos - fl);
        const long i0 = (long) fl, i1 = i0 + 1;
        const float a = buf[(size_t) ch][(size_t) (((i0 % N) + N) % N)], b = buf[(size_t) ch][(size_t) (((i1 % N) + N) % N)];
        return a + (b - a) * fr_;
    }

    // one sample of the glitch: false = nothing (play the input)
    bool readEvent (const Params& p, double S, float inL, float inR, float& l, float& r)
    {
        (void) p;
        const double t = ev.t, D = ev.D;
        const double cap = (double) ev.capEnd;
        double pos = cap; bool gateMode = false; float gateGain = 1.f;
        float lx = 0.f, rx = 0.f; bool direct = false;
        switch (ev.mode)
        {
            case Stutter:
            {
                const double L = std::max (S / (double) ev.div, 0.012 * sr);
                pos = cap - L + std::fmod (t, L); break;
            }
            case Freeze:
            {
                const bool whole = ev.steps >= (1 << 19);                         // the Freeze button: a whole step loops
                const double L = std::max (whole ? S : S * 0.35, 0.025 * sr), x = std::fmod (t, L), fade = std::min (0.004 * sr, L * 0.2);
                pos = cap - L + x;
                if (x > L - fade)                                                  // the seam of the loop melts
                {
                    const float w = (float) ((x - (L - fade)) / fade);
                    const double posB = cap - L - fade + (x - (L - fade));
                    lx = at (0, pos) * (1.f - w) + at (0, posB) * w; rx = at (1, pos) * (1.f - w) + at (1, posB) * w; direct = true;
                }
                break;
            }
            case Reverse: pos = cap - 1.0 - std::fmod (t, S); break;
            case Scratch:
            {
                const double period = S * (0.8 + 0.4 * (double) (ev.h % 3u));
                pos = cap - 0.5 * S + 0.45 * S * std::sin (6.2831853 * t / period); break;
            }
            case Scatter:
            {
                const double C = std::max (S * 0.5, 0.03 * sr); const long j = (long) std::floor (t / C);
                const uint32_t idx = mixHash (ev.h, (uint32_t) j, 9u) % 8u;
                pos = cap - 8.0 * C + (double) idx * C + std::fmod (t, C); break;
            }
            case TapeStop:
            {
                const double T = 0.75 * D;                                         // the tape slows down and has stopped at 3/4 of the glitch
                pos = cap + (t <= T ? t - t * t / (2.0 * T) : T * 0.5);           // it lags behind the live sound more and more
                gateGain = (float) std::sqrt (std::clamp (1.0 - t / T, 0.0, 1.0)); gateMode = true;
                break;
            }
            case OctDown: pos = cap - 0.5 * D + 0.5 * t; break;
            case OctUp:   pos = cap - 2.0 * D + 2.0 * t; break;
            case Roll:
            {
                double segStart = 0.0, L = S * 0.5; int k = 0;
                while (segStart + L <= t && k < 40) { segStart += L; if (++k % 2 == 0) L = std::max (L * 0.5, 0.004 * sr); }
                pos = cap - L + (t - segStart); break;
            }
            case Gate:
            {
                const double slot = std::max (S * 0.25, 0.01 * sr); const long j = (long) std::floor (t / slot);
                const bool on = (mixHash (ev.h, (uint32_t) j, 11u) & 3u) != 0u; const double x = std::fmod (t, slot);
                gateGain = on ? 1.f : 0.f; const float edge = (float) std::min (1.0, x / (0.002 * sr)); gateGain *= on ? edge : 1.f;
                lx = inL * gateGain; rx = inR * gateGain; direct = true; break;
            }
            case Smear:
            {
                const double G = 0.07 * sr, hop = G / 4.0; const long base = (long) std::floor (t / hop);
                float sl = 0.f, sr_ = 0.f;
                for (int j = 0; j < 4; ++j)
                {
                    const long g = base - j; const double u = t - (double) g * hop; if (u < 0.0 || u >= G) continue;
                    const float w = 0.5f - 0.5f * (float) std::cos (6.2831853 * u / G);
                    const double src = cap - 2.0 * S * (double) unitOf (mixHash (ev.h, (uint32_t) g, 13u)) - G + u;
                    sl += at (0, src) * w; sr_ += at (1, src) * w;
                }
                lx = 0.5f * sl; rx = 0.5f * sr_; direct = true; break;
            }
            default: break;
        }
        if (! direct) { lx = at (0, pos); rx = at (1, pos); }
        if (gateMode) { lx *= gateGain; rx *= gateGain; }

        // in and out of the glitch without a click
        const float fadeIn = (float) std::min (1.0, t / (0.002 * sr + 1.0));
        const float fadeOut = (float) std::min (1.0, (D - t) / (0.003 * sr + 1.0));
        const float a = std::clamp (std::min (fadeIn, fadeOut), 0.f, 1.f);
        l = inL * (1.f - a) + lx * a; r = inR * (1.f - a) + rx * a;
        ev.t += 1.0;
        if (ev.t >= D && ev.steps < (1 << 19)) ev.on = false;
        return true;
    }

    // ---- the corruption engine
    void histL (float l, float r)
    {
        const size_t n = hist[0].size(); const size_t k = (size_t) (sampleCount % (long) n);
        hist[0][k] = l; hist[1][k] = r;
    }
    float histAt (int ch, long back) const { const long n = (long) hist[0].size(); return hist[(size_t) ch][(size_t) ((((sampleCount - back) % n) + n) % n)]; }

    void corruptStage (const Params& p, double spb, float& l, float& r)
    {
        const float a = std::clamp (p.corruptAmt, 0.f, 1.f);
        if (a <= 0.001f) return;
        switch (std::clamp (p.corrupt, 0, numCorrupt - 1))
        {
            case Bits:
            {
                const float bitsN = 16.f - a * 14.f, q = std::pow (2.f, bitsN - 1.f);
                l = std::round (l * q) / q; r = std::round (r * q) / q; break;
            }
            case Decimate:
            {
                dphase += 1.0;
                const double div = 1.0 + (double) a * (double) a * 90.0;
                if (dphase >= div) { dphase -= div; holdL = l; holdR = r; }
                l = holdL; r = holdR; break;
            }
            case CdSkip:
            {
                // now and then the disc sticks: the last few milliseconds come round again
                const long slot = (long) (spb * 0.25);
                if (! skip.on && slot > 0 && sampleCount % slot == 0)
                {
                    const long k = sampleCount / slot;
                    if (unitOf (mixHash ((uint32_t) p.seed, (uint32_t) k, 21u)) < a * 0.55f)
                    {
                        skip.on = true; skip.start = sampleCount; skip.len = (0.012 + 0.05 * (double) unitOf (mixHash ((uint32_t) p.seed, (uint32_t) k, 22u))) * sr;
                        skip.reps = 2 + (int) (mixHash ((uint32_t) p.seed, (uint32_t) k, 23u) % 5u);
                    }
                }
                if (skip.on)
                {
                    const double t = (double) (sampleCount - skip.start);
                    if (t >= skip.len * skip.reps) skip.on = false;
                    else { const double x = std::fmod (t, skip.len); const long back = (long) (t + skip.len - x); l = histAt (0, back); r = histAt (1, back); }
                }
                break;
            }
            case Packets:
            {
                const long plen = (long) (sr * 0.02);
                const long idx = sampleCount / std::max (1L, plen);
                if (idx != pkt.idx)
                {
                    pkt.idx = idx;
                    const float u = unitOf (mixHash ((uint32_t) p.seed, (uint32_t) idx, 31u));
                    pkt.kind = u < a * 0.4f ? (unitOf (mixHash ((uint32_t) p.seed, (uint32_t) idx, 32u)) < 0.5f ? 1 : 2) : 0;
                }
                if (pkt.kind == 1) { l = 0.f; r = 0.f; }                                            // lost
                else if (pkt.kind == 2) { l = histAt (0, plen); r = histAt (1, plen); }             // the last packet again
                break;
            }
            case BitFlip:
            {
                auto flip = [&] (float x, uint32_t salt)
                {
                    int v = (int) std::lround (std::clamp (x, -1.f, 1.f) * 32767.f);
                    const int bitsUsed = 1 + (int) (a * 12.f);
                    const uint32_t h = mixHash ((uint32_t) p.seed, (uint32_t) (sampleCount >> 2), salt);
                    v ^= (int) (h & ((1u << bitsUsed) - 1u));
                    if (a > 0.6f && (h >> 24) == 0u) v ^= 0x4000;                                 // and a bit of the top goes wrong, now and then
                    return (float) v / 32767.f;
                };
                l = flip (l, 41u); r = flip (r, 42u); break;
            }
            case Ring:
            {
                const double f = 60.0 + 2400.0 * (double) a * (double) a;
                const float m = (float) std::sin (6.2831853 * f * (double) sampleCount / sr);
                const float w = 0.35f + 0.65f * a;
                l = l * (1.f - w) + l * m * w; r = r * (1.f - w) + r * m * w; break;
            }
            default:                                                                               // an old codec: companded, coarse, and narrow
            {
                const float mu = 255.f, bitsN = 8.f - a * 5.f, lev = std::pow (2.f, bitsN);
                auto codec = [&] (float x)
                {
                    const float s = x < 0.f ? -1.f : 1.f, c = std::log (1.f + mu * std::min (1.f, std::abs (x))) / std::log (1.f + mu);
                    const float qd = std::round (c * lev) / lev;
                    return s * (std::pow (1.f + mu, qd) - 1.f) / mu;
                };
                l = codec (l); r = codec (r);
                const float k = 1.f - std::exp (-6.2831853f * (9000.f - 7500.f * a) / (float) sr);
                toneCl += k * (l - toneCl); toneCr += k * (r - toneCr); l = toneCl; r = toneCr; break;
            }
        }
    }

    double sr = 48000.0, dphase = 1.0;
    int N = 1;
    long wi = 0, sampleCount = 0, counter = 0, lastStep = std::numeric_limits<long>::min();
    std::array<std::vector<float>, 2> buf;
    std::vector<std::vector<float>> hist;
    Ev ev; Skip skip; Pkt pkt;
    float holdL = 0.f, holdR = 0.f, toneL = 0.f, toneR = 0.f, toneCl = 0.f, toneCr = 0.f;
    std::vector<EventLog>* log = nullptr;
    std::array<std::atomic<int>, ringSize> ring {};
    std::atomic<int> eventsSeen { 0 };
};
} // namespace fr
