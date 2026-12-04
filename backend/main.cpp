#include "imgui/imgui.h"
#include "imgui/backends/imgui_impl_glfw.h"
#include "imgui/backends/imgui_impl_opengl3.h"

#include "gamescope_reshade.h"

#include <X11/X.h>
#include <X11/Xatom.h>
#include <X11/Xlib.h>
#include <algorithm>
#include <chrono>
#include <cerrno>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <iostream>
#include <string>
#include <thread>

#include <dirent.h>
#include <fcntl.h>
#include <linux/hidraw.h>
#include <poll.h>
#include <signal.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <GLFW/glfw3.h>

#define GLFW_EXPOSE_NATIVE_X11
#include <GLFW/glfw3native.h>

static const char *GamescopeOverlayProperty = "GAMESCOPE_EXTERNAL_OVERLAY";

#pragma pack(push, 1)
struct SdHidFrame {
    uint16_t ReportVersion;
    uint8_t ReportType;
    uint8_t ReportLength;
    uint32_t Increment;
    uint32_t Buttons1;
    uint32_t Buttons2;

    int16_t LeftTrackpadX;
    int16_t LeftTrackpadY;
    int16_t RightTrackpadX;
    int16_t RightTrackpadY;

    // Deck report order for both sensors: X lateral, Y screen-normal,
    // Z top-to-bottom. Fusion stays in this raw body coordinate system.
    int16_t AccelX;
    int16_t AccelY;
    int16_t AccelZ;

    int16_t GyroX;
    int16_t GyroY;
    int16_t GyroZ;

    int16_t Unknown1;
    int16_t Unknown2;
    int16_t Unknown3;
    int16_t Unknown4;

    int16_t L2Analog;
    int16_t R2Analog;
    int16_t LeftStickX;
    int16_t LeftStickY;
    int16_t RightStickX;
    int16_t RightStickY;

    int16_t LeftTrackpadPushForce;
    int16_t RightTrackpadPushForce;
    int16_t LeftStickTouchCoverage;
    int16_t RightStickTouchCoverage;
};
#pragma pack(pop)
static_assert(sizeof(SdHidFrame) == 64, "SdHidFrame must be exactly 64 bytes");

struct Vec3 {
    float x = 0.f;
    float y = 0.f;
    float z = 0.f;
};

struct Settings {
    int dotAmount = 4;
    float dotSize = 1.00f;  // multiplier on the spacing-derived dot radius
    float opacity = 0.30f;
    float response = 1.00f;
    float colorR = 1.0f;
    float colorG = 1.0f;
    float colorB = 1.0f;
    bool wave = false;
    bool simulateMotion = false;
    bool invert = false;  // invert the game pixels under each dot via gamescope ReShade
};

// Pixels of dot-field travel per half-cycle of wave motion.
static constexpr float kWaveLengthPx = 100.0f;

// Wave-motion size envelope. Keep a positive floor so the two checkerboard
// phases overlap instead of leaving a blank handoff.
static constexpr float kWaveScaleMax = 1.25f;  // peak size multiplier
static constexpr float kWaveScaleMin = 0.35f;  // smallest visible size multiplier

// Dot-field physics tuning. Acceleration adds to velocity, drag bleeds it off,
// and the cap prevents sustained acceleration from becoming uncomfortable.
static constexpr float kDotAccelGain = 150.0f;
static constexpr float kDotVelocityDrag = 1.0f;
static constexpr float kDotMaxSpeed = 600.0f;

static inline float clampf(float v, float lo, float hi) {
    return v < lo ? lo : (v > hi ? hi : v);
}

static inline float smoothstep(float a, float b, float x) {
    float t = clampf((x - a) / (b - a), 0.f, 1.f);
    return t * t * (3.f - 2.f * t);
}

static inline float vecLength(Vec3 v) {
    return std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z);
}

