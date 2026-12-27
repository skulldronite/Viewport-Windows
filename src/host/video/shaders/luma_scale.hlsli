// Shared by the two luma scaling passes (see host/video/luma_scaler.hpp): their constants and the
// Catmull-Rom kernel. Widened by the shrink factor it removes what the smaller picture cannot
// show, and its negative lobes keep text edges crisp; at 1:1 it copies exactly.

#include "nv12_common.hlsli"

cbuffer Scale : register(b1) {
    // Where an upright desktop position lies in the image (see host/video/rotation.hpp).
    float2 image_origin;
    float2 image_axis_u;
    float2 image_axis_v;
    float2 desktop_extent; // upright desktop, in pixels
    float2 image_extent;   // captured image, in pixels
    float2 shrink;         // desktop pixels per output pixel, per axis
};

float catmull_rom(float x) {
    const float a = abs(x);
    if (a < 1.0) {
        return ((1.5 * a - 2.5) * a * a) + 1.0;
    }
    if (a < 2.0) {
        return ((((-0.5 * a) + 2.5) * a - 4.0) * a) + 2.0;
    }
    return 0.0;
}
