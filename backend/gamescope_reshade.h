#pragma once

#include <cstddef>
#include <string>

struct wl_display;
struct wl_registry;
struct gamescope_reshade;

// Client for gamescope's gamescope_reshade Wayland protocol. gamescope runs the loaded
// ReShade effect over the focused app's frame (layer 0) before compositing overlays, and
// set_uniform_variable feeds the effect's `source`-annotated runtime uniforms.
class GamescopeReshade {
public:
    GamescopeReshade() = default;
    GamescopeReshade(const GamescopeReshade &) = delete;
    GamescopeReshade &operator=(const GamescopeReshade &) = delete;
    ~GamescopeReshade();

    // Connects to gamescope's Wayland display and loads the effect, still disabled so its
    // uniforms can be set before it first draws. effectPath is relative to gamescope's
    // reshade/Shaders directories.
    bool start(const std::string &effectPath);
    void enable();
    void setFloats(const char *name, const float *values, std::size_t count);
    // Sends queued requests and handles events without blocking. False once the
    // connection has failed.
    bool pump();
    // Disables the effect and disconnects.
    void stop();
    bool active() const { return reshade_ != nullptr; }

    void bind(wl_registry *registry, unsigned name);

private:
    wl_display *display_ = nullptr;
    wl_registry *registry_ = nullptr;
    gamescope_reshade *reshade_ = nullptr;
    bool enabled_ = false;
};

// The effect path for an absolute file: gamescope appends the path to its Shaders
// directories, so climbing to / first lets it load a file outside them.
std::string reshadePathFor(const std::string &absolutePath);

// The value of the GAMESCOPE_RESHADE_EFFECT property on the X root window, or an empty
// string if none is set. Another client's effect would be replaced by ours.
std::string currentReshadeEffect();
