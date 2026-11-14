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
// it were part of the static world. To tell them apart each pixel is compared
// with last frame's picture (t2, the TXAA history) at the place the camera says
// it came from. A still world matches; something moving by itself does not. The
// blur is faded out where it does not.

cbuffer constants : register(b0)
{
    float strength;   // shutter: the part of a frame's motion that is blurred
    float max_length; // longest blur, as a fraction of the screen height
    float samples;    // taps along the blur
    float frame;      // changes every frame, moves the noise
    float debug;      // 1 = show the motion instead of the image
    float protect;    // 0..1, how firmly things that move by themselves are kept out of the blur
    float padding0;
    float padding1;
    float mask_bits;  // stencil bits that mark the player's character, 0 = no mask
    float show_mask;  // 1 = show where the mask is, instead of blurring
    float has_stencil; // 1 = the stencil texture is bound
    float padding2;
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

    // The player's character, marked in the stencil: not blurred, and not
    // dragged into the blur of the pixels around it.
    uint bits = uint(mask_bits);
    bool mask_on = has_stencil > 0.5 && bits != 0u;
    if (mask_on)
    {
        bool center = masked(uv, bits);
        if (show_mask > 0.5)
        {
            target[id.xy] = center ? lerp(here, float4(1.0, 0.0, 0.0, 1.0), 0.65) : here;
            return;
        }
        // The edge of the character is antialiased: look one pixel round.
        float2 px = 1.0 / float2(width, height);
        if (center || masked(uv + float2(px.x, 0.0), bits) || masked(uv - float2(px.x, 0.0), bits) ||
            masked(uv + float2(0.0, px.y), bits) || masked(uv - float2(0.0, px.y), bits))
        {
            target[id.xy] = here;
            return;
        }
    }

    // Is this pixel part of the still world, or does it move by itself?
    float emax = 0.0;
    float e1 = lerp(0.5, 0.05, protect);
    float still = 1.0;
    if (protect > 0.0)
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
        // Blue: how sure it is that the pixel moves by itself.
        target[id.xy] = float4(saturate(abs(m) * 20.0), saturate(emax / max(e1, 1.0e-4)), 1.0);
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
        // A tap that lands on the character would drag it into the background.
        float w = (mask_on && masked(tap_uv, bits)) ? 0.0 : 1.0;
        sum += source.SampleLevel(linear_clamp, tap_uv, 0.0).rgb * w;
        weight += w;
    }
    target[id.xy] = float4(weight > 0.0 ? sum / weight : here.rgb, here.a);
}
