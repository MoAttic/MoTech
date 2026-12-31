#include <metal_stdlib>
#include <simd/simd.h>

using namespace metal;

struct Output
{
    float4 size;
};

struct main0_out
{
    float2 v_uv [[user(locn0)]];
    float4 v_tint [[user(locn1)]];
    float v_range [[user(locn2)]];
    float4 gl_Position [[position]];
};

struct main0_in
{
    float2 a_at [[attribute(0)]];
    float2 a_uv [[attribute(1)]];
    float4 a_tint [[attribute(2)]];
    float a_range [[attribute(3)]];
};

vertex main0_out main0(main0_in in [[stage_in]], constant Output& _38 [[buffer(0)]])
{
    main0_out out = {};
    out.v_uv = in.a_uv;
    out.v_tint = in.a_tint;
    out.v_range = in.a_range;
    out.gl_Position = float4(((in.a_at.x / _38.size.x) * 2.0) - 1.0, 1.0 - ((in.a_at.y / _38.size.y) * 2.0), 0.0, 1.0);
    return out;
}

