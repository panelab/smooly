#include "pixscale.h"

#include <algorithm>
#include <cmath>

namespace smooly::pix {
namespace {

constexpr double kPi = 3.14159265358979323846;

double sinc(double x) { if (std::fabs(x) < 1e-9) return 1.0; x *= kPi; return std::sin(x) / x; }
double lanczos3(double x) { x = std::fabs(x); return x < 3.0 ? sinc(x) * sinc(x / 3.0) : 0.0; }
double catmullRom(double x) {
    x = std::fabs(x);
    if (x < 1.0) return 1.5 * x * x * x - 2.5 * x * x + 1.0;
    if (x < 2.0) return -0.5 * x * x * x + 2.5 * x * x - 4.0 * x + 2.0;
    return 0.0;
}

// For each output index: the first source index and its normalised weights.
struct Taps { std::vector<int> first, count; std::vector<float> w; int stride = 0; };
Taps taps(int srcN, int dstN) {
    Taps t;
    const double scale = (double)dstN / srcN;
    const bool down = scale < 1.0;
    const double support = down ? 3.0 / scale : 2.0, fscale = down ? scale : 1.0;
    t.stride = (int)std::ceil(support) * 2 + 1;
    t.first.resize(dstN); t.count.resize(dstN); t.w.assign((size_t)dstN * t.stride, 0.0f);
    for (int i = 0; i < dstN; i++) {
        const double c = (i + 0.5) / scale - 0.5;                 // centre in source pixels
        const int lo = (int)std::floor(c - support) + 1, hi = (int)std::floor(c + support);
        double sum = 0.0; int n = 0;
        double tmp[1024];
        for (int s = lo; s <= hi && n < t.stride && n < 1024; s++, n++) {
            const double x = (s - c) * fscale;
            tmp[n] = down ? lanczos3(x) : catmullRom(x);
            sum += tmp[n];
        }
        t.first[i] = lo; t.count[i] = n;
        for (int k = 0; k < n; k++) t.w[(size_t)i * t.stride + k] = (float)(sum != 0.0 ? tmp[k] / sum : 0.0);
    }
    return t;
}

// Separable gaussian blur of 4-channel float rows, edges clamped.
void gaussian(std::vector<float>& img, int w, int h, double sigma) {
    const int r = std::max(1, (int)std::ceil(sigma * 2.5));
    std::vector<float> k(2 * r + 1);
    double sum = 0.0;
    for (int i = -r; i <= r; i++) { k[i + r] = (float)std::exp(-(i * i) / (2.0 * sigma * sigma)); sum += k[i + r]; }
    for (auto& v : k) v = (float)(v / sum);
    std::vector<float> tmp(img.size());
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            float a[4] = {};
            for (int i = -r; i <= r; i++) {
                const float* p = &img[((size_t)y * w + std::clamp(x + i, 0, w - 1)) * 4];
                for (int c = 0; c < 4; c++) a[c] += p[c] * k[i + r];
            }
            std::copy(a, a + 4, &tmp[((size_t)y * w + x) * 4]);
        }
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            float a[4] = {};
            for (int i = -r; i <= r; i++) {
                const float* p = &tmp[((size_t)std::clamp(y + i, 0, h - 1) * w + x) * 4];
                for (int c = 0; c < 4; c++) a[c] += p[c] * k[i + r];
            }
            std::copy(a, a + 4, &img[((size_t)y * w + x) * 4]);
        }
}

}  // namespace

std::vector<uint8_t> resample(const uint8_t* src, int sw, int sh, int dw, int dh, bool premul) {
    std::vector<uint8_t> out;
    if (!src || sw < 1 || sh < 1 || dw < 1 || dh < 1) return out;

    // To premultiplied float, so transparent pixels carry no colour into the edges.
    std::vector<float> in((size_t)sw * sh * 4);
    for (size_t i = 0; i < in.size(); i += 4) {
        const float a = src[i + 3] / 255.0f, m = premul ? 1.0f / 255.0f : a / 255.0f;
        in[i] = src[i] * m; in[i + 1] = src[i + 1] * m; in[i + 2] = src[i + 2] * m; in[i + 3] = a;
    }

    const Taps tx = taps(sw, dw), ty = taps(sh, dh);
    std::vector<float> mid((size_t)dw * sh * 4);                     // horizontal pass
    for (int y = 0; y < sh; y++)
        for (int x = 0; x < dw; x++) {
            float a[4] = {};
            const float* w = &tx.w[(size_t)x * tx.stride];
            for (int k = 0; k < tx.count[x]; k++) {
                const float* p = &in[((size_t)y * sw + std::clamp(tx.first[x] + k, 0, sw - 1)) * 4];
                for (int c = 0; c < 4; c++) a[c] += p[c] * w[k];
            }
            std::copy(a, a + 4, &mid[((size_t)y * dw + x) * 4]);
        }
    std::vector<float> res((size_t)dw * dh * 4);                     // vertical pass
    for (int y = 0; y < dh; y++) {
        const float* w = &ty.w[(size_t)y * ty.stride];
        for (int x = 0; x < dw; x++) {
            float a[4] = {};
            for (int k = 0; k < ty.count[y]; k++) {
                const float* p = &mid[((size_t)std::clamp(ty.first[y] + k, 0, sh - 1) * dw + x) * 4];
                for (int c = 0; c < 4; c++) a[c] += p[c] * w[k];
            }
            std::copy(a, a + 4, &res[((size_t)y * dw + x) * 4]);
        }
    }

    // Enlarged: an edge one source pixel wide now spans `up` pixels. An unsharp mask of
    // about that radius pulls it back to roughly one, without touching flat areas.
    const double up = std::max((double)dw / sw, (double)dh / sh);
    if (up > 1.25) {
        std::vector<float> blur = res;
        gaussian(blur, dw, dh, 0.45 * up);
        const float amount = (float)std::min(1.4, 0.35 * up + 0.2);
        for (size_t i = 0; i < res.size(); i++) res[i] += (res[i] - blur[i]) * amount;
    }

    out.resize((size_t)dw * dh * 4);
    for (size_t i = 0; i < res.size(); i += 4) {
        const float a = std::clamp(res[i + 3], 0.0f, 1.0f);
        for (int c = 0; c < 3; c++) {
            const float v = std::clamp(res[i + c], 0.0f, a);               // premultiplied: colour <= alpha
            const float o = premul ? v : (a > 0.0f ? v / a : 0.0f);
            out[i + c] = (uint8_t)std::lround(std::clamp(o, 0.0f, 1.0f) * 255.0f);
        }
        out[i + 3] = (uint8_t)std::lround(a * 255.0f);
    }
    return out;
}

}  // namespace smooly::pix
