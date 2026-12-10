#include "Effects.h"

#include <algorithm>
#include <cmath>

namespace tg {

namespace {

constexpr float kPi = 3.14159265358979f;
constexpr float kGamma = 2.2f;

// Ping-pong: share of each pass spent turning around. The turn happens while
// the band is completely off-screen, so on-screen it always moves at constant
// speed and every pixel still gets the same average darkness.
constexpr double kTurnShare = 0.12;

// Drift: the second cloud layer loops this much slower, in the other direction.
constexpr double kDriftRatio = 1.618;
constexpr uint32_t kCloudSeedA = 0x51ED270Bu;
constexpr uint32_t kCloudSeedB = 0x9E3779B9u;

// Plain black is one tiny surface stretched over the area. Moving surfaces are
// kept below this many texels and stretched too: a taskbar gets full
// resolution, a whole 4K monitor costs about 1.6 MB instead of 33 MB. They
// are soft gradients, so nothing is lost.
constexpr int kFillSize = 16;
#ifndef TG_MAX_SURFACE_TEXELS  // a test build can lower it to exercise the stretched path on a taskbar
#define TG_MAX_SURFACE_TEXELS 400000.0
#endif
constexpr double kMaxSurfaceTexels = TG_MAX_SURFACE_TEXELS;

uint32_t Mix(uint32_t x) {
    x ^= x >> 16;
    x *= 0x7FEB352Du;
    x ^= x >> 15;
    x *= 0x846CA68Bu;
    x ^= x >> 16;
    return x;
}

float Unit(uint32_t hash) {  // [0, 1)
    return static_cast<float>(hash >> 8) * (1.0f / 16777216.0f);
}

// Alpha 0..1 -> premultiplied black pixel. The sub-step noise hides the 8-bit
// banding a long, very gentle gradient would otherwise show.
uint32_t BlackPixel(float alpha, uint32_t index) {
    const float v = alpha * 255.0f + Unit(Mix(index * 0x9E3779B1u + 0x7F4A7C15u));
    const int a = std::clamp(static_cast<int>(v), 0, 255);
    return static_cast<uint32_t>(a) << 24;
}

float Smooth(float t) {  // quintic fade
    return t * t * t * (t * (t * 6.0f - 15.0f) + 10.0f);
}

// The band's cross-section: a raised cosine, zero at both edges, `peak` in the
// middle. Its whole width is feather, there is no hard line anywhere.
float BandProfile(float u, float peak) {  // u in [0, 1] across the band
    return peak * 0.5f * (1.0f - std::cos(2.0f * kPi * u));
}

// `len` runs along the taskbar, `thick` across it.
std::vector<uint32_t> BandPixels(int len, int thick, bool vertical, float peak) {
    std::vector<float> profile(len);
    for (int i = 0; i < len; ++i) profile[i] = BandProfile((i + 0.5f) / len, peak);

    std::vector<uint32_t> px(static_cast<size_t>(len) * thick);
    for (int t = 0; t < thick; ++t) {
        for (int i = 0; i < len; ++i) {
            const size_t at = vertical ? static_cast<size_t>(i) * thick + t
                                       : static_cast<size_t>(t) * len + i;
            px[at] = BlackPixel(profile[i], static_cast<uint32_t>(at));
        }
    }
    return px;
}

// Soft cloud field in 0..1, field[t * len + i]. It wraps seamlessly along the
// taskbar, and every line along the taskbar has the same mean, so a drifting
// loop wears all rows of the taskbar equally.
std::vector<float> CloudField(int len, int thick, uint32_t seed) {
    std::vector<float> field(static_cast<size_t>(len) * thick, 0.0f);

    struct Octave {
        int cellsLong, cellsAcross;
        float weight;
    };
    const int cells = std::max(2, static_cast<int>(std::lround(len / (thick * 3.5))));
    const Octave octaves[] = {{cells, 2, 0.65f}, {cells * 2, 3, 0.35f}};

    std::vector<float> lattice;
    std::vector<int> i0(len), i1(len);
    std::vector<float> fx(len);
    for (int o = 0; o < 2; ++o) {
        const Octave& oct = octaves[o];
        lattice.resize(static_cast<size_t>(oct.cellsLong) * (oct.cellsAcross + 1));
        for (size_t k = 0; k < lattice.size(); ++k) {
            lattice[k] = Unit(Mix(seed + static_cast<uint32_t>(o) * 7919u +
                                  static_cast<uint32_t>(k) * 2654435761u));
        }
        for (int i = 0; i < len; ++i) {
            const float x = (i + 0.5f) / len * oct.cellsLong;
            const int cell = std::min(static_cast<int>(x), oct.cellsLong - 1);
            i0[i] = cell;
            i1[i] = (cell + 1) % oct.cellsLong;  // wrap: the tile is seamless
            fx[i] = Smooth(x - cell);
        }
        for (int t = 0; t < thick; ++t) {
            const float y = (t + 0.5f) / thick * oct.cellsAcross;
            const int row = std::min(static_cast<int>(y), oct.cellsAcross - 1);
            const float fy = Smooth(y - row);
            const float* r0 = &lattice[static_cast<size_t>(row) * oct.cellsLong];
            const float* r1 = r0 + oct.cellsLong;
            float* out = &field[static_cast<size_t>(t) * len];
            for (int i = 0; i < len; ++i) {
                const float top = r0[i0[i]] + (r0[i1[i]] - r0[i0[i]]) * fx[i];
                const float bottom = r1[i0[i]] + (r1[i1[i]] - r1[i0[i]]) * fx[i];
                out[i] += oct.weight * (top + (bottom - top) * fy);
            }
        }
    }

    // Soften into blobs, then give every line along the taskbar the same mean.
    double total = 0.0;
    std::vector<double> lineSum(thick, 0.0);
    for (int t = 0; t < thick; ++t) {
        float* line = &field[static_cast<size_t>(t) * len];
        for (int i = 0; i < len; ++i) {
            const float v = std::clamp((line[i] - 0.25f) / 0.5f, 0.0f, 1.0f);
            line[i] = v * v * (3.0f - 2.0f * v);
            lineSum[t] += line[i];
        }
        total += lineSum[t];
    }
    const float mean = static_cast<float>(total / (static_cast<double>(len) * thick));
    for (int t = 0; t < thick; ++t) {
        const float shift = mean - static_cast<float>(lineSum[t] / len);
        float* line = &field[static_cast<size_t>(t) * len];
        for (int i = 0; i < len; ++i) line[i] = std::clamp(line[i] + shift, 0.0f, 1.0f);
    }
    return field;
}

std::vector<uint32_t> CloudPixels(int len, int thick, bool vertical, float maxAlpha,
                                  uint32_t seed) {
    const std::vector<float> field = CloudField(len, thick, seed);
    std::vector<uint32_t> px(field.size());
    for (int t = 0; t < thick; ++t) {
        for (int i = 0; i < len; ++i) {
            const size_t at = vertical ? static_cast<size_t>(i) * thick + t
                                       : static_cast<size_t>(t) * len + i;
            px[at] = BlackPixel(maxAlpha * field[static_cast<size_t>(t) * len + i],
                                static_cast<uint32_t>(at));
        }
    }
    return px;
}

// Two cloud layers multiply; each gets this alpha so that together they peak
// at `darkness`.
float CloudLayerAlpha(float darkness) {
    return 1.0f - std::sqrt(std::max(0.0f, 1.0f - darkness));
}

// How far the Breathing layer must go so that base dim + layer = deepest dim.
float BreathAmplitude(float base, float deepest) {
    if (deepest <= base || base >= 1.0f) return 0.0f;
    return 1.0f - (1.0f - deepest) / (1.0f - base);
}

float Percent(int value) {
    return static_cast<float>(value) / 100.0f;
}

}  // namespace

// ---------------------------------------------------------------------------
// Fade

void Fade::Set(float value) {
    from_ = to_ = value;
    duration_ = 0.0;
}

void Fade::Go(float target, double seconds, Ease ease, double now) {
    from_ = Value(now);
    to_ = target;
    start_ = now;
    duration_ = from_ == target ? 0.0 : seconds;
    ease_ = ease;
}

float Fade::Value(double now) const {
    if (Done(now)) return to_;
    const float s = static_cast<float>(std::clamp((now - start_) / duration_, 0.0, 1.0));
    const float k = ease_ == Ease::Out ? 1.0f - (1.0f - s) * (1.0f - s) * (1.0f - s)
                                       : s * s * (3.0f - 2.0f * s);
    return from_ + (to_ - from_) * k;
}

bool SetVisualOpacity(IDCompositionVisual2* visual, float opacity) {
    ComPtr<IDCompositionVisual3> v3;
    return visual && SUCCEEDED(visual->QueryInterface(IID_PPV_ARGS(&v3))) &&
           SUCCEEDED(v3->SetOpacity(opacity));
}

bool Fade::Apply(Graphics& gfx, IDCompositionVisual2* visual, double now) const {
    if (!visual || !gfx.Dcomp()) return false;
    gfx.MarkDirty();
    if (Done(now)) return SetVisualOpacity(visual, to_);

    // The curve as a cubic in seconds since start_ ...
    const float d = static_cast<float>(duration_);
    const float delta = to_ - from_;
    float c1, c2, c3;
    if (ease_ == Ease::Out) {  // 1 - (1 - s)^3
        c1 = 3.0f * delta / d;
        c2 = -3.0f * delta / (d * d);
        c3 = delta / (d * d * d);
    } else {  // smoothstep
        c1 = 0.0f;
        c2 = 3.0f * delta / (d * d);
        c3 = -2.0f * delta / (d * d * d);
    }
    // ... re-based to "now", because DWM starts its clock at the next commit.
    const float e = static_cast<float>(std::max(0.0, now - start_));
    const float d0 = from_ + c1 * e + c2 * e * e + c3 * e * e * e;
    const float d1 = c1 + 2.0f * c2 * e + 3.0f * c3 * e * e;
    const float d2 = c2 + 3.0f * c3 * e;

    ComPtr<IDCompositionAnimation> animation;
    ComPtr<IDCompositionVisual3> v3;
    HRESULT hr = gfx.Dcomp()->CreateAnimation(&animation);
    if (SUCCEEDED(hr)) hr = animation->AddCubic(0.0, d0, d1, d2, c3);
    if (SUCCEEDED(hr)) hr = animation->End(duration_ - e, to_);
    if (SUCCEEDED(hr)) hr = visual->QueryInterface(IID_PPV_ARGS(&v3));
    if (SUCCEEDED(hr)) hr = v3->SetOpacity(animation.Get());
    return SUCCEEDED(hr);
}

// ---------------------------------------------------------------------------
// EffectTree

void EffectTree::Release() {
    movers_.clear();
    breath_.Reset();
    deepLayer_.Reset();
    motion_.Reset();
    base_.Reset();
    container_.Reset();
    black_.Reset();
    running_ = false;
}

bool EffectTree::Build(int width, int height, const Profile& s, Effect effect, double now) {
    Release();
    if (!gfx_.Ensure() || width <= 0 || height <= 0) return false;
    IDCompositionDesktopDevice* device = gfx_.Dcomp();

    width_ = width;
    height_ = height;
    vertical_ = height > width;
    const double area = static_cast<double>(width) * height;
    detail_ = area > kMaxSurfaceTexels ? static_cast<float>(std::sqrt(area / kMaxSurfaceTexels))
                                       : 1.0f;

    const float base = Percent(s.baseDim);
    const float idle = Percent(s.idleDim);
    deepOpacity_ = (idle > base && base < 1.0f) ? 1.0f - (1.0f - idle) / (1.0f - base) : 0.0f;

    black_ = gfx_.MakeSurface(kFillSize, kFillSize, nullptr);
    if (!black_) return false;

    HRESULT hr = device->CreateVisual(&container_);
    if (SUCCEEDED(hr)) hr = device->CreateVisual(&base_);
    if (SUCCEEDED(hr)) hr = device->CreateVisual(&motion_);
    if (SUCCEEDED(hr)) hr = device->CreateVisual(&deepLayer_);
    if (SUCCEEDED(hr)) {
        hr = container_->SetClip(
            D2D1::RectF(0.0f, 0.0f, static_cast<float>(width), static_cast<float>(height)));
    }
    if (SUCCEEDED(hr)) hr = SetFill(base_.Get());
    if (SUCCEEDED(hr)) hr = SetFill(deepLayer_.Get());
    if (SUCCEEDED(hr)) hr = container_->AddVisual(base_.Get(), FALSE, nullptr);
    if (SUCCEEDED(hr)) hr = container_->AddVisual(motion_.Get(), TRUE, base_.Get());
    if (SUCCEEDED(hr)) hr = container_->AddVisual(deepLayer_.Get(), TRUE, motion_.Get());
    if (FAILED(hr) || !SetVisualOpacity(base_.Get(), base)) {
        Log(L"Effects: building the layers failed, hr=0x%08X", static_cast<unsigned>(hr));
        Release();
        return false;
    }

    breathAmplitude_ = 0.0f;
    bool ok = true;
    switch (effect) {
    case Effect::SoftTide: ok = BuildTide(s); break;
    case Effect::Breathing: ok = BuildBreathing(s); break;
    case Effect::Drift: ok = BuildDrift(s); break;
    case Effect::Static: break;
    }
    if (!ok) {
        Release();
        return false;
    }

    // Restore the idle state without replaying its fade.
    motionFade_.Set(deep_ ? 0.0f : 1.0f);
    deepFade_.Set(deep_ ? deepOpacity_ : 0.0f);
    SetVisualOpacity(motion_.Get(), motionFade_.Target());
    SetVisualOpacity(deepLayer_.Get(), deepFade_.Target());

    gfx_.MarkDirty();
    UpdateRunning(now);
    return true;
}

ComPtr<IDCompositionVisual2> EffectTree::AddMover() {
    ComPtr<IDCompositionVisual2> visual;
    if (FAILED(gfx_.Dcomp()->CreateVisual(&visual))) return nullptr;
    // Linear sampling: the layer glides in sub-pixel steps instead of hopping.
    visual->SetBitmapInterpolationMode(DCOMPOSITION_BITMAP_INTERPOLATION_MODE_LINEAR);
    visual->SetBorderMode(DCOMPOSITION_BORDER_MODE_HARD);
    if (FAILED(motion_->AddVisual(visual.Get(), FALSE, nullptr))) return nullptr;
    return visual;
}

HRESULT EffectTree::SetFill(IDCompositionVisual2* visual) const {
    HRESULT hr = visual->SetContent(black_.Get());
    if (SUCCEEDED(hr)) {
        hr = visual->SetTransform(D2D1::Matrix3x2F::Scale(
            static_cast<float>(width_) / kFillSize, static_cast<float>(height_) / kFillSize));
    }
    if (SUCCEEDED(hr)) {
        hr = visual->SetBitmapInterpolationMode(
            DCOMPOSITION_BITMAP_INTERPOLATION_MODE_NEAREST_NEIGHBOR);
    }
    if (SUCCEEDED(hr)) hr = visual->SetBorderMode(DCOMPOSITION_BORDER_MODE_HARD);
    return hr;
}

// `position` is along the taskbar, in screen pixels. A surface smaller than
// the area it covers sits in a child visual that stretches it, so the tile's
// own offset stays in screen pixels.
bool EffectTree::AddTile(IDCompositionVisual2* parent, IDCompositionSurface* surface,
                         float position, float scaleAlong, float scaleAcross) {
    IDCompositionDesktopDevice* device = gfx_.Dcomp();
    ComPtr<IDCompositionVisual2> tile;
    HRESULT hr = device->CreateVisual(&tile);
    if (FAILED(hr)) return false;
    SetAxisOffset(tile.Get(), position);
    if (scaleAlong == 1.0f && scaleAcross == 1.0f) {
        hr = tile->SetContent(surface);
    } else {
        ComPtr<IDCompositionVisual2> content;
        hr = device->CreateVisual(&content);
        if (SUCCEEDED(hr)) hr = content->SetContent(surface);
        if (SUCCEEDED(hr)) {
            hr = content->SetTransform(vertical_
                                           ? D2D1::Matrix3x2F::Scale(scaleAcross, scaleAlong)
                                           : D2D1::Matrix3x2F::Scale(scaleAlong, scaleAcross));
        }
        if (SUCCEEDED(hr)) hr = tile->AddVisual(content.Get(), FALSE, nullptr);
    }
    if (SUCCEEDED(hr)) hr = parent->AddVisual(tile.Get(), FALSE, nullptr);
    return SUCCEEDED(hr);
}

void EffectTree::SetAxisOffset(IDCompositionVisual2* visual, float value) const {
    if (vertical_) visual->SetOffsetY(value);
    else visual->SetOffsetX(value);
}

// One band, drawn twice one taskbar-length apart. Sliding the pair by exactly
// one taskbar length per cycle is a seamless loop: while the band leaves on
// one side its twin enters on the other.
bool EffectTree::BuildTide(const Profile& s) {
    const int length = vertical_ ? height_ : width_;
    const int thick = vertical_ ? width_ : height_;
    const int band = std::clamp(static_cast<int>(std::lround(length * Percent(s.bandWidth))), 8,
                                length);
    const float peak = Percent(s.darkness[static_cast<int>(Effect::SoftTide)]);
    const double cycle = s.cycle[static_cast<int>(Effect::SoftTide)];
    if (peak <= 0.0f) return true;

    const int bandTexels = std::clamp(static_cast<int>(std::lround(band / detail_)), 8, band);
    const int thickTexels = std::clamp(static_cast<int>(std::lround(thick / detail_)), 1, thick);
    const float along = static_cast<float>(band) / bandTexels;
    const float across = static_cast<float>(thick) / thickTexels;
    const std::vector<uint32_t> px = BandPixels(bandTexels, thickTexels, vertical_, peak);
    ComPtr<IDCompositionSurface> surface = gfx_.MakeSurface(
        vertical_ ? thickTexels : bandTexels, vertical_ ? bandTexels : thickTexels, px.data());
    ComPtr<IDCompositionVisual2> mover = AddMover();
    if (!surface || !mover) return false;

    const float L = static_cast<float>(length);
    const float B = static_cast<float>(band);
    Mover m;
    m.visual = mover;
    if (s.direction == Direction::PingPong) {
        // Left edge of the band travels between -B (just off one end) and L
        // (just off the other) at constant speed, then turns around on one
        // parabola while it is out of sight.
        if (!AddTile(mover.Get(), surface.Get(), 0.0f, along, across)) return false;
        const double turn = cycle * kTurnShare;
        const double travel = cycle - turn;
        const float v = static_cast<float>((L + B) / travel);
        const float a = static_cast<float>(v / (turn * 0.5));
        m.loop = {{travel, -B, v, 0.0f},
                  {turn, L, v, -a * 0.5f},
                  {travel, L, -v, 0.0f},
                  {turn, -B, -v, a * 0.5f}};
    } else {
        const bool leftward = s.direction == Direction::RightToLeft;
        if (!AddTile(mover.Get(), surface.Get(), 0.0f, along, across) ||
            !AddTile(mover.Get(), surface.Get(), leftward ? L : -L, along, across)) {
            return false;
        }
        const float v = static_cast<float>(L / cycle);
        m.loop = {{cycle, 0.0f, leftward ? -v : v, 0.0f}};
    }
    movers_.push_back(std::move(m));
    return true;
}

// The whole taskbar swings between the base dim and the deepest dim on a pure
// sine: one more black layer whose opacity DWM oscillates.
bool EffectTree::BuildBreathing(const Profile& s) {
    breathAmplitude_ =
        BreathAmplitude(Percent(s.baseDim), Percent(s.darkness[static_cast<int>(Effect::Breathing)]));
    breathPeriod_ = s.cycle[static_cast<int>(Effect::Breathing)];
    if (breathAmplitude_ <= 0.0f) return true;

    HRESULT hr = gfx_.Dcomp()->CreateVisual(&breath_);
    if (SUCCEEDED(hr)) hr = SetFill(breath_.Get());
    if (SUCCEEDED(hr)) hr = motion_->AddVisual(breath_.Get(), FALSE, nullptr);
    return SUCCEEDED(hr) && SetVisualOpacity(breath_.Get(), 0.0f);
}

// Two seamless cloud tiles, each as long as the taskbar, drifting in opposite
// directions at different speeds.
bool EffectTree::BuildDrift(const Profile& s) {
    const int length = vertical_ ? height_ : width_;
    const int thick = vertical_ ? width_ : height_;
    const float alpha = CloudLayerAlpha(Percent(s.darkness[static_cast<int>(Effect::Drift)]));
    const double cycle = s.cycle[static_cast<int>(Effect::Drift)];
    if (alpha <= 0.0f) return true;

    const float L = static_cast<float>(length);
    const int lengthTexels = std::clamp(static_cast<int>(std::lround(length / detail_)), 8, length);
    const int thickTexels = std::clamp(static_cast<int>(std::lround(thick / detail_)), 1, thick);
    const float along = L / lengthTexels;
    const float across = static_cast<float>(thick) / thickTexels;
    for (int layer = 0; layer < 2; ++layer) {
        const std::vector<uint32_t> px = CloudPixels(lengthTexels, thickTexels, vertical_, alpha,
                                                     layer ? kCloudSeedB : kCloudSeedA);
        ComPtr<IDCompositionSurface> surface =
            gfx_.MakeSurface(vertical_ ? thickTexels : lengthTexels,
                             vertical_ ? lengthTexels : thickTexels, px.data());
        ComPtr<IDCompositionVisual2> mover = AddMover();
        if (!surface || !mover) return false;

        const bool leftward = layer == 0;
        if (!AddTile(mover.Get(), surface.Get(), 0.0f, along, across) ||
            !AddTile(mover.Get(), surface.Get(), leftward ? L : -L, along, across)) {
            return false;
        }
        const double period = layer ? cycle * kDriftRatio : cycle;
        const float v = static_cast<float>(L / period);
        Mover m;
        m.visual = mover;
        m.loop = {{period, 0.0f, leftward ? -v : v, 0.0f}};
        movers_.push_back(std::move(m));
    }
    return true;
}

void EffectTree::SetActive(bool active, double now) {
    if (active_ == active) return;
    active_ = active;
    UpdateRunning(now);
}

void EffectTree::SetDeep(bool deep, double seconds, double now) {
    if (deep_ == deep) return;
    deep_ = deep;
    if (!Built()) return;
    motionFade_.Go(deep ? 0.0f : 1.0f, seconds, Ease::InOut, now);
    deepFade_.Go(deep ? deepOpacity_ : 0.0f, seconds, Ease::InOut, now);
    motionFade_.Apply(gfx_, motion_.Get(), now);
    deepFade_.Apply(gfx_, deepLayer_.Get(), now);
    UpdateRunning(now);
}

bool EffectTree::Tick(double now) {
    if (!Built()) return false;
    UpdateRunning(now);
    return !motionFade_.Done(now) || !deepFade_.Done(now);
}

void EffectTree::UpdateRunning(double now) {
    if (!Built()) return;
    const bool hasMotion = !movers_.empty() || breath_;
    // Fully faded into the idle deep-dim: nothing moves that anyone could see.
    const bool hiddenByIdle = deep_ && motionFade_.Done(now);
    const bool run = active_ && hasMotion && !hiddenByIdle;
    if (run == running_) return;
    running_ = run;
    if (run) StartMotion(now);
    else StopMotion();
    gfx_.MarkDirty();
}

void EffectTree::StartMotion(double now) {
    IDCompositionDesktopDevice* device = gfx_.Dcomp();

    for (const Mover& m : movers_) {
        double period = 0.0;
        for (const Segment& seg : m.loop) period += seg.duration;
        if (period <= 0.0) continue;
        double phase = std::fmod(now, period);

        ComPtr<IDCompositionAnimation> animation;
        if (FAILED(device->CreateAnimation(&animation))) continue;

        // Where in the period are we?
        size_t first = 0;
        while (first + 1 < m.loop.size() && phase >= m.loop[first].duration) {
            phase -= m.loop[first].duration;
            ++first;
        }
        if (m.loop[first].duration - phase < 0.002) {  // on a boundary: start at the next one
            first = (first + 1) % m.loop.size();
            phase = 0.0;
        }

        // The rest of the current period, then one whole period that repeats
        // forever.
        double at = 0.0;
        HRESULT hr = S_OK;
        const size_t count = m.loop.size();
        for (size_t k = first; k < count * 2 && SUCCEEDED(hr); ++k) {
            const Segment& seg = m.loop[k % count];
            const float e = k == first ? static_cast<float>(phase) : 0.0f;
            hr = animation->AddCubic(at, seg.c0 + seg.c1 * e + seg.c2 * e * e,
                                     seg.c1 + 2.0f * seg.c2 * e, seg.c2, 0.0f);
            at += seg.duration - e;
        }
        if (SUCCEEDED(hr)) hr = animation->AddRepeat(at, period);
        if (SUCCEEDED(hr)) {
            hr = vertical_ ? m.visual->SetOffsetY(animation.Get())
                           : m.visual->SetOffsetX(animation.Get());
        }
        if (FAILED(hr)) Log(L"Effects: motion animation failed, hr=0x%08X", static_cast<unsigned>(hr));
    }

    if (breath_ && breathPeriod_ > 0.0) {
        // opacity = A/2 * (1 - cos(2*pi*t/T)), continued from the global phase.
        const double phase = std::fmod(now, breathPeriod_) / breathPeriod_;
        const float degrees = static_cast<float>(std::fmod(phase * 360.0 + 270.0, 360.0));
        ComPtr<IDCompositionAnimation> animation;
        ComPtr<IDCompositionVisual3> v3;
        HRESULT hr = device->CreateAnimation(&animation);
        if (SUCCEEDED(hr)) {
            hr = animation->AddSinusoidal(0.0, breathAmplitude_ * 0.5f, breathAmplitude_ * 0.5f,
                                          static_cast<float>(1.0 / breathPeriod_), degrees);
        }
        if (SUCCEEDED(hr)) hr = breath_.As(&v3);
        if (SUCCEEDED(hr)) hr = v3->SetOpacity(animation.Get());
        if (FAILED(hr)) Log(L"Effects: breathing animation failed, hr=0x%08X", static_cast<unsigned>(hr));
    }
}

void EffectTree::StopMotion() {
    for (const Mover& m : movers_) SetAxisOffset(m.visual.Get(), 0.0f);
    if (breath_) SetVisualOpacity(breath_.Get(), 0.0f);
}

// ---------------------------------------------------------------------------
// Light estimate

LightEstimate EstimateLight(const Profile& s, Effect effect) {
    const float base = Percent(s.baseDim);
    double dimSum = 0.0, lightSum = 0.0;
    int n = 0;
    // `extra` is the alpha of everything above the base layer.
    const auto add = [&](float extra) {
        const float through = (1.0f - base) * (1.0f - extra);
        dimSum += 1.0f - through;
        lightSum += std::pow(through, kGamma);
        ++n;
    };

    switch (effect) {
    case Effect::Static:
        add(0.0f);
        break;

    case Effect::SoftTide: {
        const float peak = Percent(s.darkness[0]);
        const float width = Percent(s.bandWidth);
        // Share of the time a pixel spends under the band.
        const float covered = s.direction == Direction::PingPong
                                  ? static_cast<float>((1.0 - kTurnShare) * width / (1.0f + width))
                                  : width;
        const int samples = 1024;
        const int under = static_cast<int>(std::lround(samples * covered));
        for (int i = 0; i < under; ++i) add(BandProfile((i + 0.5f) / under, peak));
        for (int i = under; i < samples; ++i) add(0.0f);
        break;
    }

    case Effect::Breathing: {
        const float amplitude = BreathAmplitude(base, Percent(s.darkness[1]));
        for (int i = 0; i < 256; ++i) {
            add(amplitude * 0.5f * (1.0f - std::cos(2.0f * kPi * (i + 0.5f) / 256.0f)));
        }
        break;
    }

    case Effect::Drift: {
        const float alpha = CloudLayerAlpha(Percent(s.darkness[2]));
        const std::vector<float> a = CloudField(512, 8, kCloudSeedA);
        const std::vector<float> b = CloudField(512, 8, kCloudSeedB);
        // The two layers drift independently, so pair up unrelated samples.
        for (size_t i = 0; i < a.size(); ++i) {
            const float fa = alpha * a[i];
            const float fb = alpha * b[(i * 181 + 97) % b.size()];
            add(1.0f - (1.0f - fa) * (1.0f - fb));
        }
        break;
    }
    }

    LightEstimate estimate;
    estimate.averageDim = static_cast<float>(dimSum / n);
    estimate.lightReduction = 1.0f - static_cast<float>(lightSum / n);
    return estimate;
}

}  // namespace tg
