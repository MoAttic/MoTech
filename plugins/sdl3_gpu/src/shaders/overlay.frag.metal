#pragma clang diagnostic ignored "-Wmissing-prototypes"

#include <metal_stdlib>
#include <simd/simd.h>

using namespace metal;

struct View
{
    int4 box;
    short linear;
    short wraps;
    int turned;
};

struct Kind
{
    int4 kind;
};

struct main0_out
{
    float4 o_color [[color(0)]];
};

struct main0_in
{
    float2 v_uv [[user(locn0)]];
    float4 v_tint [[user(locn1)]];
    float v_range [[user(locn2), flat]];
};

static inline __attribute__((always_inline))
float4 pixel(texture2d<float> even, sampler evenSmplr, texture2d<float> odd, sampler oddSmplr, thread const int2& at, thread const View& view)
{
    int4 box = view.box;
    int2 _44;
    if (bool(view.wraps))
    {
        _44 = (((at - box.xy) + box.zw) % box.zw) + box.xy;
    }
    else
    {
        _44 = clamp(at, box.xy, (box.xy + box.zw) - int2(1));
    }
    int2 p = _44;
    int _84;
    if (view.turned > 0)
    {
        _84 = (view.turned - 1) - p.y;
    }
    else
    {
        _84 = p.y;
    }
    int2 stored = int2(p.x, _84);
    float4 _104;
    if ((p.y % 2) == 0)
    {
        _104 = even.read(uint2(stored), 0);
    }
    else
    {
        _104 = odd.read(uint2(stored), 0);
    }
    return _104;
}

static inline __attribute__((always_inline))
float4 picture(texture2d<float> even, sampler evenSmplr, texture2d<float> odd, sampler oddSmplr, thread float2& at, thread const View& view)
{
    if (!bool(view.linear))
    {
        int2 param = int2(floor(at + float2(0.00390625)));
        View param_1 = view;
        return pixel(even, evenSmplr, odd, oddSmplr, param, param_1);
    }
    at -= float2(0.5);
    int2 p = int2(floor(at));
    float2 part = at - float2(p);
    int2 param_2 = p;
    View param_3 = view;
    int2 param_4 = p + int2(1, 0);
    View param_5 = view;
    float4 top = mix(pixel(even, evenSmplr, odd, oddSmplr, param_2, param_3), pixel(even, evenSmplr, odd, oddSmplr, param_4, param_5), float4(part.x));
    int2 param_6 = p + int2(0, 1);
    View param_7 = view;
    int2 param_8 = p + int2(1);
    View param_9 = view;
    float4 low = mix(pixel(even, evenSmplr, odd, oddSmplr, param_6, param_7), pixel(even, evenSmplr, odd, oddSmplr, param_8, param_9), float4(part.x));
    return mix(top, low, float4(part.y));
}

fragment main0_out main0(main0_in in [[stage_in]], constant Kind& _198 [[buffer(0)]], texture2d<float> atlas [[texture(0)]], sampler atlasSmplr [[sampler(0)]])
{
    main0_out out = {};
    float4 c = float4(1.0);
    if (_198.kind.x != 0)
    {
        int2 size = int2(atlas.get_width(), atlas.get_height());
        float2 _215;
        if (_198.kind.z != 0)
        {
            _215 = in.v_uv - floor(in.v_uv);
        }
        else
        {
            _215 = in.v_uv;
        }
        float2 uv = _215;
        float2 at = fast::clamp(uv, float2(0.0), float2(1.0)) * float2(size);
        float2 param = at;
        View param_1 = View{ int4(0, 0, size), short(_198.kind.y != 0), short(_198.kind.z != 0), 0 };
        float4 _250 = picture(atlas, atlasSmplr, atlas, atlasSmplr, param, param_1);
        c = _250;
    }
    if (in.v_range > 0.0)
    {
        c = float4(1.0, 1.0, 1.0, fast::clamp(((c.w - 0.501960813999176025390625) * in.v_range) + 0.5, 0.0, 1.0));
    }
    out.o_color = c * in.v_tint;
    return out;
}

