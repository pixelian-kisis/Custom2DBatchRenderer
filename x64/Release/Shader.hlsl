cbuffer ScreenBuffer : register(b0)
{
    float2 u_ScreenSize; // float2(1280.0f, 720.0f)
    float2 u_Padding;
};

Texture2D g_Texture : register(t0);
SamplerState g_Sampler : register(s0);

struct VS_INPUT
{
    float3 pos : POSITION;
    float4 color : COLOR;
    float2 uv : TEXCOORD;
};

struct PS_INPUT
{
    float4 pos : SV_POSITION;
    float4 color : COLOR;
    float2 uv : TEXCOORD;
};

// 정점 셰이더: 픽셀 좌표 -> NDC 좌표 (-1.0 ~ 1.0) 변환
PS_INPUT VSMain(VS_INPUT input)
{
    PS_INPUT output;
    
    // (0, 0)을 좌측 상단으로 하는 2D 픽셀 직교 투영 변환
    float ndcX = (input.pos.x / u_ScreenSize.x) * 2.0f - 1.0f;
    float ndcY = 1.0f - (input.pos.y / u_ScreenSize.y) * 2.0f;
    
    output.pos = float4(ndcX, ndcY, 0.0f, 1.0f);
    output.color = input.color;
    output.uv = input.uv;
    return output;
}

// 픽셀 셰이더
float4 PSMain(PS_INPUT input) : SV_TARGET
{
    float4 texColor = g_Texture.Sample(g_Sampler, input.uv);
    return texColor * input.color;
}