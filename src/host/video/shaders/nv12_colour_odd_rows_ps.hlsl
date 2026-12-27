// Full colour, second block: its CbCr plane holds the samples at even columns of odd rows.

#include "nv12_common.hlsli"

float2 main(float4 position : SV_Position) : SV_Target {
    const float2 texel = floor(position.xy) - float2(0.0, floor(colour_top / 2.0));
    return chroma_at(2.0 * texel + float2(0.0, 1.0));
}
