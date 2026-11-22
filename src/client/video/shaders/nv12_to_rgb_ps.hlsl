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
    float2 unused;
};

struct PixelInput {
    float4 position : SV_Position;
    float2 uv : TEXCOORD0;
};

float4 main(PixelInput input) : SV_Target {
    float2 uv = input.uv * uv_scale;
    float y = (luma_plane.Sample(linear_clamp, min(uv, luma_limit)) - 0.0627451) * 1.1643836;
    float2 c = chroma_plane.Sample(linear_clamp, min(uv, chroma_limit)) - 0.5019608;
    float3 rgb =
        float3(y + 1.7927411 * c.y, y - 0.2132486 * c.x - 0.5329093 * c.y, y + 2.1124018 * c.x);
    return float4(saturate(rgb), 1.0);
}
