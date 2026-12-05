cbuffer BlitCB : register(b0)
{
    float4x4 u_projection;
    float2 dest_min;
    float2 dest_size;
    float opacity;
    float3 _pad;
};

Texture2D u_source : register(t0);
SamplerState u_samp : register(s0);

struct PSIn
{
    float4 pos : SV_POSITION;
    float2 uv : TEXCOORD0;
    nointerpolation float opacity : TEXCOORD1;
};

PSIn vs_main(float2 a_pos : POSITION)
{
    PSIn o;
    float2 world = a_pos * dest_size + dest_min;
    o.pos = mul(u_projection, float4(world, 0.0, 1.0));
    o.uv = a_pos;
    o.opacity = opacity;
    return o;
}

float4 ps_main(PSIn input) : SV_TARGET
{
    float4 c = u_source.Sample(u_samp, input.uv);
    return c * input.opacity;
}
