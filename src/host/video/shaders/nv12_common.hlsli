// Shared by the NV12 conversion pixel shaders: input, area sampling and BT.709 full-range
// colour conversion (all of 0-255, as signalled to the decoder in the stream's VUI).

Texture2D<float4> source_image : register(t0);
SamplerState linear_clamp : register(s0);

cbuffer Sampling : register(b0) {
    // Offset (in source UV units, along the source's own axes) of the four bilinear taps from
    // the output pixel's centre. Chosen so the taps together cover the source area the output
    // pixel represents (box filter).
    float2 tap_offset;
    // Where an output position lies in the source (the source may be turned, see
    // host/video/rotation.hpp): source_uv = origin + uv.x * axis_u + uv.y * axis_v.
    float2 origin;
    float2 axis_u;
    float2 axis_v;
    // Full colour only (see protocol/full_colour.hpp).
    float2 picture_size; // of the output picture, in pixels
    float colour_top;    // the coded luma row where the second block starts
    float unused;
};

struct PixelInput {
    float4 position : SV_Position;
    float2 uv : TEXCOORD0;
};

float3 sample_area(float2 uv) {
    const float2 centre = origin + uv.x * axis_u + uv.y * axis_v;
    const float2 d = tap_offset;
    float3 sum = source_image.Sample(linear_clamp, centre + float2(-d.x, -d.y)).rgb;
    sum += source_image.Sample(linear_clamp, centre + float2(d.x, -d.y)).rgb;
    sum += source_image.Sample(linear_clamp, centre + float2(-d.x, d.y)).rgb;
    sum += source_image.Sample(linear_clamp, centre + float2(d.x, d.y)).rgb;
    return sum * 0.25;
}

// BT.709 with full range: Y' = 0.2126 R + 0.7152 G + 0.0722 B.
float luma(float3 rgb) {
    return dot(rgb, float3(0.2126, 0.7152, 0.0722));
}

// Cb, Cr = 128/255 + (B - Y) / 1.8556, (R - Y) / 1.5748.
float2 chroma(float3 rgb) {
    return float2(
        0.5019608 + dot(rgb, float3(-0.1145721, -0.3854279, 0.5)),
        0.5019608 + dot(rgb, float3(0.5, -0.4541529, -0.0458471))
    );
}

// The chroma of one output pixel, for the full-colour passes.
float2 chroma_at(float2 pixel) {
    return chroma(sample_area((pixel + 0.5) / picture_size));
}
