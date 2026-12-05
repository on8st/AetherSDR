// The wire peak with the radio's voice stages on (d296, rows R0 b and R4 b):
//
//   T-PEAK-1  nothing wanted: the 31.25 Hz pair 1.6 dB over Hl2TxAlc's target
//             reaches the wire at the target (the positive control)
//   T-PEAK-2  a radio stage on (compressor 2 dB; compressor with CESSB; every
//             stage): the same stimulus, and the two-tone, still reach the wire
//             at no more than Hl2TxAlc's target, and the stage still acts
//
// Why T-PEAK-2 can fail: Hl2TxAlc holds the peak INTO TXA, and every stage after
// it can raise the peak again; the only limiter after the stages is WDSP's ALC,
// whose ceiling is 0.99742 (create_txa's out_targ 1.0, wcpagc.c out_target), not
// Hl2TxAlc's 0.95. On the dummy load (d296) this put 0.9974 on the wire and the
// forward power +0.58 dB over the stages-off over.
//
// Tolerance: kPeakTolerance (0.1 %). WDSP's ALC is a look-ahead limiter and its
// output may pass its own ceiling by a hair (d296: 0.99785 against 0.99742, R6,
// +0.04 %); the defect it must catch is +5.0 % (0.9974 against 0.95).
// Offline and socket-free; no radio.

#include "core/backends/TxAudioSource.h"
#include "core/backends/hl2/Hl2TxDsp.h"
#include "core/backends/hl2/Hl2TxLevelPolicy.h"
#include "TxTestAuthority.h"

#include <QCoreApplication>
#include <QObject>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <complex>
#include <cstdio>
#include <string>
#include <thread>
#include <vector>

using namespace AetherSDR;
using AetherSDR::hl2::Hl2TxDsp;
using Stages = WdspChannel::TxVoiceStages;

