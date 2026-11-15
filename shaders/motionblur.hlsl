// Camera motion blur for Assassin's Creed Syndicate and Unity (Direct3D 11).
//
// These games have no velocity buffer. Their TXAA pass rebuilds the camera's
// motion from the depth buffer and a 256-byte constant buffer (txaaCb): the
// pixel's position and depth are taken through last frame's camera. The shader
// that does it (TXAA_PV, ps_5_0, 31 instructions) collapses the whole
// projection into two fractions in (u, v, depth). txaa_motion() below is that
// shader line for line, with c[] the same constant buffer.
//
// The blur runs on the finished TXAA frame, before the HUD is drawn: each pixel
// is averaged along its own motion.
//
// That motion is the camera's alone, so anything that moves by itself, above
// all the player's character when the camera follows it, would be blurred as if
// it were part of the static world. The game marks characters (people and
// horses) in the stencil buffer, but it marks them all alike. The player's is
// found as the marked pixels inside an area of the screen, round the place the
// camera keeps the player (mask_area), and not much nearer or farther than the
// player (mask_depth). Those pixels are told apart from the world, and each
// kind is blurred only with its own kind, so neither drags the other along. A
// protected character is then either blurred like the world, kept sharp, or kept
// sharp only while it moves by itself: its pixels are compared with last frame's
// picture (t2, the TXAA history) at the place the camera says they came from.
// A character standing still in the world matches; one that walks, or that the
// camera follows, does not.

cbuffer constants : register(b0)
{
    float strength;   // shutter: the part of a frame's motion that is blurred
    float max_length; // longest blur, as a fraction of the screen height
    float samples;    // taps along the blur
    float frame;      // changes every frame, moves the noise
    float debug;      // 1 = show the motion instead of the image
    float char_mode;  // 0 = characters blur like the world, 1 = sharp while they move, 2 = always sharp
    float padding0;
    float padding1;
    float mask_bits;  // stencil bits that mark characters, 0 = no mask
    float show_mask;  // 1 = show where the mask is, instead of blurring
    float has_stencil; // 1 = the stencil texture is bound
    float padding2;
    float4 mask_area;  // where the player is kept: centre x, centre y, radius x, radius y (fractions of the screen)
    float4 mask_depth; // x: how far from the player's distance a character may be, as a ratio
};

cbuffer txaa_params : register(b1)
{
    float4 c[16];
};

Texture2D<float4> source : register(t0);
Texture2D<float4> depth_tex : register(t1);
Texture2D<float4> history : register(t2);
Texture2DMS<uint2> stencil_tex : register(t3); // the scene's stencil plane, multisampled; the stencil is in .y
SamplerState linear_clamp : register(s0);
RWTexture2D<float4> target : register(u0);

// The game's own reprojection: where this pixel was last frame, as the
// difference of the two positions in clip space (x to the right, y up).
float2 txaa_motion(float2 uv, float d)
{
    float u = uv.x;
    float v = uv.y;
    float nx = u * (v * c[2].x + d * c[2].y + c[2].z) + v * c[2].w + u * u * c[3].x + c[3].y * d + c[3].z;
    float ny = v * (u * c[4].x + d * c[4].y + c[4].z) + u * c[4].w + v * v * c[5].x + c[5].y * d + c[5].z;
    float w = u * c[1].x + v * c[1].y + d * c[1].z + c[1].w;
    if (abs(w) < 1.0e-6)
        return float2(0.0, 0.0);
    return float2(nx, ny) / w;
}

// How different two colours look, after a squeeze that keeps bright HDR values
// from dominating.
float color_error(float3 a, float3 b)
{
    float3 d = abs(max(a, 0.0) / (1.0 + max(a, 0.0)) - max(b, 0.0) / (1.0 + max(b, 0.0)));
    return max(d.x, max(d.y, d.z));
}

