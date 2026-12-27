// First luma pass: scales every desktop row to the output width.

#include "luma_scale.hlsli"

float desktop_luma(int x, int y) {
    const float2 uv = (float2(x, y) + 0.5) / desktop_extent;
    const float2 at = image_origin + (uv.x * image_axis_u) + (uv.y * image_axis_v);
    return luma(source_image.Load(int3(int2(at * image_extent), 0)).rgb);
}

float main(float4 position : SV_Position) : SV_Target {
    const float centre = position.x * shrink.x; // in desktop pixels
    const float stretch = max(shrink.x, 1.0);
    const int first = int(floor(centre - (2.0 * stretch)));
    const int last = int(ceil(centre + (2.0 * stretch)));
    const int row = int(position.y);
    const int edge = int(desktop_extent.x) - 1;
    float sum = 0.0;
    float total = 0.0;
    [loop] for (int x = first; x <= last; ++x) {
        const float weight = catmull_rom((float(x) + 0.5 - centre) / stretch);
        sum += weight * desktop_luma(clamp(x, 0, edge), row);
        total += weight;
    }
    return sum / total;
}
