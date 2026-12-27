// Full colour, top block: the CbCr plane holds the samples at even columns of even rows.

#include "nv12_common.hlsli"

float2 main(float4 position : SV_Position) : SV_Target {
    return chroma_at(2.0 * floor(position.xy));
}
