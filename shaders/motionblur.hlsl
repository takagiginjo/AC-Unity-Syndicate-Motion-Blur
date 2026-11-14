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
// is averaged along its own motion. Only the camera moves things here; a
// character walking past a still camera is not blurred.

cbuffer constants : register(b0)
{
    float strength;   // shutter: the part of a frame's motion that is blurred
    float max_length; // longest blur, as a fraction of the screen height
    float samples;    // taps along the blur
    float frame;      // changes every frame, moves the noise
    float debug;      // 1 = show the motion instead of the image
    float flip_y;     // 1 = turn the vertical part of the motion round
    float padding0;
    float padding1;
};

cbuffer txaa_params : register(b1)
{
    float4 c[16];
};

Texture2D<float4> source : register(t0);
Texture2D<float4> depth_tex : register(t1);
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

    // Clip space spans 2 across the screen; UV spans 1, and runs downwards.
    float2 clip = txaa_motion(uv, d);
    float2 m = float2(clip.x * 0.5, clip.y * -0.5);
    if (flip_y > 0.5)
        m.y = -m.y;

    float4 here = source[id.xy];

    if (debug > 0.5)
    {
        // Red and green: how far the pixel moved sideways and up or down.
        target[id.xy] = float4(saturate(abs(m) * 20.0), 0.0, 1.0);
        return;
    }

    float2 v = m * strength;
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
    [loop]
    for (int i = 0; i < n; ++i)
    {
        // From half a blur behind to half ahead, each tap moved a little by
        // the noise inside its own slot.
        float t = (float(i) + 0.5 + jitter) / float(n) - 0.5;
        sum += source.SampleLevel(linear_clamp, uv + v * t, 0.0).rgb;
    }
    target[id.xy] = float4(sum / float(n), here.a);
}
