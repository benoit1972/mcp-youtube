#include "../Source/Dsp/Engine.h"
#include <cstdio>
#include <map>
#include <set>
static int failures = 0;
#define CHECK(c) do { if (!(c)) { std::printf ("FAIL: %s (line %d)\n", #c, __LINE__); ++failures; } } while (0)
using namespace fr;
static const double kSr = 48000.0, kBpm = 120.0;       // at 120 bpm a 1/8 step is 12000 samples

struct Out { std::vector<float> in, L, R; std::vector<EventLog> log; };
template <class F>
static Out run (const Params& p, double seconds, F gen, int block = 512, double bpm = kBpm)
{
    Engine e; e.prepare (kSr); Out o; e.setLog (&o.log);
    const int total = (int) (seconds * kSr);
    std::vector<float> a ((size_t) block), b ((size_t) block), l ((size_t) block), r ((size_t) block);
    double beat = 0.0;
    for (int off = 0; off < total; off += block)
    {
        const int n = std::min (block, total - off);
        for (int i = 0; i < n; ++i) a[(size_t) i] = b[(size_t) i] = gen (off + i);
        e.process (n, p, beat, bpm, a.data(), b.data(), l.data(), r.data());
        beat += (double) n / (kSr * 60.0 / bpm);
        o.in.insert (o.in.end(), a.begin(), a.begin() + n); o.L.insert (o.L.end(), l.begin(), l.begin() + n); o.R.insert (o.R.end(), r.begin(), r.begin() + n);
    }
    return o;
}
static auto noise (uint32_t seed = 5) { return [seed] (long i) { return 0.6f * (unitOf (mixHash (seed, (uint32_t) i, 1u)) * 2.f - 1.f); }; }
static auto sine (double hz, float a = 0.5f) { return [hz, a] (long i) { return a * (float) std::sin (6.283185307 * hz * (double) i / kSr); }; }
static float peakOf (const std::vector<float>& v) { float m = 0; for (float x : v) { if (! std::isfinite (x)) return 1e9f; m = std::max (m, std::abs (x)); } return m; }
static double mag (const std::vector<float>& v, double f, size_t from, size_t to) { double re = 0, im = 0; const double w = 6.283185307 * f / kSr; for (size_t i = from; i < to; i += 2) { re += v[i] * std::cos (w * (double) i); im += v[i] * std::sin (w * (double) i); } return std::sqrt (re * re + im * im); }
static double peakFreq (const std::vector<float>& v, size_t from, size_t to) { double b = 0, bf = 0; for (double f = 80; f < 2400; f += 4) { const double m = mag (v, f, from, to); if (m > b) { b = m; bf = f; } } return bf; }
static int crossings (const std::vector<float>& v, size_t from, size_t to) { int c = 0; for (size_t i = from + 1; i < to; ++i) if (v[i - 1] <= 0.f && v[i] > 0.f) ++c; return c; }
static Params base() { Params p; p.glitch = 1.f; p.chaos = 0.f; p.length = 0.f; p.corruptAmt = 0.f; p.mix = 1.f; p.tone = 1.f; p.seed = 3; return p; }

