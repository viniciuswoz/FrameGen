// =============================================================================
//  FrameGen - shaders (HLSL, Shader Model 5.0 -> roda em qualquer AMD com DX11)
//
//  Pipeline por quadro real:
//    1. CS_Luma      : quadro colorido (resolucao cheia) -> luminancia em 1/2
//    2. CS_Down      : piramide de luminancia 1/4, 1/8, 1/16
//    3. CS_Motion    : estimativa de movimento por blocos 8x8, do nivel mais
//                      grosso para o mais fino (hierarquica)
//    4. CS_Median    : filtro de mediana vetorial 3x3 no fluxo final
//    5. PS_Interp    : gera o quadro intermediario no tempo t (0..1)
// =============================================================================

cbuffer Params : register(b0)
{
    uint2  gSrcSize;      // tamanho da entrada (px)
    uint2  gDstSize;      // tamanho da saida (px ou blocos)
    int    gRadius;       // raio de busca (px do nivel)
    float  gLambda;       // penalidade por se afastar da predicao (suavidade)
    float  gT;            // posicao temporal do quadro gerado (0..1)
    uint   gMode;         // 0 = interpolar, 1 = ver fluxo (debug), 2 = copiar quadro atual
    float2 gFlowUVScale;  // pixel de saida -> UV da textura de fluxo
    float2 gInvOut;       // 1 / tamanho da saida
    float  gFlowScale;    // unidade do fluxo (px do nivel 0) -> px da tela
    uint   gHasCoarse;    // 1 se existe um nivel mais grosso para predicao
    uint2  gCoarseSize;   // tamanho (em blocos) do fluxo do nivel grosso
};

Texture2D<float4> gColor      : register(t0);
Texture2D<float>  gLumaIn     : register(t1);
Texture2D<float>  gPrevLuma   : register(t2);
Texture2D<float>  gCurLuma    : register(t3);
Texture2D<float2> gCoarseFlow : register(t4);
Texture2D<float2> gFlowIn     : register(t5);
Texture2D<float4> gPrevColor  : register(t6);
Texture2D<float4> gCurColor   : register(t7);

RWTexture2D<float>  gOutLuma : register(u0);
RWTexture2D<float2> gOutFlow : register(u1);

SamplerState gLinear : register(s0);

static const float3 kLuma = float3(0.299, 0.587, 0.114);
#define BLOCK 8

// -----------------------------------------------------------------------------
// 1. Cor -> luminancia, reduzindo pela metade
// -----------------------------------------------------------------------------
[numthreads(8, 8, 1)]
void CS_Luma(uint3 id : SV_DispatchThreadID)
{
    if (any(id.xy >= gDstSize)) return;
    int2 m = int2(gSrcSize) - 1;
    int2 p = int2(id.xy) * 2;
    float3 c = gColor.Load(int3(min(p,               m), 0)).rgb
             + gColor.Load(int3(min(p + int2(1, 0), m), 0)).rgb
             + gColor.Load(int3(min(p + int2(0, 1), m), 0)).rgb
             + gColor.Load(int3(min(p + int2(1, 1), m), 0)).rgb;
    gOutLuma[id.xy] = dot(c * 0.25, kLuma);
}

// -----------------------------------------------------------------------------
// 2. Reducao 2x da luminancia (piramide)
// -----------------------------------------------------------------------------
[numthreads(8, 8, 1)]
void CS_Down(uint3 id : SV_DispatchThreadID)
{
    if (any(id.xy >= gDstSize)) return;
    int2 m = int2(gSrcSize) - 1;
    int2 p = int2(id.xy) * 2;
    float s = gLumaIn.Load(int3(min(p,               m), 0))
            + gLumaIn.Load(int3(min(p + int2(1, 0), m), 0))
            + gLumaIn.Load(int3(min(p + int2(0, 1), m), 0))
            + gLumaIn.Load(int3(min(p + int2(1, 1), m), 0));
    gOutLuma[id.xy] = s * 0.25;
}

// -----------------------------------------------------------------------------
// 3. Estimativa de movimento (block matching hierarquico)
//    Convencao: atual(p) ~= anterior(p - mv)  -> mv = deslocamento ant -> atual
// -----------------------------------------------------------------------------
float BlockSAD(int2 origin, int2 mv)
{
    int2 m = int2(gSrcSize) - 1;
    float sad = 0;
    [unroll] for (int y = 0; y < BLOCK; y++)
    [unroll] for (int x = 0; x < BLOCK; x++)
    {
        int2 p = origin + int2(x, y);
        float c = gCurLuma .Load(int3(clamp(p,      int2(0, 0), m), 0));
        float a = gPrevLuma.Load(int3(clamp(p - mv, int2(0, 0), m), 0));
        sad += abs(c - a);
    }
    return sad;
}

float Cost(int2 origin, int2 mv, float2 pred)
{
    float2 d = float2(mv) - pred;
    return BlockSAD(origin, mv) + gLambda * (abs(d.x) + abs(d.y));
}

