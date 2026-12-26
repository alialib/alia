cbuffer Constants : register(b0)
{
    float4x4 u_projection;
};

Texture2D u_msdf : register(t0);
SamplerState u_msdf_samp : register(s0);

struct VSIn
{
    float2 a_pos : POSITION;
    float2 i_pos : I_POS;
    float2 i_size : I_SIZE;
    float4 i_color : I_COLOR;
    int i_primitive_type : I_TYPE;
    float4 i_data_a : I_DATA_A;
    float4 i_data_b : I_DATA_B;
};

struct PSIn
{
    float4 pos : SV_POSITION;
    float4 color : COLOR;
    float2 world : TEXCOORD0;
    float2 center : TEXCOORD1;
    float2 half_size : TEXCOORD2;
    nointerpolation int primitive_type : TEXCOORD3;
    nointerpolation float4 data_a : TEXCOORD4;
    float2 uv_msdf : TEXCOORD5;
    nointerpolation float msdf_sdf_scale : TEXCOORD6;
    float4 border_lab : TEXCOORD7;
};

static const int k_gradient_fill = 256;
static const int k_gradient_border = 512;

float3 srgb_to_linear_vs(float3 srgb)
{
    float3 low = srgb / 12.92;
    float3 high = pow((srgb + 0.055) / 1.055, 2.4);
    float3 mask = step(0.04045, srgb);
    return lerp(low, high, mask);
}

float4 srgba_to_linear_vs(float4 srgba)
{
    return float4(srgb_to_linear_vs(srgba.rgb) * srgba.a, srgba.a);
}

float4 unpack_srgba(float packed_as_float)
{
    uint packed_bits = asuint(packed_as_float);
    return float4(
        float(packed_bits & 255u),
        float((packed_bits >> 8u) & 255u),
        float((packed_bits >> 16u) & 255u),
        float((packed_bits >> 24u) & 255u)) / 255.0;
}

float3 linear_to_oklab(float3 c)
{
    float l = dot(c, float3(0.4122214708, 0.5363325363, 0.0514459929));
    float m = dot(c, float3(0.2119034982, 0.6806995451, 0.1073969566));
    float s = dot(c, float3(0.0883024619, 0.2817188376, 0.6299787005));
    float3 lms = float3(
        pow(max(l, 0.0), 1.0 / 3.0),
        pow(max(m, 0.0), 1.0 / 3.0),
        pow(max(s, 0.0), 1.0 / 3.0));
    return float3(
        dot(lms, float3(0.2104542553, 0.7936177850, -0.0040720468)),
        dot(lms, float3(1.9779984951, -2.4285922050, 0.4505937099)),
        dot(lms, float3(0.0259040371, 0.7827717662, -0.8086757660)));
}

float4 oklab_stop(float4 srgba)
{
    return float4(linear_to_oklab(srgb_to_linear_vs(srgba.rgb)), srgba.a);
}

PSIn vs_main(VSIn input)
{
    PSIn o;
    o.border_lab = float4(0.0, 0.0, 0.0, 0.0);

    if (input.i_primitive_type == 3)
    {
        // MSDF glyphs: no box AA padding.
        float2 scaled = input.a_pos * input.i_size + input.i_pos;
        o.pos = mul(u_projection, float4(scaled, 0.0, 1.0));
        o.world = float2(0.0, 0.0);
        o.center = float2(0.0, 0.0);
        o.half_size = float2(0.0, 0.0);
        o.primitive_type = input.i_primitive_type;
        o.data_a = input.i_data_a;
        o.color = srgba_to_linear_vs(input.i_color);

        float2 uv_min = input.i_data_a.xy;
        float2 uv_sz = input.i_data_a.zw;
        // y-down quad (a_pos.y=0 at top): flip v to match atlas.
        o.uv_msdf = float2(
            uv_min.x + input.a_pos.x * uv_sz.x,
            uv_min.y + (1.0 - input.a_pos.y) * uv_sz.y);
        o.msdf_sdf_scale = input.i_data_b.x;
    }
    else
    {
        float sigma = input.i_data_b.z;
        float pad = sigma > 0.0 ? max(1.0, 3.0 * sigma) : 1.0;
        float2 scaled = input.a_pos * (input.i_size + float2(2.0 * pad, 2.0 * pad))
                      + input.i_pos - float2(pad, pad);
        o.pos = mul(u_projection, float4(scaled, 0.0, 1.0));
        o.world = scaled;
        o.center = input.i_pos + input.i_size * 0.5;
        o.half_size = input.i_size * 0.5;
        o.data_a = float4(input.i_data_a.xyz, sigma);
        o.uv_msdf = float2(0.0, 0.0);
        o.msdf_sdf_scale = 0.0;

        o.primitive_type = input.i_primitive_type;
        bool fill_grad = (input.i_primitive_type & k_gradient_fill) != 0;
        bool border_grad = (input.i_primitive_type & k_gradient_border) != 0;

        float2 local = scaled - o.center;
        float angle = input.i_data_b.y;
        float2 dir = float2(cos(angle), sin(angle));
        float span = dot(abs(dir), o.half_size);
        float t = span > 0.0
                    ? 0.5 + 0.5 * dot(local, dir) / span
                    : 0.0;

        if (fill_grad)
        {
            o.color = lerp(
                oklab_stop(input.i_color),
                oklab_stop(unpack_srgba(input.i_data_a.w)),
                t);
        }
        else
        {
            o.color = srgba_to_linear_vs(input.i_color);
        }

        if (border_grad)
        {
            o.border_lab = lerp(
                oklab_stop(unpack_srgba(input.i_data_a.z)),
                oklab_stop(unpack_srgba(input.i_data_b.x)),
                t);
        }
    }
    return o;
}

