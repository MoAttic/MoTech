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

struct Look
{
    int4 source;
    int4 dest;
    float4 look;
    int4 view;
};

struct main0_out
{
    float4 o_color [[color(0)]];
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

fragment main0_out main0(constant Look& _201 [[buffer(0)]], texture2d<float> even [[texture(0)]], texture2d<float> odd [[texture(1)]], sampler evenSmplr [[sampler(0)]], sampler oddSmplr [[sampler(1)]], float4 gl_FragCoord [[position]])
{
    main0_out out = {};
    float2 at = float2(int2(gl_FragCoord.xy) - _201.dest.xy) + float2(0.5);
    at = float2(_201.source.xy) + ((at * float2(_201.source.zw)) / float2(_201.dest.zw));
    float2 param = at;
    View param_1 = View{ _201.source, short(_201.view.x != 0), short(false), _201.view.y };
    float4 _242 = picture(even, evenSmplr, odd, oddSmplr, param, param_1);
    float4 c = _242;
    out.o_color = float4(c.xyz * _201.look.x, 1.0);
    return out;
}