int main()
{
    // nothing to do, nothing done: the sound goes through untouched
    {
        Params p = base(); p.glitch = 0.f; const auto o = run (p, 4.0, noise());
        CHECK (o.L == o.in && o.R == o.in && o.log.empty());
        Params q = base(); q.mix = 0.f; const auto o2 = run (q, 4.0, noise()); CHECK (o2.L == o2.in);
    }
    // written, not random; and the size of the blocks changes nothing
    {
        Params p = base(); p.mode = 0; p.chaos = 0.8f; p.glitch = 0.7f; p.corruptAmt = 0.4f; p.corrupt = CdSkip;
        const auto a = run (p, 8.0, noise()), b = run (p, 8.0, noise(), 64), c = run (p, 8.0, noise(), 4096); Params q = p; q.seed = 4; const auto d = run (q, 8.0, noise());
        CHECK (a.L == b.L && a.L == c.L); CHECK (a.L != d.L);
    }
    // a glitch starts on the grid, and not before: the sound is untouched until the step begins
    {
        Params p = base(); p.glitch = 0.5f; const auto o = run (p, 12.0, noise());
        CHECK (o.log.size() > 5);
        const long S = 12000;
        for (const auto& e : o.log) { const long s0 = e.step * S; CHECK (s0 + 1 < (long) o.L.size()); }
        const long s0 = o.log.front().step * S; bool same = true; for (long i = 0; i < s0; ++i) same = same && o.L[(size_t) i] == o.in[(size_t) i]; CHECK (same);
        std::printf ("%zu glitches in 12 s; the first one at step %ld\n", o.log.size(), o.log.front().step);
    }
    // the modes
    const long S = 12000;
    auto firstOf = [&] (const Out& o) { return o.log.front(); };
    {   // Reverse: the last step comes back backwards
        Params p = base(); p.mode = 1 + Reverse; const auto o = run (p, 3.0, noise()); const auto e = firstOf (o); const long s0 = e.step * S;
        int ok = 0, tot = 0; for (long t = 200; t < S - 200; ++t) { ++tot; ok += std::abs (o.L[(size_t) (s0 + t)] - o.in[(size_t) (s0 - t)]) < 1e-5f; }
        CHECK (ok == tot);
    }
    {   // Stutter: a slice that repeats
        Params p = base(); p.mode = 1 + Stutter; const auto o = run (p, 3.0, noise()); const auto e = firstOf (o); const long s0 = e.step * S;
        bool found = false; for (int div : { 1, 2, 4, 8 }) { const long L = std::max (S / div, (long) (0.012 * kSr)); if (L * 2 > S) continue; bool ok = true; for (long t = 300; t < S - L - 300; t += 7) ok = ok && std::abs (o.L[(size_t) (s0 + t)] - o.L[(size_t) (s0 + t + L)]) < 1e-5f; found = found || ok; }
        if (S >= 2 * (long) (0.012 * kSr)) CHECK (found || e.steps == 1);
    }
    {   // Freeze: a short loop
        Params p = base(); p.mode = 1 + Freeze; const auto o = run (p, 3.0, noise()); const auto e = firstOf (o); const long s0 = e.step * S; const long L = (long) (S * 0.35);
        int ok = 0, tot = 0; for (long t = 300; t < L - 300; t += 5) { ++tot; ok += std::abs (o.L[(size_t) (s0 + t)] - o.L[(size_t) (s0 + t + L)]) < 1e-5f; }
        CHECK (ok == tot);
    }
    {   // the pitch modes
        Params p = base(); p.mode = 1 + OctDown; p.length = 0.5f; auto o = run (p, 4.0, sine (440)); auto e = firstOf (o); long s0 = e.step * S;
        const double fd = peakFreq (o.L, (size_t) (s0 + 3000), (size_t) (s0 + e.steps * S - 3000)); std::printf ("octave down: %.0f Hz\n", fd); CHECK (std::abs (fd - 220) < 12);
        p.mode = 1 + OctUp; o = run (p, 4.0, sine (440)); e = firstOf (o); s0 = e.step * S;
        const double fu = peakFreq (o.L, (size_t) (s0 + 3000), (size_t) (s0 + e.steps * S - 3000)); std::printf ("octave up: %.0f Hz\n", fu); CHECK (std::abs (fu - 880) < 20);
        p.mode = 1 + TapeStop; o = run (p, 4.0, sine (440)); e = firstOf (o); s0 = e.step * S; const long D = e.steps * S;
        const int c1 = crossings (o.L, (size_t) s0, (size_t) (s0 + D / 4)), c2 = crossings (o.L, (size_t) (s0 + D / 2), (size_t) (s0 + 3 * D / 4));
        std::printf ("tape stop: %d crossings in the first quarter, %d in the third\n", c1, c2); CHECK (c1 > 0 && c2 < c1 * 0.7);
    }
    {   // Gate: parts of the sound are cut, the rest goes through
        Params p = base(); p.mode = 1 + Gate; p.length = 1.f; const auto o = run (p, 4.0, noise()); const auto e = firstOf (o); const long s0 = e.step * S;
        int zeros = 0, same = 0, tot = 0; for (long t = 0; t < e.steps * S; t += 3) { ++tot; zeros += o.L[(size_t) (s0 + t)] == 0.f; same += o.L[(size_t) (s0 + t)] == o.in[(size_t) (s0 + t)]; }
        CHECK (zeros > tot / 10 && same > tot / 10);
    }
    for (int m : { (int) Scratch, (int) Scatter, (int) Roll, (int) Smear })
    {
        Params p = base(); p.mode = 1 + m; p.length = 0.5f; const auto o = run (p, 5.0, sine (330)); const auto e = firstOf (o); const long s0 = e.step * S;
        double d = 0; for (long t = 500; t < e.steps * S - 500; ++t) d += std::abs (o.L[(size_t) (s0 + t)] - o.in[(size_t) (s0 + t)]);
        CHECK (d > 10.0); CHECK (peakOf (o.L) <= 0.75f);
    }
    // the amount, the length, the variety
    {
        int prev = -1;
        for (float g : { 0.f, 0.3f, 0.7f, 1.f }) { Params p = base(); p.glitch = g; const auto o = run (p, 16.0, noise()); CHECK ((int) o.log.size() >= prev); prev = (int) o.log.size(); }
        Params a = base(); a.length = 0.f; Params b = base(); b.length = 1.f; a.glitch = b.glitch = 0.3f;
        auto avg = [] (const Out& o) { double s = 0; for (auto& e : o.log) s += e.steps; return s / std::max<size_t> (1, o.log.size()); };
        CHECK (avg (run (b, 40.0, noise())) > avg (run (a, 40.0, noise())) + 0.5);
        // chaos 0: the modes in order; chaos 1: not in order
        Params c0 = base(); c0.glitch = 1.f; c0.length = 0.f; const auto ordered = run (c0, 12.0, noise()); bool inOrder = true; for (size_t i = 1; i < ordered.log.size(); ++i) inOrder = inOrder && ordered.log[i].mode == (ordered.log[i - 1].mode + 1) % numModes;
        CHECK (inOrder && ordered.log.size() >= 10);
        c0.chaos = 1.f; const auto wild = run (c0, 12.0, noise()); bool inOrder2 = true; for (size_t i = 1; i < wild.log.size(); ++i) inOrder2 = inOrder2 && wild.log[i].mode == (wild.log[i - 1].mode + 1) % numModes; CHECK (! inOrder2);
    }

    // ---- corruption
    for (int c = 0; c < numCorrupt; ++c)
    {
        Params p = base(); p.glitch = 0.f; p.corrupt = c; p.corruptAmt = 0.f; const auto o0 = run (p, 3.0, sine (440, 0.6f)); CHECK (o0.L == o0.in);       // nothing without the amount
        p.corruptAmt = 0.7f; const auto o = run (p, 3.0, sine (440, 0.6f));
        std::printf ("corruption %-12s: peak %.2f\n", kCorruptNames[c], peakOf (o.L)); CHECK (peakOf (o.L) < 1.3f); CHECK (o.L != o.in);
        p.corruptAmt = 1.f; CHECK (peakOf (run (p, 3.0, noise()).L) < 1.6f);
    }
    {
        Params p = base(); p.glitch = 0.f; p.corrupt = Bits; p.corruptAmt = 1.f; const auto o = run (p, 1.0, sine (440, 0.8f)); std::set<float> levels (o.L.begin(), o.L.end()); CHECK (levels.size() <= 8);
        p.corrupt = Decimate; const auto d = run (p, 1.0, noise()); int runs = 0; for (size_t i = 1; i < d.L.size(); ++i) runs += d.L[i] == d.L[i - 1]; CHECK (runs > (int) d.L.size() * 9 / 10);
        p.corrupt = Packets; p.corruptAmt = 1.f; const auto k = run (p, 4.0, noise()); int zeros = 0; for (float v : k.L) zeros += v == 0.f; CHECK (zeros > 4000);
        p.corrupt = CdSkip; const auto s = run (p, 6.0, noise()); int rep = 0; for (size_t i = 5000; i + 1000 < s.L.size(); i += 997) { for (size_t lag = 600; lag < 3600; lag += 1) if (s.L[i] == s.L[i + lag] && s.L[i + 1] == s.L[i + lag + 1] && s.L[i + 7] == s.L[i + lag + 7]) { ++rep; break; } } CHECK (rep > 5);
    }
    // ---- the LFOs
    {
        Params p = base(); p.glitch = 0.f; p.length = 0.f; p.lfo[0] = { 3, Square, 1.f, TGlitch };       // one bar = 4 beats = 2 s: glitches in the first second of every bar only
        const auto o = run (p, 16.0, noise()); CHECK (o.log.size() > 4);
        int firstHalf = 0, secondHalf = 0; for (auto& e : o.log) { const double beat = (double) e.step * 0.5; (std::fmod (beat, 4.0) < 2.0 ? firstHalf : secondHalf)++; }
        std::printf ("lfo on the glitch: %d in the first half of the bars, %d in the second\n", firstHalf, secondHalf); CHECK (firstHalf > 0 && secondHalf == 0);
        Params q = base(); q.glitch = 0.5f; q.lfo[0] = { 3, Sine, 0.f, TGlitch }; Params r = q; r.lfo[0].target = TNone; r.lfo[0].depth = 1.f; CHECK (run (q, 8.0, noise()).L == run (r, 8.0, noise()).L);   // depth 0 / no target: nothing
        Params t = base(); t.glitch = 0.f; t.tone = 0.5f; t.lfo[1] = { 2, Triangle, 1.f, TTone }; const auto m = run (t, 8.0, noise()); Params t0 = t; t0.lfo[1].depth = 0.f; CHECK (m.L != run (t0, 8.0, noise()).L);
    }
    // ---- freeze
    {
        Params p = base(); p.glitch = 0.f; const int total = (int) (6 * kSr); Engine e; e.prepare (kSr); std::vector<float> a (512), b (512), l (512), r (512), out;
        double beat = 0.0; Params q = p;
        for (int off = 0; off < total; off += 512)
        {
            q.freeze = off > 2 * kSr && off < 4.5 * kSr;
            for (int i = 0; i < 512; ++i) a[(size_t) i] = b[(size_t) i] = off + i < 2 * kSr ? 0.5f * (float) std::sin (6.283185307 * 330.0 * (off + i) / kSr) : 0.f;
            e.process (512, q, beat, kBpm, a.data(), b.data(), l.data(), r.data()); beat += 512.0 / (kSr * 0.5); out.insert (out.end(), l.begin(), l.end());
        }
        double during = 0, after = 0; for (size_t i = (size_t) (3 * kSr); i < (size_t) (4 * kSr); ++i) during += std::abs (out[i]); for (size_t i = (size_t) (5.2 * kSr); i < (size_t) (6 * kSr); ++i) after += std::abs (out[i]);
        std::printf ("freeze: %.0f while held, %.1f after\n", during, after); CHECK (during > 1000.0 && after < 1.0);
    }
    // ---- hard use
    {
        gg::Rng g (9); Engine e; e.prepare (kSr); std::vector<float> a (256), b (256), l (256), r (256); double beat = 0.0; float pk = 0.f;
        for (int i = 0; i < 600; ++i)
        {
            Params p; p.glitch = g.uni(); p.mode = (int) (g.uni() * 12); p.grid = (int) (g.uni() * 4); p.length = g.uni(); p.chaos = g.uni(); p.corrupt = (int) (g.uni() * 7); p.corruptAmt = g.uni();
            p.freeze = g.uni() < 0.1f; p.mix = g.uni(); p.tone = g.uni(); p.seed = 1 + (int) (g.uni() * 99);
            for (auto& l2 : p.lfo) l2 = { (int) (g.uni() * 8), (int) (g.uni() * 5), g.uni(), (int) (g.uni() * 7) };
            const double bpm = 40.0 + 200.0 * g.uni();
            for (int k = 0; k < 6; ++k)
            {
                for (int j = 0; j < 256; ++j) a[(size_t) j] = b[(size_t) j] = 0.8f * g.bi();
                e.process (256, p, beat, bpm, a.data(), b.data(), l.data(), r.data()); beat += 256.0 / (kSr * 60.0 / bpm); pk = std::max (pk, std::max (peakOf (l), peakOf (r)));
            }
        }
        std::printf ("hard use: peak %.2f\n", pk); CHECK (pk < 3.0f);
    }
    std::printf (failures ? "%d FAILURES\n" : "ALL TESTS PASSED\n", failures);
    return failures ? 1 : 0;
}
