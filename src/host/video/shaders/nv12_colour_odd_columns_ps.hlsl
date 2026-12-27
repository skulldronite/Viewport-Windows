// Full colour, second block: its luma plane holds the odd columns, Cb on the left half and Cr on
// the right half.

#include "nv12_common.hlsli"

float main(float4 position : SV_Position) : SV_Target {
    const float2 texel = floor(position.xy) - float2(0.0, colour_top);
    const float half_width = floor(picture_size.x / 2.0);
    const bool second = texel.x >= half_width;
    const float column = second ? texel.x - half_width : texel.x;
    const float2 value = chroma_at(float2(2.0 * column + 1.0, texel.y));
    return second ? value.y : value.x;
}