static inline float dotVec(Vec3 a, Vec3 b) {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

static inline Vec3 crossVec(Vec3 a, Vec3 b) {
    return {
        a.y * b.z - a.z * b.y,
        a.z * b.x - a.x * b.z,
        a.x * b.y - a.y * b.x
    };
}

static inline Vec3 scaleVec(Vec3 v, float scale) {
    return {v.x * scale, v.y * scale, v.z * scale};
}

static inline Vec3 lerpVec(Vec3 a, Vec3 b, float t) {
    return {
        a.x + (b.x - a.x) * t,
        a.y + (b.y - a.y) * t,
        a.z + (b.z - a.z) * t
    };
}

static inline Vec3 withMagnitude(Vec3 v, float magnitude, Vec3 fallback) {
    const float len = vecLength(v);
    if (len <= 0.0001f) return fallback;
    return scaleVec(v, magnitude / len);
}

static float readFloatFlag(int argc, const char *argv[], const char *name, float fallback) {
    for (int i = 1; i < argc - 1; ++i) {
        if (std::strcmp(argv[i], name) != 0) continue;
        char *end = nullptr;
        float parsed = std::strtof(argv[i + 1], &end);
        if (end != argv[i + 1]) return parsed;
    }
    return fallback;
}

static int readIntFlag(int argc, const char *argv[], const char *name, int fallback) {
    return (int)readFloatFlag(argc, argv, name, (float)fallback);
}

static Settings readSettings(int argc, const char *argv[]) {
    Settings settings;
    settings.dotAmount = std::max(2, std::min(24, readIntFlag(argc, argv, "--dot-amount", settings.dotAmount)));
    settings.dotSize = clampf(readFloatFlag(argc, argv, "--dot-size", settings.dotSize), 0.25f, 3.0f);
    settings.opacity = clampf(readFloatFlag(argc, argv, "--opacity", settings.opacity), 0.05f, 1.0f);
    settings.response = clampf(readFloatFlag(argc, argv, "--response", settings.response), 0.25f, 3.0f);
    settings.colorR = clampf(readFloatFlag(argc, argv, "--color-r", settings.colorR), 0.0f, 1.0f);
    settings.colorG = clampf(readFloatFlag(argc, argv, "--color-g", settings.colorG), 0.0f, 1.0f);
    settings.colorB = clampf(readFloatFlag(argc, argv, "--color-b", settings.colorB), 0.0f, 1.0f);
    settings.wave = readIntFlag(argc, argv, "--wave", settings.wave ? 1 : 0) != 0;
    settings.simulateMotion = readIntFlag(argc, argv, "--simulate-motion", settings.simulateMotion ? 1 : 0) != 0;
    settings.invert = readIntFlag(argc, argv, "--invert", settings.invert ? 1 : 0) != 0;
    return settings;
}

class HidMotionDriver {
public:
    HidMotionDriver(uint16_t vid = 0x28DE, uint16_t pid = 0x1205, int interfaceNumber = 2)
        : vId(vid), pId(pid), interfaceNumber(interfaceNumber) {}

    bool init(double now) {
        fd = openMatchingHidraw();
        if (fd < 0) {
            scheduleRetry(now);
            std::cerr << "Could not open the Steam Deck hidraw IMU device." << std::endl;
            return false;
        }
        retryDelay = 1.0;
        resetFusion();
        if (!enableGyro())
            std::cerr << "Warning: IMU-enable command write failed." << std::endl;
        std::cout << "Reading IMU from hidraw device." << std::endl;
        return true;
    }

    void shutdown() {
        if (fd >= 0) {
            close(fd);
            fd = -1;
        }
    }

    bool sample(double now, Vec3 &linAccel) {
        if (fd < 0 && (now < retryAt || !init(now))) return false;
        drainFrames(now);
        if (fd < 0 || lastPacketTime < 0.0 || now - lastPacketTime > 0.100)
            return false;
        linAccel = lastLinAccel;
        return true;
    }

    float gravityMagnitude() const { return gravity.magnitude; }

private:
    static constexpr float kCountsPerG = 16384.0f;
    static constexpr float kCountToMs2 = 9.80665f / kCountsPerG; // nominal sensor scale
    static constexpr float kDegToRad = 3.14159265358979323846f / 180.0f;
    static constexpr float kGyroCountToRad = (2000.0f / 32768.0f) * kDegToRad;
    static constexpr float kReportPeriod = 0.004f; // SDL's Deck update_rate_us is 4000
    static constexpr double kResetGap = 0.250;
    static constexpr float kDirectionTau = 3.0f;
    static constexpr float kMagnitudeTau = 30.0f;
    static constexpr float kQuietGyro = 0.04f; // rad/s
    static constexpr float kAlignedSeparation = 0.025f; // ~1.4 degrees
    // Protect gravity from vehicle acceleration only for this long; a separation
    // that persists is a slow tilt below the gyro deadzone and is corrected normally.
    static constexpr float kWashoutHoldStart = 4.0f;
    static constexpr float kWashoutHoldEnd = 8.0f;
    static constexpr float kGyroDeadzoneRad = 0.015f;
    static constexpr int kZeroFramesToReenable = 250;

    uint16_t vId;
    uint16_t pId;
    int interfaceNumber;
    int fd = -1;

    double retryAt = 0.0;
    double retryDelay = 1.0;
    double lastPacketTime = -1.0;
    uint32_t lastIncrement = 0;
    Vec3 lastLinAccel;
    float forwardSign = 1.f;
    int zeroFrames = 0;

    struct GravityEstimate {
        Vec3 direction;
        float magnitude = 0.f;
        int initialSamples = 0;
        float separatedTime = 0.f;
        int quietSamples = 0;
        float quietMin = 0.f;
        float quietMax = 0.f;
        float quietSum = 0.f;
    } gravity;

    void resetFusion() {
        gravity = {};
        lastPacketTime = -1.0;
        lastLinAccel = {};
        zeroFrames = 0;
    }

    void scheduleRetry(double now) {
        retryAt = now + retryDelay;
        retryDelay = std::min(2.0 * retryDelay, 5.0);
    }

    static float applyDeadzone(float value, float threshold) {
        return std::fabs(value) < threshold ? 0.0f : value;
    }

    static bool isAllZero(const SdHidFrame &f) {
        return f.AccelX == 0 && f.AccelY == 0 && f.AccelZ == 0 &&
               f.GyroX == 0 && f.GyroY == 0 && f.GyroZ == 0;
    }

    static Vec3 gyroFromFrame(const SdHidFrame &f) {
        return {
            applyDeadzone(f.GyroX * kGyroCountToRad, kGyroDeadzoneRad),
            applyDeadzone(f.GyroY * kGyroCountToRad, kGyroDeadzoneRad),
            applyDeadzone(f.GyroZ * kGyroCountToRad, kGyroDeadzoneRad)
        };
    }

    static Vec3 rotateGravityByGyro(Vec3 currentGravity, Vec3 gyro, float dt) {
        const float omega = vecLength(gyro);
        if (dt <= 0.0f || omega <= 0.0001f) return currentGravity;

        const Vec3 axis = scaleVec(gyro, 1.0f / omega);
        const float angle = omega * dt;
        const float c = std::cos(angle);
        const float s = std::sin(angle);
        const float axisDotGravity = dotVec(axis, currentGravity);
        const Vec3 gravityCrossAxis = crossVec(currentGravity, axis);

        // Gravity is stored in device coordinates. As the device rotates, that
        // vector moves opposite the measured body angular velocity.
        return {
            currentGravity.x * c + gravityCrossAxis.x * s + axis.x * axisDotGravity * (1.0f - c),
            currentGravity.y * c + gravityCrossAxis.y * s + axis.y * axisDotGravity * (1.0f - c),
            currentGravity.z * c + gravityCrossAxis.z * s + axis.z * axisDotGravity * (1.0f - c)
        };
    }

    void updateMagnitude(float accelMag, bool quiet) {
        if (gravity.initialSamples < 16 && accelMag > 0.f) {
            ++gravity.initialSamples;
            gravity.magnitude += (accelMag - gravity.magnitude) / gravity.initialSamples;
            return;
        }

        // Only learn from complete 400 ms windows of quiet, contiguous samples.
        // The direction check at the caller also excludes a steady horizontal brake.
        if (!quiet) {
            gravity.quietSamples = 0;
            return;
        }
        if (gravity.quietSamples == 0) {
            gravity.quietMin = gravity.quietMax = accelMag;
            gravity.quietSum = 0.f;
        }
        gravity.quietMin = std::min(gravity.quietMin, accelMag);
        gravity.quietMax = std::max(gravity.quietMax, accelMag);
        if (gravity.quietMax - gravity.quietMin > gravity.magnitude * 0.02f) {
            gravity.quietSamples = 0;
            return;
        }
        gravity.quietSum += accelMag;
        ++gravity.quietSamples;
        if (gravity.quietSamples == 100) {
            const float mean = gravity.quietSum / gravity.quietSamples;
            const float gain = -std::expm1(-gravity.quietSamples * kReportPeriod / kMagnitudeTau);
            gravity.magnitude += gain * (mean - gravity.magnitude);
            gravity.quietSamples = 0;
        }
    }

    Vec3 levelAcceleration(Vec3 lin, Vec3 up) {
        // up x body X gives a horizontal perpendicular. Crossing back gives
        // projected body X (lateral). Dotting with either axis rejects vertical bumps.
        Vec3 forward = crossVec(up, {1.f, 0.f, 0.f});
        const float lateralLength = vecLength(forward);
        const float fade = smoothstep(0.10f, 0.30f, lateralLength);
        const float vertical = dotVec(lin, up);
        if (fade == 0.f) return {0.f, 0.f, vertical};
        forward = scaleVec(forward, 1.f / lateralLength);
        const Vec3 lateral = crossVec(forward, up);
        // Point forward toward body +Y (screen-normal). forward.y equals up.z, which is
        // near zero when the Deck lies flat, so only flip on a clear reversal; this
        // keeps forward continuous (the same world direction) through the flat pose.
        if (forward.y * forwardSign < -0.3f) forwardSign = -forwardSign;
        forward = scaleVec(forward, forwardSign);
        return {fade * dotVec(lin, lateral), fade * dotVec(lin, forward), vertical};
    }

    bool processFrame(const SdHidFrame &f, float dt, bool contiguous, Vec3 &leveled) {
        const Vec3 accel{f.AccelX * kCountToMs2, f.AccelY * kCountToMs2, f.AccelZ * kCountToMs2};
        const float accelMag = vecLength(accel);
        if (gravity.initialSamples == 0 && accelMag == 0.f) return false;

        const Vec3 gyro = gyroFromFrame(f);
        const Vec3 predicted = rotateGravityByGyro(gravity.direction, gyro, dt);
        const Vec3 measured = accelMag > 0.f ? scaleVec(accel, 1.f / accelMag) : predicted;
        const Vec3 prior = gravity.initialSamples == 0 ? measured : predicted;
        // Unit-vector separation is approximately the angle in radians at small angles.
        // A few degrees unexplained by the gyro is consistent with vehicle acceleration.
        const float separation = vecLength({measured.x - prior.x, measured.y - prior.y, measured.z - prior.z});
        const float gyroRate = vecLength(gyro);
        const bool quiet = contiguous && accelMag > 0.f && gyroRate < kQuietGyro && separation < kAlignedSeparation;
        updateMagnitude(accelMag, quiet);

        const float relativeError = std::fabs(accelMag - gravity.magnitude) / gravity.magnitude;
        const float magnitudeTrust = 1.f - smoothstep(0.10f, 0.45f, relativeError);
        const float quietWeight = 1.f - smoothstep(kQuietGyro, 0.15f, gyroRate);
        const float separationWeight = smoothstep(kAlignedSeparation, 0.08f, separation);
        gravity.separatedTime = separationWeight > 0.f ? gravity.separatedTime + dt : 0.f;
        const float holdWeight = 1.f - smoothstep(kWashoutHoldStart, kWashoutHoldEnd, gravity.separatedTime);
        // Retain 3% correction for slow gyro drift, even during a sustained brake.
        const float directionTrust = 1.f - 0.97f * quietWeight * separationWeight * holdWeight;
        const float gain = -std::expm1(-dt / kDirectionTau) * magnitudeTrust * directionTrust;
        gravity.direction = withMagnitude(lerpVec(prior, measured, gain), 1.f, prior);

        const Vec3 g = scaleVec(gravity.direction, gravity.magnitude);
        leveled = levelAcceleration({accel.x - g.x, accel.y - g.y, accel.z - g.z}, gravity.direction);
        return true;
    }

    static int readInterfaceNumber(const std::string &name) {
        std::string path = "/sys/class/hidraw/" + name + "/device/../bInterfaceNumber";
        FILE *f = fopen(path.c_str(), "r");
        if (!f) return -1;
        int n = -1;
        if (fscanf(f, "%x", &n) != 1) n = -1;
        fclose(f);
        return n;
    }

    int openMatchingHidraw() {
        DIR *d = opendir("/sys/class/hidraw");
        if (!d) return -1;

        int foundFd = -1;
        dirent *ent;
        while ((ent = readdir(d)) != nullptr) {
            if (std::strncmp(ent->d_name, "hidraw", 6) != 0) continue;

            std::string devPath = std::string("/dev/") + ent->d_name;
            int tryFd = open(devPath.c_str(), O_RDWR | O_NONBLOCK);
            if (tryFd < 0) continue;

            hidraw_devinfo info;
            std::memset(&info, 0, sizeof(info));
            bool match = false;
            if (ioctl(tryFd, HIDIOCGRAWINFO, &info) == 0) {
                match = (uint16_t)info.vendor == vId &&
                        (uint16_t)info.product == pId &&
                        readInterfaceNumber(ent->d_name) == interfaceNumber;
            }

            if (match) {
                foundFd = tryFd;
                break;
            }
            close(tryFd);
        }

        closedir(d);
        return foundFd;
    }

    bool enableGyro() {
        if (fd < 0) return false;
        unsigned char cmd[65] = {
            0x00,
            0x87, 0x0f, 0x30, 0x18, 0x00, 0x07, 0x07, 0x00, 0x08, 0x07, 0x00, 0x31, 0x02, 0x00, 0x18, 0x00
        };
        return write(fd, cmd, sizeof(cmd)) == (ssize_t)sizeof(cmd);
    }

    void drainFrames(double now) {
        Vec3 sum;
        int count = 0;
        // One extra byte distinguishes oversized hidraw reports from exact matches.
        unsigned char buf[sizeof(SdHidFrame) + 1];
        for (;;) {
            const ssize_t r = read(fd, buf, sizeof(buf));
            if (r <= 0) {
                if (r < 0 && errno == EINTR) continue;
                if (r < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) break;
                std::cerr << "Lost Deck IMU: " << (r == 0 ? "EOF" : std::strerror(errno)) << std::endl;
                shutdown();
                resetFusion();
                scheduleRetry(now);
                return;
            }
            SdHidFrame f;
            if (r != static_cast<ssize_t>(sizeof(f))) continue;
            std::memcpy(&f, buf, sizeof(f));
            if (f.ReportVersion != 1 || f.ReportType != 0x09 || f.ReportLength != sizeof(f)) continue;
            if (isAllZero(f)) {
                if (++zeroFrames >= kZeroFramesToReenable) {
                    enableGyro();
                    zeroFrames = 0;
                }
                continue;
            }
            zeroFrames = 0;

            // Like SDL, advance sensor time by the nominal report period for each
            // valid report; the packet counter is only used to skip repeats (its
            // step size per report is not documented). A long wall-clock silence,
            // e.g. the hidraw queue overflowing during a stall, starts a fresh estimate.
            if (lastPacketTime >= 0.0) {
                if (f.Increment == lastIncrement) continue;
                if (now - lastPacketTime > kResetGap) {
                    resetFusion();
                    sum = {};
                    count = 0;
                }
            }
            const float dt = lastPacketTime < 0.0 ? 0.f : kReportPeriod;
            Vec3 lin;
            if (!processFrame(f, dt, lastPacketTime >= 0.0, lin)) continue;
            lastPacketTime = now;
            lastIncrement = f.Increment;
            sum.x += lin.x;
            sum.y += lin.y;
            sum.z += lin.z;
            ++count;
        }
        if (count > 0) lastLinAccel = scaleVec(sum, 1.f / count);
    }
};

static float pulseSegment(double t, double start, double end, float value) {
    if (t < start || t > end) return 0.0f;

    const double duration = end - start;
    const float fade = (float)std::min(0.6, duration * 0.45);
    const float fadeIn = smoothstep(0.0f, fade, (float)(t - start));
    const float fadeOut = 1.0f - smoothstep(0.0f, fade, (float)(t - (end - fade)));
    return value * std::min(fadeIn, fadeOut);
}

static Vec3 sampleSimulatedMotion(double elapsed) {
    const double cycle = 24.0;
    double t = std::fmod(elapsed, cycle);
    if (t < 0.0) t += cycle;

    Vec3 accel;

    // Already in the leveled screen frame: X is lateral and Y is forward.
    accel.y += pulseSegment(t, 0.0, 3.0, 2.1f);     // accelerate forward
    accel.y += pulseSegment(t, 5.2, 7.3, -2.4f);    // brake from forward speed
    accel.y += pulseSegment(t, 9.0, 11.5, -1.7f);   // accelerate backward
    accel.y += pulseSegment(t, 13.3, 15.0, 2.0f);   // brake while backing up
    accel.x += pulseSegment(t, 16.2, 19.1, 1.5f);   // steady-speed right turn
    accel.x += pulseSegment(t, 20.1, 23.0, -1.5f);  // steady-speed left turn

    return accel;
}

static void markGamescopeOverlay(GLFWwindow *window) {
    Display *x11Display = glfwGetX11Display();
    Window x11Window = glfwGetX11Window(window);
    if (!x11Window || !x11Display) return;

    Atom overlayAtom = XInternAtom(x11Display, GamescopeOverlayProperty, False);
    uint32_t value = 1;
    XChangeProperty(x11Display, x11Window, overlayAtom, XA_CARDINAL, 32, PropertyNewValue, (unsigned char *)&value, 1);
}

static volatile sig_atomic_t stopRequested = 0;

static void requestStop(int) {
    stopRequested = 1;
}

static bool lifetimePipeClosed() {
    pollfd input{STDIN_FILENO, POLLIN, 0};
    if (poll(&input, 1, 0) <= 0) return false;
    if (input.revents & (POLLHUP | POLLERR | POLLNVAL)) return true;
    if (!(input.revents & POLLIN)) return false;
    char buf[64];
    return read(STDIN_FILENO, buf, sizeof(buf)) == 0;
}

static std::string invertEffectPath() {
    if (const char *path = std::getenv("MOTION_CUES_RESHADE_EFFECT"); path && *path) return path;
    // The effect ships in the plugin directory: <plugin>/bin/SteamDeckMotionCues and
    // <plugin>/reshade/MotionCues.fx.
    char exe[4096];
    const ssize_t length = readlink("/proc/self/exe", exe, sizeof(exe) - 1);
    if (length <= 0) return {};
    std::string plugin(exe, (size_t)length);
    for (int i = 0; i < 2; ++i) {
        const size_t slash = plugin.rfind('/');
        if (slash == std::string::npos) return {};
        plugin.resize(slash);
    }
    return reshadePathFor(plugin + "/reshade/MotionCues.fx");
}

static bool startInvertEffect(GamescopeReshade &reshade) {
    const std::string path = invertEffectPath();
    if (path.empty()) {
        std::cerr << "Could not locate the inverted-dots effect." << std::endl;
        return false;
    }
    // gamescope runs one effect at a time. Leave another client's effect alone; a
    // leftover MotionCues effect from a renderer that was killed is ours to replace.
    const std::string current = currentReshadeEffect();
    const std::string suffix = "MotionCues.fx";
    const bool ours = current.size() >= suffix.size() &&
                      current.compare(current.size() - suffix.size(), suffix.size(), suffix) == 0;
    if (!current.empty() && !ours) {
        std::cerr << "Another ReShade effect is active (" << current << ")." << std::endl;
        return false;
    }
    if (!reshade.start(path)) return false;
    std::cout << "Loading ReShade effect " << path << std::endl;
    return true;
}

// The transparent overlay window that draws colored dots. Inverted dots are drawn by
// gamescope's ReShade pass instead, so this is only opened when they are not in use.
static GLFWwindow *openOverlayWindow() {
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 0);
    glfwWindowHint(GLFW_RESIZABLE, GLFW_TRUE);
    glfwWindowHint(GLFW_TRANSPARENT_FRAMEBUFFER, GLFW_TRUE);
    glfwWindowHint(GLFW_DECORATED, GLFW_FALSE);
    glfwWindowHint(GLFW_FOCUS_ON_SHOW, GLFW_FALSE);
#ifdef GLFW_MOUSE_PASSTHROUGH
    glfwWindowHint(GLFW_MOUSE_PASSTHROUGH, GLFW_TRUE);
#endif

    GLFWwindow *window = glfwCreateWindow(1280, 800, "Steam Deck Motion Cues", nullptr, nullptr);
    if (!window) {
        std::cerr << "glfwCreateWindow failed." << std::endl;
        return nullptr;
    }

    markGamescopeOverlay(window);
    glfwMakeContextCurrent(window);
    glfwSwapInterval(1);
#ifdef GLFW_MOUSE_PASSTHROUGH
    glfwSetWindowAttrib(window, GLFW_MOUSE_PASSTHROUGH, GLFW_TRUE);
#endif

    ImGui::CreateContext();
    ImGuiIO &io = ImGui::GetIO();
    io.IniFilename = nullptr;
    ImGui::StyleColorsDark();
    ImGui_ImplGlfw_InitForOpenGL(window, false);
    ImGui_ImplOpenGL3_Init("#version 130");
    return window;
}

