#include "gamescope_reshade.h"

#include "gamescope-reshade-client-protocol.h"

#include <X11/Xatom.h>
#include <X11/Xlib.h>
#include <poll.h>
#include <wayland-client.h>

#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <iostream>

namespace {

void handleGlobal(void *data, wl_registry *registry, uint32_t name, const char *interface, uint32_t) {
    if (std::strcmp(interface, gamescope_reshade_interface.name) == 0)
        static_cast<GamescopeReshade *>(data)->bind(registry, name);
}

void handleGlobalRemove(void *, wl_registry *, uint32_t) {}

const wl_registry_listener kRegistryListener{handleGlobal, handleGlobalRemove};

void handleEffectReady(void *, gamescope_reshade *, const char *path) {
    std::cout << "gamescope enabled ReShade effect " << path << std::endl;
}

const gamescope_reshade_listener kReshadeListener{handleEffectReady};

}  // namespace

GamescopeReshade::~GamescopeReshade() {
    stop();
}

void GamescopeReshade::bind(wl_registry *registry, unsigned name) {
    if (reshade_) return;
    reshade_ = static_cast<gamescope_reshade *>(
        wl_registry_bind(registry, name, &gamescope_reshade_interface, 1));
}

bool GamescopeReshade::start(const std::string &effectPath) {
    const char *name = std::getenv("GAMESCOPE_WAYLAND_DISPLAY");
    if (!name || !*name) name = "gamescope-0";
    display_ = wl_display_connect(name);
    if (!display_) {
        std::cerr << "Could not connect to gamescope's Wayland display " << name << ": "
                  << std::strerror(errno) << std::endl;
        return false;
    }

    registry_ = wl_display_get_registry(display_);
    wl_registry_add_listener(registry_, &kRegistryListener, this);
    if (wl_display_roundtrip(display_) < 0 || !reshade_) {
        std::cerr << "gamescope does not offer the gamescope_reshade protocol." << std::endl;
        stop();
        return false;
    }

    gamescope_reshade_add_listener(reshade_, &kReshadeListener, this);
    gamescope_reshade_set_effect(reshade_, effectPath.c_str());
    return pump();
}

void GamescopeReshade::enable() {
    if (!reshade_) return;
    gamescope_reshade_enable_effect(reshade_);
    enabled_ = true;
}

void GamescopeReshade::setFloats(const char *name, const float *values, std::size_t count) {
    if (!reshade_) return;
    // gamescope reads exactly as many bytes as the uniform's type holds, so the array must
    // match the shader's declaration.
    wl_array array;
    wl_array_init(&array);
    if (void *data = wl_array_add(&array, count * sizeof(float))) {
        std::memcpy(data, values, count * sizeof(float));
        gamescope_reshade_set_uniform_variable(reshade_, name, &array);
    }
    wl_array_release(&array);
}

bool GamescopeReshade::pump() {
    if (!display_) return false;
    while (wl_display_prepare_read(display_) != 0) {
        if (wl_display_dispatch_pending(display_) < 0) return false;
    }
    if (wl_display_flush(display_) < 0 && errno != EAGAIN) {
        wl_display_cancel_read(display_);
        return false;
    }
    pollfd fd{wl_display_get_fd(display_), POLLIN, 0};
    if (poll(&fd, 1, 0) > 0) {
        if (wl_display_read_events(display_) < 0) return false;
    } else {
        wl_display_cancel_read(display_);
    }
    return wl_display_dispatch_pending(display_) >= 0 && wl_display_get_error(display_) == 0;
}

void GamescopeReshade::stop() {
    if (reshade_) {
        if (enabled_) gamescope_reshade_disable_effect(reshade_);
        gamescope_reshade_destroy(reshade_);
        reshade_ = nullptr;
        enabled_ = false;
    }
    if (registry_) {
        wl_registry_destroy(registry_);
        registry_ = nullptr;
    }
    if (display_) {
        // Make sure disable_effect reaches gamescope before the socket closes.
        wl_display_roundtrip(display_);
        wl_display_disconnect(display_);
        display_ = nullptr;
    }
}

std::string reshadePathFor(const std::string &absolutePath) {
    // Extra ".." components stop at /, so this works for any Shaders directory depth.
    std::string path;
    for (int i = 0; i < 16; ++i) path += "../";
    path += absolutePath[0] == '/' ? absolutePath.substr(1) : absolutePath;
    return path;
}

std::string currentReshadeEffect() {
    Display *display = XOpenDisplay(nullptr);
    if (!display) return {};
    std::string value;
    const Atom property = XInternAtom(display, "GAMESCOPE_RESHADE_EFFECT", True);
    if (property != None) {
        Atom type = None;
        int format = 0;
        unsigned long count = 0, remaining = 0;
        unsigned char *data = nullptr;
        if (XGetWindowProperty(display, DefaultRootWindow(display), property, 0, 4096, False,
                               AnyPropertyType, &type, &format, &count, &remaining, &data) == Success &&
            data) {
            if (format == 8) value.assign(reinterpret_cast<char *>(data), count);
            XFree(data);
        }
    }
    XCloseDisplay(display);
    return value;
}
