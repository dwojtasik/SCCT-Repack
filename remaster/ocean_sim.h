// ------------------------------------------------------------------------------------------------
// ocean_sim.h - the sea's waves (ocean.inc; also built on its own for testing): Tessendorf's FFT
// ocean ("Simulating Ocean Water", 2001).
//
// A cascade is a square patch of sea, 'size' metres a side, n x n points, that tiles: its spectrum
// is drawn once (a Phillips spectrum for the wind, its smallest waves damped, the waves against the
// wind mostly gone, each wave's amplitude a Gaussian random number times the spectrum's square
// root), and at a time t each wave turns by its frequency (deep water: w = sqrt(g k), rounded to whole
// turns of a 256 s loop, so the sea repeats without a jump). Inverse FFTs give, at each point, the
// height, the sideways displacement that sharpens the crests (Dx, Dy: the points move towards them),
// the slopes and the displacement's derivatives: where their Jacobian falls low a crest is folding
// over, and the foam builds up there (fading over a few seconds, so it trails behind the crests).
// The cascades share the spectrum (each keeps its own band of wave lengths): two of them at sizes
// that do not divide each other hide each other's repeats.
// ------------------------------------------------------------------------------------------------
#pragma once
#include <vector>
#include <cmath>
#include <cstdint>

struct OcSimParams {
    float wind = 12.0f;          // m/s: the waves' size (the spectrum's peak: L = wind^2 / g)
    float windDir = 0.35f;       // radians from +x
    float rmsHeight = 0.7f;      // m: the sea's height's RMS (all cascades together; Hs ~ 4 x this)
    float choppy = 1.3f;         // the crests' sharpening
    float foamGrow = 3.0f;       // per s, times how far the Jacobian is below the threshold
    float foamDecay = 0.45f;     // per s
    float foamThreshold = 0.55f; // the Jacobian below which the foam builds
};

struct OcCascade {
    int n = 0, bits = 0;
    float size = 0;                              // m
    std::vector<float> h0r, h0i, hmr, hmi;       // h0(k), conj(h0(-k))
    std::vector<int> wn;                         // the waves' frequencies, in turns of the loop
    std::vector<float> kx, ky, kl;
    std::vector<float> disp;                     // n x n x 4: Dx, Dy, height, 0  (m)
    std::vector<float> slope;                    // n x n x 4: dh/dx, dh/dy, foam, Jacobian
    std::vector<float> foam;
    // (working)
    std::vector<float> re[4], im[4], twr, twi, rowr, rowi, er, ei;
    std::vector<int> rev;
};

// (SSE maths for the steps: the DLL itself is built for the x87)
#if defined(__clang__) && defined(__i386__)
#pragma clang attribute push(__attribute__((target("sse2"))), apply_to = function)
#define OCSIM_ENTRY
#elif defined(__GNUC__) && defined(__i386__)
#pragma GCC push_options
#pragma GCC target("sse2", "fpmath=sse")
#define OCSIM_ENTRY __attribute__((used))       // (called from x87 code: the usual calling convention kept)
#else
#define OCSIM_ENTRY
#endif