float sd_round_rect(float2 p, float2 b, float r)
{
    float2 q = abs(p) - (b - float2(r, r));
    float outside = length(max(q, 0.0));
    float inside = min(max(q.x, q.y), 0.0);
    return outside + inside - r;
}

float2 rotate_point_clockwise(float2 p, float radians)
{
    float cs = cos(radians);
    float sn = sin(radians);
    return float2(cs * p.x - sn * p.y, sn * p.x + cs * p.y);
}

float sd_equilateral_triangle(float2 p, float r)
{
    const float k = sqrt(3.0);
    p.x = abs(p.x) - r;
    p.y = r / k - p.y;
    if (p.x + k * p.y > 0.0)
        p = float2(p.x - k * p.y, -k * p.x - p.y) / 2.0;
    p.x -= clamp(p.x, -2.0 * r, 0.0);
    return -length(p) * sign(p.y);
}

float sd_squircle(float2 p, float R)
{
    float x2 = p.x * p.x;
    float y2 = p.y * p.y;
    return sqrt(sqrt(x2 * x2 + y2 * y2)) - R;
}

float3 srgb_to_linear(float3 srgb)
{
    float3 low = srgb / 12.92;
    float3 high = pow((srgb + 0.055) / 1.055, 2.4);
    float3 mask = step(0.04045, srgb);
    return lerp(low, high, mask);
}

float4 srgba_to_linear(float4 srgba)
{
    return float4(srgb_to_linear(srgba.rgb) * srgba.a, srgba.a);
}

float4 unpack_border_color_linear(float packed_as_float)
{
    uint packed_bits = asuint(packed_as_float);
    float4 border_srgba = float4(
        float(packed_bits & 255u),
        float((packed_bits >> 8u) & 255u),
        float((packed_bits >> 16u) & 255u),
        float((packed_bits >> 24u) & 255u)) / 255.0;
    return srgba_to_linear(border_srgba);
}

float median_msdf(float3 v)
{
    return max(min(v.r, v.g), min(max(v.r, v.g), v.b));
}

float3 oklab_to_linear(float3 c)
{
    float l_ = c.x + 0.3963377774 * c.y + 0.2158037573 * c.z;
    float m_ = c.x - 0.1055613458 * c.y - 0.0638541728 * c.z;
    float s_ = c.x - 0.0894841775 * c.y - 1.2914855480 * c.z;
    float l = l_ * l_ * l_;
    float m = m_ * m_ * m_;
    float s = s_ * s_ * s_;
    return float3(
        +4.0767416621 * l - 3.3077115913 * m + 0.2309699292 * s,
        -1.2684380046 * l + 2.6097574011 * m - 0.3413193965 * s,
        -0.0041960863 * l - 0.7034186147 * m + 1.7076147010 * s);
}

float4 premul_oklab(float4 lab_a)
{
    float3 rgb = clamp(oklab_to_linear(lab_a.xyz), 0.0, 1.0);
    float a = clamp(lab_a.w, 0.0, 1.0);
    return float4(rgb * a, a);
}

float shape_coverage(float d, float sigma)
{
    // Sigma is flat across the quad, so the untaken side does not run.
    const float aa = 0.5;
    if (sigma > 0.0)
    {
        return 1.0 / (1.0 + exp(1.6 * d / sigma));
    }
    return saturate(smoothstep(aa, -aa, d));
}

float4 shade_shape(PSIn input, float d)
{
    bool fill_grad = (input.primitive_type & k_gradient_fill) != 0;
    bool border_grad = (input.primitive_type & k_gradient_border) != 0;
    float4 fill = fill_grad ? premul_oklab(input.color) : input.color;
    // A zero-width border leaves the antialiased fringe on the fill.
    if (input.data_a.y <= 0.0)
        return fill * shape_coverage(d, input.data_a.w);
    float4 border = border_grad ? premul_oklab(input.border_lab)
                                : unpack_border_color_linear(input.data_a.z);
    float band = smoothstep(-0.5, 0.5, d + input.data_a.y);
    return lerp(fill, border, band) * shape_coverage(d, input.data_a.w);
}

float4 ps_main(PSIn input) : SV_TARGET
{
    if ((input.primitive_type & 255) == 3)
    {
        float3 msd = u_msdf.Sample(u_msdf_samp, input.uv_msdf).rgb;
        float sd = median_msdf(msd) - 0.5;
        // The atlas only covers a limited range of distances. If that's less
        // than a pixel wide on the screen (i.e., for very small text), the
        // background wouldn't be fully transparent.
        float screen_px_distance = max(input.msdf_sdf_scale, 1.0) * sd;
        float opacity = saturate(screen_px_distance + 0.5);
        return input.color * opacity;
    }

    float2 local = input.world - input.center;
    int primitive = input.primitive_type & 255;

    if (primitive == 0)
    {
        float corner = min(
            input.data_a.x, min(input.half_size.x, input.half_size.y));
        float d = sd_round_rect(local, input.half_size, corner);
        return shade_shape(input, d);
    }

    if (primitive == 1)
    {
        float R = min(input.half_size.x, input.half_size.y);
        float d = sd_equilateral_triangle(
            rotate_point_clockwise(local, -input.data_a.x), R);
        return shade_shape(input, d);
    }

    if (primitive == 2)
    {
        float d = sd_squircle(local, input.data_a.x);
        return shade_shape(input, d);
    }

    return float4(0, 0, 0, 0);
}
