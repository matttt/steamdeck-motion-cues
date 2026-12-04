// Motion Cue Dots drawn inside gamescope's ReShade pass.
//
// gamescope applies this effect to the focused app's frame (layer 0) before it composites
// the overlay layers, so the dots are drawn here rather than in an overlay window. That lets
// each dot invert the game pixels under it.
//
// The renderer streams the dot field's state through gamescope's gamescope_reshade Wayland
// protocol (set_uniform_variable). Each `source` annotation below names a runtime uniform;
// the defaultValue is used until the renderer sends a value. The geometry reproduces
// backend/main.cpp's ImGui drawing: a square grid in screen pixels, shifted by the flow
// offset, faded out of an eye-shaped region in the middle, with an optional checkerboard
// size wave.

// x, y: flow offset in screen pixels, wrapped to [0, 2 * spacing)
// z: wave phase in [0, 1]
// w: 1 to draw, 0 to pass the frame through
uniform float4 mc_flow < source = "mc_flow"; defaultValue = float4(0.0, 0.0, 0.5, 1.0); >;

// x: grid spacing in pixels, y: dot radius in pixels, z: opacity, w: 1 for wave motion
uniform float4 mc_grid < source = "mc_grid"; defaultValue = float4(160.0, 12.5, 1.0, 0.0); >;

// rgb: dot color, a: 1 to invert the pixels under the dot, 0 to paint the color
uniform float4 mc_color < source = "mc_color"; defaultValue = float4(1.0, 1.0, 1.0, 1.0); >;

// xy: output size in pixels the geometry is computed for
uniform float2 mc_screen < source = "mc_screen"; defaultValue = float2(1280.0, 800.0); >;

texture BackBufferTex : COLOR;
sampler BackBuffer { Texture = BackBufferTex; };

static const float kWaveScaleMax = 1.25;
static const float kWaveScaleMin = 0.35;
static const float kEyeHalfW = 0.375;  // eyeWFrac 0.75 / 2
static const float kEyeHalfH = 0.275;  // eyeHFrac 0.55 / 2
static const float kFeather = 1.5;

void MotionCuesVS(in uint id : SV_VertexID, out float4 position : SV_Position, out float2 texcoord : TEXCOORD)
{
    texcoord.x = (id == 2) ? 2.0 : 0.0;
    texcoord.y = (id == 1) ? 2.0 : 0.0;
    position = float4(texcoord * float2(2.0, -2.0) + float2(-1.0, 1.0), 0.0, 1.0);
}

// Coverage of the dot at grid index `grid` for this pixel, with a one-pixel antialiased edge.
float DotCoverage(float2 grid, float2 pixel, float2 wraps, float2 offset, float spacing, float radius, bool wave,
                  float2 center, float2 eye)
{
    const float2 spot = grid * spacing + offset;
    const float2 e = (spot - center) / eye;
    const float mask = smoothstep(0.0, kFeather, e.x * e.x + abs(e.y) - 1.0);

    float scale = 1.0;
    if (wave)
    {
        const float2 absolute = grid - wraps;
        const bool alternate = frac((absolute.x + absolute.y) * 0.5) > 0.25;
        const float t = alternate ? 1.0 - mc_flow.z : mc_flow.z;
        scale = lerp(kWaveScaleMin, kWaveScaleMax, smoothstep(0.0, 1.0, t));
    }

    const float r = radius * mask * scale;
    return saturate(r + 0.5 - length(pixel - spot)) * mask;
}

float4 MotionCuesPS(float4 position : SV_Position, float2 texcoord : TEXCOORD) : SV_Target
{
    float4 source = tex2D(BackBuffer, texcoord);
    if (mc_flow.w < 0.5)
        return source;

    const float2 screen = mc_screen;
    const float spacing = max(mc_grid.x, 1.0);
    const float radius = mc_grid.y;
    const float opacity = mc_grid.z;
    const bool wave = mc_grid.w > 0.5;

    const float2 wraps = floor(mc_flow.xy / spacing);
    const float2 offset = mc_flow.xy - wraps * spacing;
    const float2 pixel = texcoord * screen;
    const float2 cell = round((pixel - offset) / spacing);
    const float2 center = screen * 0.5;
    const float2 eye = float2(kEyeHalfW, kEyeHalfH) * screen;

    // Largest drawn radius plus the antialiased edge.
    const float reach = radius * (wave ? kWaveScaleMax : 1.0) + 0.5;
    float coverage = 0.0;
    if (reach < spacing * 0.5)
    {
        // Dots cannot reach past half a cell, so only the nearest grid point can cover this
        // pixel. Dots cover a few percent of the screen; every other pixel stops here.
        const float2 d = abs(pixel - (cell * spacing + offset));
        if (max(d.x, d.y) >= reach)
            return source;
        coverage = DotCoverage(cell, pixel, wraps, offset, spacing, radius, wave, center, eye);
    }
    else
    {
        // The largest sizes overlap neighboring cells.
        [unroll] for (int i = -1; i <= 1; i++)
        {
            [unroll] for (int j = -1; j <= 1; j++)
            {
                coverage = max(coverage, DotCoverage(cell + float2(i, j), pixel, wraps, offset, spacing, radius,
                                                     wave, center, eye));
            }
        }
    }

    if (coverage <= 0.0)
        return source;
    const float3 target = mc_color.a > 0.5 ? 1.0 - source.rgb : mc_color.rgb;
    return float4(lerp(source.rgb, target, coverage * opacity), source.a);
}

technique MotionCues
{
    pass
    {
        VertexShader = MotionCuesVS;
        PixelShader = MotionCuesPS;
    }
}