namespace ocsim {

static const float G = 9.81f, PI = 3.14159265f, LOOP = 256.0f;

static void Fft1(OcCascade& c, float* r, float* i, int stride) {
    const int n = c.n;
    float* br = c.rowr.data();
    float* bi = c.rowi.data();
    for (int k = 0; k < n; k++) { br[c.rev[k]] = r[k * stride]; bi[c.rev[k]] = i[k * stride]; }
    for (int len = 2, step = n / 2; len <= n; len <<= 1, step >>= 1) {
        const int half = len >> 1;
        for (int s = 0; s < n; s += len)
            for (int k = 0; k < half; k++) {
                const float wr = c.twr[k * step], wi = c.twi[k * step];
                const int a = s + k, b = a + half;
                const float vr = br[b] * wr - bi[b] * wi, vi = br[b] * wi + bi[b] * wr;
                br[b] = br[a] - vr; bi[b] = bi[a] - vi;
                br[a] += vr; bi[a] += vi;
            }
    }
    for (int k = 0; k < n; k++) { r[k * stride] = br[k]; i[k * stride] = bi[k]; }
}

static void Ifft2(OcCascade& c, float* r, float* i) {
    const int n = c.n;
    for (int y = 0; y < n; y++) Fft1(c, r + y * n, i + y * n, 1);
    for (int x = 0; x < n; x++) Fft1(c, r + x, i + x, n);
}

struct Rng {
    uint32_t s;
    float U() { s = s * 1664525u + 1013904223u; return ((s >> 8) + 0.5f) / 16777216.0f; }
    float Gauss() { const float a = U(), b = U(); return sqrtf(-2 * logf(a)) * cosf(2 * PI * b); }
};

// The cascade's spectrum, keeping the wave numbers in [kMin, kMax) (rad/m)
OCSIM_ENTRY static void Init(OcCascade& c, int n, float size, float kMin, float kMax, const OcSimParams& p, uint32_t seed) {
    c.n = n; c.size = size;
    c.bits = 0;
    while ((1 << c.bits) < n) c.bits++;
    const int nn = n * n;
    c.h0r.assign(nn, 0); c.h0i.assign(nn, 0); c.hmr.assign(nn, 0); c.hmi.assign(nn, 0);
    c.wn.assign(nn, 0); c.kx.assign(nn, 0); c.ky.assign(nn, 0); c.kl.assign(nn, 0);
    c.disp.assign(nn * 4, 0); c.slope.assign(nn * 4, 0); c.foam.assign(nn, 0);
    for (auto& v : c.re) v.assign(nn, 0);
    for (auto& v : c.im) v.assign(nn, 0);
    c.twr.resize(n / 2); c.twi.resize(n / 2);
    for (int k = 0; k < n / 2; k++) { c.twr[k] = cosf(2 * PI * k / n); c.twi[k] = sinf(2 * PI * k / n); }
    c.rowr.resize(n); c.rowi.resize(n); c.rev.resize(n);
    for (int k = 0; k < n; k++) {
        int r = 0;
        for (int b = 0; b < c.bits; b++) if (k >> b & 1) r |= 1 << (c.bits - 1 - b);
        c.rev[k] = r;
    }
    const float L = p.wind * p.wind / G, small = L * 0.001f;
    const float wx = cosf(p.windDir), wy = sinf(p.windDir);
    const float w0 = 2 * PI / LOOP;
    std::vector<float> ar(nn, 0), ai(nn, 0);
    Rng r{seed};
    int maxW = 0;
    for (int j = 0; j < n; j++)
        for (int i = 0; i < n; i++) {
            const int ii = i < n / 2 ? i : i - n, jj = j < n / 2 ? j : j - n;
            const float kx = 2 * PI * ii / size, ky = 2 * PI * jj / size, k = sqrtf(kx * kx + ky * ky);
            const int at = j * n + i;
            c.kx[at] = kx; c.ky[at] = ky; c.kl[at] = k;
            const float g1 = r.Gauss(), g2 = r.Gauss();
            if (k < 1e-6f || k < kMin || k >= kMax) continue;
            const float d = (kx * wx + ky * wy) / k;
            float P = expf(-1 / (k * L * k * L)) / (k * k * k * k) * d * d * expf(-k * k * small * small);
            if (d < 0) P *= 0.07f;                                       // (against the wind: little)
            const float a = sqrtf(P * 0.5f) * (2 * PI / size);            // (the spectrum's area per point)
            ar[at] = g1 * a; ai[at] = g2 * a;
            c.wn[at] = (int)floorf(sqrtf(G * k) / w0 + 0.5f);
            if (c.wn[at] > maxW) maxW = c.wn[at];
        }
    for (int j = 0; j < n; j++)
        for (int i = 0; i < n; i++) {
            const int at = j * n + i, m = ((n - j) % n) * n + (n - i) % n;
            c.h0r[at] = ar[at]; c.h0i[at] = ai[at];
            c.hmr[at] = ar[m]; c.hmi[at] = -ai[m];
        }
    c.er.assign(maxW + 1, 0); c.ei.assign(maxW + 1, 0);
}

// The cascades' heights scaled together to the sea's RMS height; then each by its own gain (the
// small waves rougher than the spectrum's: the wind's ripples)
OCSIM_ENTRY static void Normalize(OcCascade* const* cs, const float* gains, int count, const OcSimParams& p) {
    double sum = 0;
    for (int k = 0; k < count; k++)
        for (int i = 0; i < cs[k]->n * cs[k]->n; i++)
            sum += cs[k]->h0r[i] * cs[k]->h0r[i] + cs[k]->h0i[i] * cs[k]->h0i[i] +
                   cs[k]->hmr[i] * cs[k]->hmr[i] + cs[k]->hmi[i] * cs[k]->hmi[i];
    if (sum <= 0) return;
    for (int k = 0; k < count; k++) {
        const float s = (float)(p.rmsHeight / sqrt(sum)) * gains[k];
        for (int i = 0; i < cs[k]->n * cs[k]->n; i++) {
            cs[k]->h0r[i] *= s; cs[k]->h0i[i] *= s; cs[k]->hmr[i] *= s; cs[k]->hmi[i] *= s;
        }
    }
}

// The cascade at time t (s); dt since its last step (the foam's)
OCSIM_ENTRY static void Step(OcCascade& c, double t, float dt, const OcSimParams& p) {
    const int n = c.n, nn = n * n;
    // e^(i w t) for each whole frequency
    const double ph0 = fmod(t, (double)LOOP) / LOOP * 2 * 3.14159265358979;
    for (size_t w = 0; w < c.er.size(); w++) {
        const double a = fmod(ph0 * w, 2 * 3.14159265358979);
        c.er[w] = (float)cos(a); c.ei[w] = (float)sin(a);
    }
    // four transforms, two real fields in each (a + i b): (h, Dx), (Dy, dh/dx), (dh/dy, dDx/dx),
    // (dDy/dy, dDx/dy); each field's spectrum Hermitian, so a's and b's come back as the real and
    // imaginary parts
    float *r0 = c.re[0].data(), *i0 = c.im[0].data(), *r1 = c.re[1].data(), *i1 = c.im[1].data();
    float *r2 = c.re[2].data(), *i2 = c.im[2].data(), *r3 = c.re[3].data(), *i3 = c.im[3].data();
    for (int at = 0; at < nn; at++) {
        const float k = c.kl[at];
        if (k < 1e-6f || !c.wn[at]) { r0[at] = i0[at] = r1[at] = i1[at] = r2[at] = i2[at] = r3[at] = i3[at] = 0; continue; }
        const float er = c.er[c.wn[at]], ei = c.ei[c.wn[at]];
        // h = h0 e + hm conj(e)
        const float hr = c.h0r[at] * er - c.h0i[at] * ei + c.hmr[at] * er + c.hmi[at] * ei;
        const float hi = c.h0r[at] * ei + c.h0i[at] * er - c.hmr[at] * ei + c.hmi[at] * er;
        const float kx = c.kx[at], ky = c.ky[at], ik = 1 / k;
        // i x h = (-hi, hr); the displacement -i k/|k| h; the slopes i k h; its derivatives k k/|k| h
        const float dxr = kx * ik * hi, dxi = -kx * ik * hr;          // Dx
        const float dyr = ky * ik * hi, dyi = -ky * ik * hr;          // Dy
        const float sxr = -kx * hi, sxi = kx * hr;                    // dh/dx
        const float syr = -ky * hi, syi = ky * hr;                    // dh/dy
        const float axx = kx * kx * ik, ayy = ky * ky * ik, axy = kx * ky * ik;
        // a + i b, a and b complex: (ar - bi) + i (ai + br)
        r0[at] = hr - dxi;  i0[at] = hi + dxr;
        r1[at] = dyr - sxi; i1[at] = dyi + sxr;
        r2[at] = syr - axx * hi; i2[at] = syi + axx * hr;
        r3[at] = ayy * hr - axy * hi; i3[at] = ayy * hi + axy * hr;
    }
    for (int f = 0; f < 4; f++) Ifft2(c, c.re[f].data(), c.im[f].data());
    const float l = p.choppy;
    const float decay = expf(-p.foamDecay * dt);
    for (int i = 0; i < nn; i++) {
        float* d = &c.disp[i * 4];
        float* s = &c.slope[i * 4];
        // (minus Tessendorf's D: the points pulled towards the crests, as Gerstner's)
        d[0] = -l * i0[i];
        d[1] = -l * r1[i];
        d[2] = r0[i];
        d[3] = 0;
        const float jxx = 1 - l * i2[i], jyy = 1 - l * r3[i], jxy = -l * i3[i];
        const float J = jxx * jyy - jxy * jxy;
        // the displaced surface's slopes (its points squeezed together at the crests: steeper)
        s[0] = i1[i] / (jxx > 0.25f ? jxx : 0.25f);
        s[1] = r2[i] / (jyy > 0.25f ? jyy : 0.25f);
        float fo = c.foam[i] * decay;
        if (J < p.foamThreshold) fo += (p.foamThreshold - J) * p.foamGrow * dt;
        c.foam[i] = fo > 1 ? 1 : fo;
        s[2] = c.foam[i];
        s[3] = J;
    }
}

}  // namespace ocsim

#if defined(__clang__) && defined(__i386__)
#pragma clang attribute pop
#elif defined(__GNUC__) && defined(__i386__)
#pragma GCC pop_options
#endif
