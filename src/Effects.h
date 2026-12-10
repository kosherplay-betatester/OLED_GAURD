#pragma once

#include "Common.h"
#include "Graphics.h"
#include "Settings.h"

namespace tg {

enum class Ease { Out, InOut };

// An opacity that DirectComposition animates for us. We only remember the
// curve, so a fade can be interrupted and continued from where it really is.
class Fade {
public:
    void Set(float value);
    void Go(float target, double seconds, Ease ease, double now);
    float Value(double now) const;
    float Target() const { return to_; }
    bool Done(double now) const { return duration_ <= 0.0 || now >= start_ + duration_; }
    // Hands the rest of the curve to DWM. Returns false on a graphics error.
    bool Apply(Graphics& gfx, IDCompositionVisual2* visual, double now) const;

private:
    float from_ = 0.0f;
    float to_ = 0.0f;
    double start_ = 0.0;
    double duration_ = 0.0;
    Ease ease_ = Ease::Out;
};

bool SetVisualOpacity(IDCompositionVisual2* visual, float opacity);

// The darken-only layers of one taskbar, desktop or screen (or of the settings
// preview):
//
//   container (clipped to the taskbar)
//     base   opaque black, opacity = base dim                       (static)
//     motion Soft Tide band / Breathing layer / Drift clouds        (animated by DWM)
//     deep   opaque black, fades in for the idle deep-dim
//
// Every layer is black with alpha, so light can only be removed. All motion is
// a seamless constant-speed loop (or a pure sine), which gives every pixel
// along the taskbar the same time-averaged darkness.
class EffectTree {
public:
    explicit EffectTree(Graphics& gfx) : gfx_(gfx) {}

    // (Re)creates the layers. The active/deep state survives a rebuild.
    bool Build(int width, int height, const Profile& profile, Effect effect, double now);
    void Release();
    bool Built() const { return container_ != nullptr; }
    IDCompositionVisual2* Visual() const { return container_.Get(); }

    // Inactive = nobody can see the layers: the animations are frozen so DWM
    // has nothing to recompose.
    void SetActive(bool active, double now);
    // Idle deep-dim: cross-fades to a plain static dim and back.
    void SetDeep(bool deep, double seconds, double now);
    // Housekeeping; returns true while a transition is still running.
    bool Tick(double now);

private:
    struct Segment {  // value(t) = c0 + c1*t + c2*t^2 for `duration` seconds
        double duration;
        float c0, c1, c2;
    };
    struct Mover {
        ComPtr<IDCompositionVisual2> visual;
        std::vector<Segment> loop;  // one full period
    };

    bool BuildTide(const Profile& profile);
    bool BuildBreathing(const Profile& profile);
    bool BuildDrift(const Profile& profile);
    HRESULT SetFill(IDCompositionVisual2* visual) const;  // opaque black over the whole area
    ComPtr<IDCompositionVisual2> AddMover();
    bool AddTile(IDCompositionVisual2* parent, IDCompositionSurface* surface, float position,
                 float scaleAlong, float scaleAcross);
    void SetAxisOffset(IDCompositionVisual2* visual, float value) const;
    void UpdateRunning(double now);
    void StartMotion(double now);
    void StopMotion();

    Graphics& gfx_;
    ComPtr<IDCompositionVisual2> container_;
    ComPtr<IDCompositionVisual2> base_;
    ComPtr<IDCompositionVisual2> motion_;
    ComPtr<IDCompositionVisual2> deepLayer_;
    ComPtr<IDCompositionVisual2> breath_;
    ComPtr<IDCompositionSurface> black_;
    std::vector<Mover> movers_;

    int width_ = 0;
    int height_ = 0;
    bool vertical_ = false;
    float detail_ = 1.0f;  // screen pixels per surface texel (1 for a taskbar)
    float breathAmplitude_ = 0.0f;
    double breathPeriod_ = 0.0;
    float deepOpacity_ = 0.0f;

    bool active_ = false;
    bool deep_ = false;
    bool running_ = false;
    Fade motionFade_;
    Fade deepFade_;
};

// What the current settings do on average over one cycle (hover, idle and
// fullscreen time are not counted).
struct LightEstimate {
    float averageDim;      // time-averaged overlay alpha, 0..1
    float lightReduction;  // time-averaged drop in light output (gamma 2.2), 0..1
};
LightEstimate EstimateLight(const Profile& profile, Effect effect);

}  // namespace tg
