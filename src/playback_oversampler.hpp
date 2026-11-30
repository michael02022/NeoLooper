// Oversampled playback (Speed/interpolation bar: x1 / x2 / x4). When the
// sample plays sharper than it was recorded (piano above the root note,
// Tune, Speed, or a sample rate above the host's), the interpolator has to
// produce content above the host's Nyquist, which folds back as audible
// aliasing -- the "distorted" high notes. With oversampling the engine
// reads the sample at N times the host rate (N sub-steps per output sample)
// and this decimator low-passes that stream at the host's Nyquist before
// keeping one sample in N, so whatever lies above it is removed instead of
// folded: clean up to N times the original pitch-ratio (an octave up at x2,
// two at x4).
//
// Low-pass: Kaiser-windowed sinc, 48 taps per unit of factor (96 at x2,
// 192 at x4), cutoff at the host's Nyquist; latency (L-1)/2 oversampled
// samples, under 0.5 ms. Tables are built in the constructor (main thread);
// push()/output() only do lookups and products: RT-safe.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>

class PlaybackOversampler {
public:
    static constexpr int kTapsPerFactor = 48;
    static constexpr int kMaxFactor = 4;
    static constexpr int kMaxLen = kTapsPerFactor * kMaxFactor;

    PlaybackOversampler() {
        build(taps2_, 2);
        build(taps4_, 4);
        reset();
    }

    // Clears the history (silence) -- on a playback start or factor change.
    void reset() {
        std::memset(hist_, 0, sizeof(hist_));
        w_ = 0;
    }

    // One oversampled stereo frame.
    void push(float l, float r) {
        hist_[0][w_] = hist_[0][w_ + kMaxLen] = l;
        hist_[1][w_] = hist_[1][w_ + kMaxLen] = r;
        if (++w_ == kMaxLen) w_ = 0;
    }

    // Low-passed value of the latest frames for factor 2 or 4 (call once
    // every `factor` pushes).
    void output(int factor, float& l, float& r) const {
        const std::vector<float>& h = factor >= 4 ? taps4_ : taps2_;
        const int len = (int)h.size();
        // the newest `len` values, contiguous thanks to the doubled buffer
        const float* a = hist_[0] + w_ + kMaxLen - len;
        const float* b = hist_[1] + w_ + kMaxLen - len;
        float al = 0.f, ar = 0.f;
        for (int k = 0; k < len; ++k) {
            al += h[(size_t)k] * a[k];
            ar += h[(size_t)k] * b[k];
        }
        l = al;
        r = ar;
    }

private:
    static void build(std::vector<float>& h, int factor) {
        const int len = kTapsPerFactor * factor;
        const double fc = 0.5 / factor; // host Nyquist, in cycles per oversampled sample
        const double beta = 8.0;
        auto bessel0 = [](double x) {
            double sum = 1.0, term = 1.0, half = x * 0.5;
            for (int k = 1; k < 40; ++k) {
                term *= (half / k) * (half / k);
                sum += term;
                if (term < 1e-16 * sum) break;
            }
            return sum;
        };
        h.resize((size_t)len);
        const double mid = 0.5 * (len - 1), i0b = bessel0(beta);
        double sum = 0.0;
        for (int n = 0; n < len; ++n) {
            const double x = n - mid;
            const double s = 2.0 * fc * (x == 0.0 ? 1.0 : std::sin(2.0 * M_PI * fc * x) / (2.0 * M_PI * fc * x));
            const double r = x / (mid + 0.5);
            const double win = bessel0(beta * std::sqrt(std::max(0.0, 1.0 - r * r))) / i0b;
            h[(size_t)n] = (float)(s * win);
            sum += s * win;
        }
        for (auto& v : h) v = (float)(v / sum); // unity gain at DC
    }

    std::vector<float> taps2_, taps4_;
    float hist_[2][2 * kMaxLen];
    int w_ = 0;
};
