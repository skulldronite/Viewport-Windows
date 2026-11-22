// Shared by the NV12 conversion pixel shaders: input, area sampling and BT.709 limited-range
// colour conversion (Y 16-235, Cb/Cr 16-240, as signalled to the decoder in the stream's VUI).

Texture2D<float4> source_image : register(t0);
SamplerState linear_clamp : register(s0);

cbuffer Sampling : register(b0) {
    // Offset (in UV units) of the four bilinear taps from the output pixel's centre. Chosen so
    // the taps together cover the source area the output pixel represents (box filter).
    float2 tap_offset;
    float2 padding;
};

struct PixelInput {
    float4 position : SV_Position;
    float2 uv : TEXCOORD0;
};

float3 sample_area(float2 uv) {
    float3 sum = source_image.Sample(linear_clamp, uv + float2(-tap_offset.x, -tap_offset.y)).rgb;
    sum += source_image.Sample(linear_clamp, uv + float2(tap_offset.x, -tap_offset.y)).rgb;
    sum += source_image.Sample(linear_clamp, uv + float2(-tap_offset.x, tap_offset.y)).rgb;
    sum += source_image.Sample(linear_clamp, uv + float2(tap_offset.x, tap_offset.y)).rgb;
    return sum * 0.25;
}

// BT.709 with limited range: Y' = 16/255 + 219/255 * (0.2126 R + 0.7152 G + 0.0722 B).
float luma(float3 rgb) {
    return 0.0627451 + dot(rgb, float3(0.1825859, 0.6142306, 0.0620071));
}

// Cb, Cr = 128/255 + 224/255 * (B - Y) / 1.8556, (R - Y) / 1.5748.
float2 chroma(float3 rgb) {
    return float2(
        0.5019608 + dot(rgb, float3(-0.1006437, -0.3385720, 0.4392157)),
        0.5019608 + dot(rgb, float3(0.4392157, -0.3989422, -0.0402735))
    );
}
