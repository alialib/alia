struct VSIn
{
    float2 pos : POSITION;
};

float4 vs_main(VSIn input) : SV_POSITION
{
    return float4(input.pos, 0.0, 1.0);
}