static void closeOverlayWindow(GLFWwindow *window) {
    if (!window) return;
    ImGui_ImplOpenGL3_Shutdown();
    ImGui_ImplGlfw_Shutdown();
    ImGui::DestroyContext();
    glfwDestroyWindow(window);
}

int main(int argc, const char *argv[]) {
    const Settings settings = readSettings(argc, argv);
    const bool debug = std::getenv("MOTION_CUES_DEBUG") != nullptr;
    struct sigaction action{};
    action.sa_handler = requestStop;
    sigemptyset(&action.sa_mask);
    sigaction(SIGTERM, &action, nullptr);
    sigaction(SIGINT, &action, nullptr);
    sigaction(SIGHUP, &action, nullptr);
    // Output goes to the plugin's pipe; losing it must not skip the ReShade cleanup.
    signal(SIGPIPE, SIG_IGN);
    struct stat stdinInfo{};
    // A terminal or /dev/null is a manual launch without the parent's pipe.
    const bool watchStdin = fstat(STDIN_FILENO, &stdinInfo) == 0 && !S_ISCHR(stdinInfo.st_mode);

    if (!glfwInit()) {
        std::cerr << "glfwInit failed." << std::endl;
        return 1;
    }

    HidMotionDriver input;
    if (settings.simulateMotion)
        std::cout << "Using simulated motion input." << std::endl;
    else
        input.init(glfwGetTime());

    GamescopeReshade reshade;
    bool invertActive = settings.invert && startInvertEffect(reshade);
    bool invertEnabled = false;
    if (settings.invert && !invertActive)
        std::cerr << "Drawing colored dots instead of inverted ones." << std::endl;

    GLFWwindow *window = nullptr;
    if (!invertActive && !(window = openOverlayWindow())) {
        glfwTerminate();
        return 1;
    }

    // Each uniform update makes gamescope repaint, so values are sent only when they change.
    int uniformSends = 0;
    float sentFlow[4] = {NAN, NAN, NAN, NAN};
    float sentGrid[4] = {NAN, NAN, NAN, NAN};
    float sentScreen[2] = {NAN, NAN};
    auto sendIfChanged = [&](const char *name, const float *value, float *sent, int count, const float *tolerance) {
        bool changed = false;
        for (int i = 0; i < count; ++i)
            changed |= !(std::fabs(value[i] - sent[i]) < tolerance[i]);
        if (!changed) return;
        ++uniformSends;
        reshade.setFloats(name, value, (size_t)count);
        std::copy(value, value + count, sent);
    };
    auto nextTick = std::chrono::steady_clock::now();

    float flowVelX = 0.f;
    float flowVelY = 0.f;
    double flowOffX = 0.0;
    double flowOffY = 0.0;
    double traveled = 0.0;
    const double startTime = glfwGetTime();
    double lastTime = startTime;
    double lastLog = 0.0;
    int lastX = 0, lastY = 0, lastW = 0, lastH = 0;

    constexpr float kPi = 3.14159265358979323846f;

    while (!stopRequested && !(window && glfwWindowShouldClose(window))) {
        if (watchStdin && lifetimePipeClosed()) break;
        glfwPollEvents();
        const double now = glfwGetTime();
        const float dt = (float)(now - lastTime);
        lastTime = now;

        Vec3 lin;
        const bool ok = settings.simulateMotion || input.sample(now, lin);
        if (settings.simulateMotion)
            lin = sampleSimulatedMotion(now - startTime);
        const float pax = ok ? lin.x : 0.f;
        const float pay = ok ? lin.y : 0.f;
        const float response = settings.response;
        const float dotAccelGain = kDotAccelGain * response;

        int wx = 0, wy = 0, W = 0, H = 0;
        GLFWmonitor *monitor = glfwGetPrimaryMonitor();
        if (monitor) glfwGetMonitorWorkarea(monitor, &wx, &wy, &W, &H);
        if (W <= 0 || H <= 0) {
            glfwWaitEventsTimeout(0.016);
            continue;
        }
        if (window && (lastW == 0 || wx != lastX || wy != lastY)) {
            glfwSetWindowPos(window, wx, wy);
            lastX = wx;
            lastY = wy;
        }
        if (window && (W != lastW || H != lastH)) {
            glfwSetWindowSize(window, W, H);
            lastW = W;
            lastH = H;
        }

        const float frameDt = clampf(dt, 0.f, 0.250f);
        const int steps = std::max(1, (int)std::ceil(frameDt / (1.f / 60.f)));
        const float stepDt = frameDt / steps;
        const float drag = std::exp(-kDotVelocityDrag * stepDt);
        for (int step = 0; step < steps; ++step) {
            flowVelX = (flowVelX - pax * dotAccelGain * stepDt) * drag;
            flowVelY = (flowVelY + pay * dotAccelGain * stepDt) * drag;
            const float speed = std::sqrt(flowVelX * flowVelX + flowVelY * flowVelY);
            if (speed > kDotMaxSpeed) {
                flowVelX *= kDotMaxSpeed / speed;
                flowVelY *= kDotMaxSpeed / speed;
            }
            flowOffX += flowVelX * stepDt;
            flowOffY += flowVelY * stepDt;
            traveled += std::min(speed, kDotMaxSpeed) * stepDt;
        }
        traveled = std::fmod(traveled, 2.0 * kWaveLengthPx);

        if (debug && (now - lastLog) > 0.2) {
            lastLog = now;
            std::cerr << "[motion-cues] lin=(" << pax << "," << pay << "," << (ok ? lin.z : 0.f)
                      << ") gravity=" << input.gravityMagnitude() << " response=" << response
                      << " flow=(" << flowVelX << "," << flowVelY << ")"
                      << (invertActive ? " uniform sends=" + std::to_string(uniformSends) : std::string())
                      << (settings.simulateMotion ? " [simulated]" : ok ? "" : " [no device/stale]") << std::endl;
        }

        const float cx = W * 0.5f;
        const float cy = H * 0.5f;
        const float shortest = (float)std::min(W, H);
        const float spacing = clampf(shortest / ((float)settings.dotAmount + 1.0f), 28.0f, 220.0f);
        const float baseRadius = clampf(spacing * 0.08f, 2.0f, 10.0f);
        const float radius = baseRadius * 1.25f * settings.dotSize;
        const int alpha = (int)clampf(settings.opacity * 255.0f, 0.0f, 255.0f);
        const int red = (int)clampf(settings.colorR * 255.0f, 0.0f, 255.0f);
        const int green = (int)clampf(settings.colorG * 255.0f, 0.0f, 255.0f);
        const int blue = (int)clampf(settings.colorB * 255.0f, 0.0f, 255.0f);

        constexpr float eyeWFrac = 0.75f;
        constexpr float eyeHFrac = 0.55f;
        constexpr float feather = 1.5f;
        const float eyeHalfW = eyeWFrac * W * 0.5f;
        const float eyeHalfH = eyeHFrac * H * 0.5f;

        // Two cells repeat both the grid position and its checkerboard phase.
        flowOffX = std::fmod(flowOffX, 2.0 * spacing);
        flowOffY = std::fmod(flowOffY, 2.0 * spacing);
        const float wavePhase = 0.5f + 0.5f * std::sin(kPi * traveled / kWaveLengthPx);
        const long wrapsX = (long)std::floor(flowOffX / spacing);
        const long wrapsY = (long)std::floor(flowOffY / spacing);
        const float offX = (float)(flowOffX - wrapsX * spacing);
        const float offY = (float)(flowOffY - wrapsY * spacing);

        if (invertActive) {
            // The effect draws the same field over the game frame, inverting what is under it.
            const float flow[4] = {(float)flowOffX, (float)flowOffY, settings.wave ? wavePhase : 0.0f, 1.0f};
            const float grid[4] = {spacing, radius, 1.0f, settings.wave ? 1.0f : 0.0f};
            const float screen[2] = {(float)W, (float)H};
            // Movement below 0.05 px is invisible; skipping it lets gamescope stop repainting
            // for us while the dots are still.
            static const float kFlowTolerance[4] = {0.05f, 0.05f, 0.002f, 0.5f};
            static const float kGridTolerance[4] = {1e-3f, 1e-3f, 1e-3f, 0.5f};
            static const float kScreenTolerance[2] = {0.5f, 0.5f};
            sendIfChanged("mc_flow", flow, sentFlow, 4, kFlowTolerance);
            sendIfChanged("mc_grid", grid, sentGrid, 4, kGridTolerance);
            sendIfChanged("mc_screen", screen, sentScreen, 2, kScreenTolerance);
            if (!invertEnabled) {
                // Enable only once the uniforms hold real values. mc_color keeps the
                // shader's default, which selects inversion.
                reshade.enable();
                invertEnabled = true;
            }
            if (!reshade.pump()) {
                std::cerr << "Lost the connection to gamescope; drawing colored dots instead." << std::endl;
                reshade.stop();
                invertActive = false;
                if (!(window = openOverlayWindow())) break;
                lastW = 0;
            }
        }

        if (invertActive) {
            // No window to pace the loop with vsync: tick at the display's refresh rate.
            const GLFWvidmode *mode = monitor ? glfwGetVideoMode(monitor) : nullptr;
            const int hz = std::max(30, std::min(120, mode && mode->refreshRate > 0 ? mode->refreshRate : 60));
            const auto period = std::chrono::nanoseconds(1000000000LL / hz);
            nextTick += period;
            const auto current = std::chrono::steady_clock::now();
            if (nextTick < current) nextTick = current;
            std::this_thread::sleep_until(nextTick);
            continue;
        }

        ImGui_ImplGlfw_NewFrame();
        ImGui_ImplOpenGL3_NewFrame();
        ImGui::NewFrame();
        ImDrawList *draw = ImGui::GetForegroundDrawList();

        for (float gx = -spacing; gx <= W + spacing; gx += spacing) {
            const long absCol = (long)std::lround(gx / spacing) - wrapsX;
            for (float gy = -spacing; gy <= H + spacing; gy += spacing) {
                const long absRow = (long)std::lround(gy / spacing) - wrapsY;
                const float px = gx + offX;
                const float py = gy + offY;

                const float u = (px - cx) / eyeHalfW;
                const float w = (py - cy) / eyeHalfH;
                const float s = u * u + std::fabs(w) - 1.f;
                const float mask = smoothstep(0.f, feather, s);
                if (mask <= 0.001f) continue;

                const int maskedAlpha = (int)(alpha * mask);
                if (maskedAlpha <= 0) continue;

                float scale = 1.0f;
                if (settings.wave) {
                    const bool alternatePhase = ((absCol + absRow) & 1L) != 0;
                    const float t = alternatePhase ? 1.0f - wavePhase : wavePhase;
                    const float eased = smoothstep(0.0f, 1.0f, t);
                    scale = kWaveScaleMin + (kWaveScaleMax - kWaveScaleMin) * eased;
                }

                draw->AddCircleFilled({px, py}, radius * mask * scale, IM_COL32(red, green, blue, maskedAlpha), 16);
            }
        }

        ImGui::Render();
        glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        glClearColor(0, 0, 0, 0);
        glClear(GL_COLOR_BUFFER_BIT);
        ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
        glfwSwapBuffers(window);
    }

    reshade.stop();
    if (!settings.simulateMotion)
        input.shutdown();
    closeOverlayWindow(window);
    glfwTerminate();
    return 0;
}
