// Writes the NV12 chroma (CbCr) plane: one R8G8 pair per 2x2 block of output pixels, averaged
// over the whole source area the block covers.

#include "nv12_common.hlsli"

float2 main(PixelInput input) : SV_Target {
    return chroma(sample_area(input.uv));
}