// How badly the pixel at p disagrees with last frame, where the camera's motion
// says it was. Which way the motion points is not known for certain, so both
// ways are tried and the better match counts.
float moving_error(int2 p, float2 uv_here, float2 m)
{
    float3 cur = source[p].rgb;
    float ep = color_error(cur, history.SampleLevel(linear_clamp, uv_here + m, 0.0).rgb);
    float em = color_error(cur, history.SampleLevel(linear_clamp, uv_here - m, 0.0).rgb);
    return min(ep, em);
}

// Stencil bits of a pixel of the scene's depth-stencil, both samples together.
uint stencil_bits(float2 uv)
{
    uint sw, sh, sc;
    stencil_tex.GetDimensions(sw, sh, sc);
    int2 p = clamp(int2(uv * float2(sw, sh)), int2(0, 0), int2(int(sw) - 1, int(sh) - 1));
    return stencil_tex.Load(p, 0).y | stencil_tex.Load(p, 1).y;
}

bool masked(float2 uv, uint bits)
{
    return (stencil_bits(uv) & bits) != 0u;
}

float depth_at(float2 uv)
{
    uint dw, dh;
    depth_tex.GetDimensions(dw, dh);
    int2 q = clamp(int2(uv * float2(dw, dh)), int2(0, 0), int2(int(dw) - 1, int(dh) - 1));
    return depth_tex.Load(int3(q, 0)).x;
}

// Proportional to 1 / distance, for the usual perspective depth.
float nearness(float2 uv)
{
    return max(1.0 - depth_at(uv), 1.0e-6);
}

bool in_area(float2 uv)
{
    float2 e = (uv - mask_area.xy) / max(mask_area.zw, float2(1.0e-4, 1.0e-4));
    return dot(e, e) <= 1.0;
}

// The player, taken to be the nearest marked pixel round the middle of the area.
bool find_player(uint bits, out float anchor)
{
    anchor = 0.0;
    bool found = false;
    const float2 spots[5] = {float2(0.0, 0.0), float2(0.5, 0.0), float2(-0.5, 0.0), float2(0.0, -0.6), float2(0.0, 0.6)};
    [unroll]
    for (int i = 0; i < 5; ++i)
    {
        float2 p = mask_area.xy + spots[i] * mask_area.zw;
        if (masked(p, bits))
        {
            float q = nearness(p);
            if (q > anchor)
            {
                anchor = q;
                found = true;
            }
        }
    }
    return found;
}

// A marked pixel inside the area, and about as far from the camera as the player.
bool protected_char(float2 uv, uint bits, float anchor, bool has_anchor)
{
    if (!masked(uv, bits) || !in_area(uv))
        return false;
    if (has_anchor)
    {
        float q = nearness(uv);
        if (max(q / anchor, anchor / q) > mask_depth.x)
            return false;
    }
    return true;
}

