// Second luma pass: scales the columns of the first pass's result to the output height, writing
// the NV12 luma (Y) plane.

#include "luma_scale.hlsli"

Texture2D<float> scaled_rows : register(t1);

float main(float4 position : SV_Position) : SV_Target {
    const float centre = position.y * shrink.y; // in desktop pixels
    const float stretch = max(shrink.y, 1.0);
    const int first = int(floor(centre - (2.0 * stretch)));
    const int last = int(ceil(centre + (2.0 * stretch)));
    const int column = int(position.x);
    const int edge = int(desktop_extent.y) - 1;
    float sum = 0.0;
    float total = 0.0;
    [loop] for (int y = first; y <= last; ++y) {
        const float weight = catmull_rom((float(y) + 0.5 - centre) / stretch);
        sum += weight * scaled_rows.Load(int3(column, clamp(y, 0, edge), 0));
        total += weight;
    }
    // The kernel can overshoot at hard edges; stay inside the limited range.
    return clamp(sum / total, 16.0 / 255.0, 235.0 / 255.0);
}