[numthreads(8, 8, 1)]
void CS_Motion(uint3 id : SV_DispatchThreadID)
{
    if (any(id.xy >= gDstSize)) return;
    int2 origin = int2(id.xy) * BLOCK;

    // Predicao vinda do nivel mais grosso (vetor x2 porque a resolucao dobra)
    float2 pred = 0;
    if (gHasCoarse != 0)
    {
        uint2 c = min(id.xy / 2, gCoarseSize - 1);
        pred = gCoarseFlow.Load(int3(c, 0)) * 2.0;
    }

    // Escolhe o melhor ponto de partida: predicao ou vetor zero
    int2 center = int2(round(pred));
    float best = Cost(origin, center, pred);
    float zc = Cost(origin, int2(0, 0), pred);
    if (zc < best) { best = zc; center = int2(0, 0); }

    // Busca completa ao redor do ponto de partida
    int2 bestMv = center;
    for (int dy = -gRadius; dy <= gRadius; dy++)
    for (int dx = -gRadius; dx <= gRadius; dx++)
    {
        int2 mv = center + int2(dx, dy);
        float c = Cost(origin, mv, pred);
        if (c < best) { best = c; bestMv = mv; }
    }

    // Refinamento sub-pixel por ajuste de parabola
    float2 sub = 0;
    {
        float l = Cost(origin, bestMv - int2(1, 0), pred);
        float r = Cost(origin, bestMv + int2(1, 0), pred);
        float u = Cost(origin, bestMv - int2(0, 1), pred);
        float d = Cost(origin, bestMv + int2(0, 1), pred);
        float dxDen = l + r - 2 * best;
        float dyDen = u + d - 2 * best;
        if (dxDen > 1e-4) sub.x = clamp(0.5 * (l - r) / dxDen, -0.5, 0.5);
        if (dyDen > 1e-4) sub.y = clamp(0.5 * (u - d) / dyDen, -0.5, 0.5);
    }

    gOutFlow[id.xy] = float2(bestMv) + sub;
}

// -----------------------------------------------------------------------------
// 4. Mediana vetorial 3x3 (remove vetores errados isolados)
// -----------------------------------------------------------------------------
[numthreads(8, 8, 1)]
void CS_Median(uint3 id : SV_DispatchThreadID)
{
    if (any(id.xy >= gDstSize)) return;
    int2 m = int2(gDstSize) - 1;
    float2 v[9];
    [unroll] for (int i = 0; i < 9; i++)
    {
        int2 p = clamp(int2(id.xy) + int2(i % 3 - 1, i / 3 - 1), int2(0, 0), m);
        v[i] = gFlowIn.Load(int3(p, 0));
    }
    float bestSum = 1e30;
    float2 best = v[4];
    [unroll] for (int a = 0; a < 9; a++)
    {
        float s = 0;
        [unroll] for (int b = 0; b < 9; b++) s += length(v[a] - v[b]);
        if (s < bestSum) { bestSum = s; best = v[a]; }
    }
    gOutFlow[id.xy] = best;
}

// -----------------------------------------------------------------------------
// 5. Geracao do quadro intermediario
// -----------------------------------------------------------------------------
struct VSOut { float4 pos : SV_Position; float2 uv : TEXCOORD0; };

VSOut VS_Full(uint vid : SV_VertexID)
{
    VSOut o;
    float2 uv = float2((vid << 1) & 2, vid & 2);
    o.uv  = uv;
    o.pos = float4(uv * float2(2, -2) + float2(-1, 1), 0, 1);
    return o;
}

float3 FlowColor(float2 mv)
{
    float ang = atan2(mv.y, mv.x) / 6.2831853 + 0.5;
    float mag = saturate(length(mv) / 40.0);
    float3 hue = saturate(abs(frac(ang + float3(0, 2.0 / 3.0, 1.0 / 3.0)) * 6 - 3) - 1);
    return lerp(float3(1, 1, 1), hue, mag);
}

float4 PS_Interp(VSOut i) : SV_Target
{
    float2 mvPx = gFlowIn.SampleLevel(gLinear, i.pos.xy * gFlowUVScale, 0) * gFlowScale;

    if (gMode == 1) return float4(FlowColor(mvPx), 1);
    if (gMode == 2) return float4(gCurColor.SampleLevel(gLinear, i.uv, 0).rgb, 1);

    float2 mvUV = mvPx * gInvOut;
    float  t    = gT;

    // O conteudo no ponto p do quadro gerado veio de p - t*mv no anterior
    // e vai para p + (1-t)*mv no atual.
    float3 a = gPrevColor.SampleLevel(gLinear, i.uv - t * mvUV, 0).rgb;
    float3 b = gCurColor .SampleLevel(gLinear, i.uv + (1 - t) * mvUV, 0).rgb;

    // Se as duas amostras discordam (oclusao / vetor errado), usa o quadro
    // real mais proximo no tempo em vez de misturar fantasmas.
    float agree = saturate(1.0 - dot(abs(a - b), kLuma) * 5.0);
    float w = lerp(t < 0.5 ? 0.0 : 1.0, t, agree);
    return float4(lerp(a, b, w), 1);
}