// Interleaved gradient noise: spreads the taps so a few of them don't band.
float noise(uint2 p, float f)
{
    return frac(52.9829189 * frac(dot(float2(p) + f * 5.588238, float2(0.06711056, 0.00583715))));
}

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
    uint width, height;
    target.GetDimensions(width, height);
    if (id.x >= width || id.y >= height)
        return;

    float2 uv = (float2(id.xy) + 0.5) / float2(width, height);

    uint dw, dh;
    depth_tex.GetDimensions(dw, dh);
    int2 dp = int2(min(uint2(uv * float2(dw, dh)), uint2(dw - 1, dh - 1)));
    float d = depth_tex.Load(int3(dp, 0)).x;

    // Clip space spans 2 across the screen; UV spans 1.
    float2 m = txaa_motion(uv, d) * 0.5;

    float4 here = source[id.xy];

    // Characters, marked in the stencil, and the player's among them.
    uint bits = uint(mask_bits);
    bool mask_here = has_stencil > 0.5 && bits != 0u;
    float anchor = 0.0;
    bool has_anchor = mask_here && find_player(bits, anchor);
    if (mask_here && show_mask > 0.5)
    {
        // Red: kept out of the blur. Blue: marked, but outside the limits, so
        // blurred. White: the edge of the area.
        float4 shown = here;
        if (masked(uv, bits))
            shown = lerp(here, float4(0.2, 0.4, 1.0, 1.0), 0.5);
        if (protected_char(uv, bits, anchor, has_anchor))
            shown = lerp(here, float4(1.0, 0.0, 0.0, 1.0), 0.65);
        float2 e = (uv - mask_area.xy) / max(mask_area.zw, float2(1.0e-4, 1.0e-4));
        if (abs(length(e) - 1.0) < 0.012)
            shown = float4(1.0, 1.0, 1.0, 1.0);
        target[id.xy] = shown;
        return;
    }
    bool mask_on = mask_here && (char_mode > 0.5 || debug > 0.5);
    bool is_char = false;
    if (mask_on)
    {
        // The edge of a character is antialiased: look one pixel round.
        float2 px = 1.0 / float2(width, height);
        is_char = protected_char(uv, bits, anchor, has_anchor) ||
                  protected_char(uv + float2(px.x, 0.0), bits, anchor, has_anchor) ||
                  protected_char(uv - float2(px.x, 0.0), bits, anchor, has_anchor) ||
                  protected_char(uv + float2(0.0, px.y), bits, anchor, has_anchor) ||
                  protected_char(uv - float2(0.0, px.y), bits, anchor, has_anchor);
    }

    // Does a character move by itself?
    float emax = 0.0;
    float still = 1.0;
    const float e1 = 0.15;
    if (is_char && char_mode > 1.5)
    {
        still = 0.0;
    }
    else if (is_char && char_mode > 0.5)
    {
        emax = moving_error(int2(id.xy), uv, m);
        int2 size = int2(int(width) - 1, int(height) - 1);
        const int2 offsets[4] = {int2(3, 3), int2(-3, 3), int2(3, -3), int2(-3, -3)};
        [unroll]
        for (int k = 0; k < 4; ++k)
        {
            int2 q = clamp(int2(id.xy) + offsets[k], int2(0, 0), size);
            emax = max(emax, moving_error(q, (float2(q) + 0.5) / float2(width, height), m));
        }
        still = 1.0 - smoothstep(e1 * 0.4, e1, emax);
    }

    if (debug > 0.5)
    {
        // Red and green: how far the pixel moved sideways and up or down.
        // Blue: how sure it is that a character pixel moves by itself.
        target[id.xy] = float4(saturate(abs(m) * 20.0), saturate(emax / e1), 1.0);
        return;
    }

    float2 v = m * strength * still;
    float aspect = float(width) / float(height);
    float len = length(v * float2(aspect, 1.0));
    float limit = len > max_length ? max_length / len : 1.0;
    v *= limit;
    len *= limit;

    // Less than a pixel of motion: nothing to blur.
    if (len * float(height) < 1.0)
    {
        target[id.xy] = here;
        return;
    }

    int n = clamp(int(samples), 2, 32);
    float jitter = noise(id.xy, frame) - 0.5;
    float3 sum = float3(0.0, 0.0, 0.0);
    float weight = 0.0;
    [loop]
    for (int i = 0; i < n; ++i)
    {
        // From half a blur behind to half ahead, each tap moved a little by
        // the noise inside its own slot.
        float t = (float(i) + 0.5 + jitter) / float(n) - 0.5;
        float2 tap_uv = uv + v * t;
        // Characters blur with characters, the world with the world.
        float w = (mask_on && protected_char(tap_uv, bits, anchor, has_anchor) != is_char) ? 0.0 : 1.0;
        sum += source.SampleLevel(linear_clamp, tap_uv, 0.0).rgb * w;
        weight += w;
    }
    target[id.xy] = float4(weight > 0.0 ? sum / weight : here.rgb, here.a);
}