namespace {

int g_failures = 0;

void check(bool ok, const std::string& what)
{
    std::fprintf(stderr, "%s: %s\n", ok ? "PASS" : "FAIL", what.c_str());
    if (!ok) {
        ++g_failures;
    }
}

constexpr double kPi = 3.14159265358979323846;
constexpr double kPeakTolerance = 0.001;
constexpr int kRate = 24000;
constexpr std::size_t kChunk = 240;
constexpr double kSeconds = 3.0;

// Two equal cosines, both at phase 0: the peak is the sum (maxi_stim.py).
std::vector<float> pair(double f1, double f2, double peak)
{
    std::vector<float> out(static_cast<std::size_t>(kSeconds * kRate));
    for (std::size_t n = 0; n < out.size(); ++n) {
        const double t = static_cast<double>(n) / kRate;
        out[n] = static_cast<float>(peak / 2.0
                                    * (std::cos(2.0 * kPi * f1 * t) + std::cos(2.0 * kPi * f2 * t)));
    }
    return out;
}

struct Wire {
    double peak = 0.0;
    double rms = 0.0;
    unsigned long long faults = 1;
    bool stagesOn = false;
};

// TCI audio (ClientLeveled), MIC slider 52 (+1.6 dB), USB 300..2700 Hz, as d296.
Wire transmit(const Stages& wanted, const std::vector<float>& audio)
{
    Wire w;
    TxTestAuthority authority;
    Hl2TxDsp tx;
    Hl2TxDsp::Config cfg;
    cfg.mode = WdspChannel::Mode::Usb;
    const auto [lo, hi] = Hl2TxDsp::txaPassband(cfg.mode, 300.0, 2700.0);
    cfg.filterLowHz = lo;
    cfg.filterHighHz = hi;
    cfg.txStages = wanted;
    std::string err;
    if (!tx.configure(cfg, &err)) {
        check(false, "configure: " + err);
        return w;
    }
    tx.setMicGain(hl2::micSliderToLinear(52));
    std::vector<std::complex<float>> iq;
    QObject::connect(&tx, &Hl2TxDsp::iqReady, &tx,
                     [&iq](const std::vector<std::complex<float>>& b) {
                         iq.insert(iq.end(), b.begin(), b.end());
                     });
    for (std::size_t at = 0; at + kChunk <= audio.size(); at += kChunk) {
        const std::vector<float> chunk(audio.begin() + static_cast<std::ptrdiff_t>(at),
                                       audio.begin() + static_cast<std::ptrdiff_t>(at + kChunk));
        const unsigned long long before = tx.modulatorBlocks();
        tx.processAudioBlock(chunk, TxAudioSource::ClientLeveled, authority.context, TxStripFacts{});
        if (tx.modulatorBlocks() != before) {
            // One exchanged block: wait for the worker's output before the next.
            const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
            while (!tx.pureSignalChannel()->outputReady()
                   && std::chrono::steady_clock::now() < deadline) {
                std::this_thread::yield();
            }
        }
    }
    // Every sample counts for the peak, the key-on ramp included; the rms is
    // taken over the second half, past the ALCs' settling.
    double power = 0.0;
    const std::size_t half = iq.size() / 2;
    for (std::size_t n = 0; n < iq.size(); ++n) {
        const double m = std::abs(iq[n]);
        w.peak = std::max(w.peak, m);
        if (n >= half) {
            power += m * m;
        }
    }
    w.rms = iq.size() > half ? std::sqrt(power / static_cast<double>(iq.size() - half)) : 0.0;
    w.faults = tx.modulatorFaultBlocks();
    const Stages* applied = tx.appliedTxVoiceStages();
    w.stagesOn = applied != nullptr && applied->anyEnabled();
    return w;
}

std::string fmt(double v)
{
    char buf[32];
    std::snprintf(buf, sizeof buf, "%.5f", v);
    return buf;
}

void peaks()
{
    const double target = Hl2TxDsp::Config{}.alcTargetPeak;
    const double ceiling = target * (1.0 + kPeakTolerance);
    const std::vector<float> pairB = pair(984.375, 1015.625, target);
    const std::vector<float> twoToneA = pair(700.0, 1900.0, target);

    const Wire off = transmit(Stages{}, pairB);
    check(off.faults == 0 && !off.stagesOn, "T-PEAK-1: stages off, no fault");
    check(off.peak <= ceiling && off.peak >= target * 0.99,
          "T-PEAK-1: stages off, the pair 1.6 dB over: wire peak " + fmt(off.peak)
              + " at Hl2TxAlc's target " + fmt(target));

    Stages comp;
    comp.compressor = {true, 2.0, false};
    Stages cessb;
    cessb.compressor = {true, 2.0, true};
    Stages every;
    every.phaseRotator = {true, 338.0, 8};
    every.eq.enabled = true;
    every.eq.bands = {{0.0, 0.0}, {1000.0, 3.0}, {8000.0, 0.0}, {24000.0, 0.0}};
    every.leveler = {true, 15.0, 1, 100};
    every.cfc.enabled = true;
    for (double hz : {200.0, 1000.0, 2000.0, 3000.0, 4000.0}) {
        every.cfc.points.push_back({hz, 2.0, 0.0});
    }
    every.compressor = {true, 2.0, false};

    const struct {
        const char* name;
        const Stages& stages;
        const std::vector<float>& audio;
    } cases[] = {
        {"compressor 2 dB, the 31.25 Hz pair (d296 R4 b)", comp, pairB},
        {"compressor 2 dB, two-tone 700/1900 Hz (d296 R4 a)", comp, twoToneA},
        {"compressor 2 dB with CESSB, the 31.25 Hz pair", cessb, pairB},
        {"every stage, the 31.25 Hz pair", every, pairB},
    };
    for (const auto& c : cases) {
        const Wire on = transmit(c.stages, c.audio);
        const std::string what = std::string("T-PEAK-2: ") + c.name;
        check(on.faults == 0 && on.stagesOn, what + ": the stages run, no fault");
        check(on.peak <= ceiling, what + ": wire peak " + fmt(on.peak) + " <= " + fmt(ceiling)
                                      + " (Hl2TxAlc's target + 0.1 %)");
        // The stage still works: the peak is held, not collapsed.
        check(on.peak >= target * 0.99, what + ": wire peak " + fmt(on.peak) + " still at the target");
    }
    // The pair's crest falls under the compressor: rms up at the same peak.
    const Wire on = transmit(comp, pairB);
    check(on.rms > off.rms * 1.05, "T-PEAK-2: the compressor raises the pair's rms ("
                                       + fmt(on.rms) + " against " + fmt(off.rms) + ")");
}

}  // namespace

int main(int argc, char** argv)
{
    QCoreApplication app(argc, argv);
    peaks();
    std::fprintf(stderr, "%s: %d failure(s)\n", g_failures == 0 ? "PASS" : "FAIL", g_failures);
    return g_failures == 0 ? 0 : 1;
}
