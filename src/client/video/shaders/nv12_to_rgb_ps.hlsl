// Converts a decoded NV12 picture to RGB for display: the inverse of the host's BT.709
// limited-range conversion (Y 16-235, Cb/Cr 16-240), as signalled in the stream's VUI.
//
// Decoder textures are usually larger than the picture (H.264 codes 1080 rows as 1088; D3D11VA
// pools align further), so UVs are scaled to the picture and clamped to its last texel centres:
// bilinear filtering never reads the padding.

Texture2D<float> luma_plane : register(t0);
Texture2D<float2> chroma_plane : register(t1);
SamplerState linear_clamp : register(s0);

cbuffer PictureArea : register(b0) {
    float2 uv_scale;     // picture size / texture size
    float2 luma_limit;   // last luma texel centre
    float2 chroma_limit; // last chroma texel centre
    float colour_top;    // full colour: the row where the second block starts; otherwise 0
    float unused;
};

struct PixelInput {
    float4 position : SV_Position;
    float2 uv : TEXCOORD0;
};

// Full colour (see protocol/full_colour.hpp): where each pixel's chroma was put.
float2 full_chroma(int2 pixel, int2 size) {
    const int top = int(colour_top);
    const int2 half_pixel = pixel >> 1;
    float2 chroma;
    if ((pixel.x & 1) != 0) {
        const int row = top + pixel.y;
        chroma = float2(
            luma_plane.Load(int3(half_pixel.x, row, 0)),
            luma_plane.Load(int3(half_pixel.x + (size.x >> 1), row, 0))
        );
    } else {
        const int row = (pixel.y & 1) != 0 ? (top >> 1) + half_pixel.y : half_pixel.y;
        chroma = chroma_plane.Load(int3(half_pixel.x, row, 0));
    }
    return chroma;
}

// The four pixels around `uv`, blended: exact where the picture is drawn one to one.
float2 full_chroma_at(float2 uv) {
    float2 texture_size;
    luma_plane.GetDimensions(texture_size.x, texture_size.y);
    const int2 size = int2(round(uv_scale * texture_size));
    const float2 position = uv * texture_size - 0.5;
    const int2 first = int2(floor(position));
    const float2 blend = position - floor(position);
    const int2 low = clamp(first, int2(0, 0), size - 1);
    const int2 high = clamp(first + 1, int2(0, 0), size - 1);
    const float2 top_row = lerp(
        full_chroma(int2(low.x, low.y), size), full_chroma(int2(high.x, low.y), size), blend.x
    );
    const float2 bottom_row = lerp(
        full_chroma(int2(low.x, high.y), size), full_chroma(int2(high.x, high.y), size), blend.x
    );
    return lerp(top_row, bottom_row, blend.y);
}

float4 main(PixelInput input) : SV_Target {
    float2 uv = input.uv * uv_scale;
    float y = (luma_plane.Sample(linear_clamp, min(uv, luma_limit)) - 0.0627451) * 1.1643836;
    float2 c = colour_top > 0.0 ? full_chroma_at(uv)
                                : chroma_plane.Sample(linear_clamp, min(uv, chroma_limit));
    c -= 0.5019608;
    float3 rgb =
        float3(y + 1.7927411 * c.y, y - 0.2132486 * c.x - 0.5329093 * c.y, y + 2.1124018 * c.x);
    return float4(saturate(rgb), 1.0);
}
