// Writes the NV12 luma (Y) plane: one R8 value per output pixel.

#include "nv12_common.hlsli"

float main(PixelInput input) : SV_Target {
    return luma(sample_area(input.uv));
}
