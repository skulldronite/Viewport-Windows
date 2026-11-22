// Full-screen triangle from SV_VertexID alone (no vertex buffer): vertices (-1,-1), (-1,3),
// (3,-1) cover the viewport; UV runs 0..1 across the visible part, top-left origin.

struct VertexOutput {
    float4 position : SV_Position;
    float2 uv : TEXCOORD0;
};

VertexOutput main(uint vertex_id : SV_VertexID) {
    float2 uv = float2((vertex_id << 1) & 2, vertex_id & 2);
    VertexOutput output;
    output.position = float4(uv * float2(2.0, -2.0) + float2(-1.0, 1.0), 0.0, 1.0);
    output.uv = uv;
    return output;
}
