// =============================================================================
//  FrameGen - shaders (HLSL, Shader Model 5.0 -> roda em qualquer AMD com DX11)
//
//  Pipeline por quadro real:
//    1. CS_Luma      : quadro colorido (resolucao cheia) -> luminancia em 1/2
//    2. CS_Down      : piramide de luminancia 1/4, 1/8, 1/16
//    3. CS_Motion    : estimativa de movimento por blocos 8x8, do nivel mais
//                      grosso para o mais fino (hierarquica)
//    4. CS_Median    : filtro de mediana vetorial 3x3 no fluxo final
//
//  Por quadro exibido (tempo t, 0..1):
//    5. CS_Select    : (Equilibrado/Qualidade) escolhe, em meia resolucao e na
//                      luminancia, o melhor vetor entre 5 ou 8 candidatos
//    6. PS_Interp    : gera o quadro em resolucao cheia; refina a escolha entre
//                      os 4 vetores vizinhos e mistura o anterior e o atual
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
    uint   gQuality;      // gerador: 0 = Desempenho, 1 = Equilibrado, 2 = Qualidade
    uint3  gPad;
};

Texture2D<float4> gColor      : register(t0);
Texture2D<float>  gLumaIn     : register(t1);
Texture2D<float>  gPrevLuma   : register(t2);
Texture2D<float>  gCurLuma    : register(t3);
Texture2D<float2> gCoarseFlow : register(t4);
Texture2D<float2> gFlowIn     : register(t5);
Texture2D<float4> gPrevColor  : register(t6);
Texture2D<float4> gCurColor   : register(t7);
Texture2D<float2> gSelFlow    : register(t8);   // vetores escolhidos (CS_Select)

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

    // Pontos de partida candidatos: o vetor do bloco "pai" no nivel grosso e
    // dos 4 vizinhos dele (x2 porque a resolucao dobra). Testar os vizinhos
    // evita que a borda de um objeto herde o movimento do fundo.
    float2 pred = 0;
    int2   center = int2(0, 0);
    float  best = 1e30;
    if (gHasCoarse != 0)
    {
        int2 c  = int2(min(id.xy / 2, gCoarseSize - 1));
        int2 cm = int2(gCoarseSize) - 1;
        static const int2 kOff[5] = { int2(0, 0), int2(-1, 0), int2(1, 0), int2(0, -1), int2(0, 1) };
        [unroll] for (int k = 0; k < 5; k++)
        {
            float2 pk = gCoarseFlow.Load(int3(clamp(c + kOff[k], int2(0, 0), cm), 0)) * 2.0;
            int2   ck = int2(round(pk));
            float  ek = Cost(origin, ck, pk);
            if (ek < best) { best = ek; center = ck; pred = pk; }
        }
    }
    else
    {
        best = Cost(origin, center, pred);
    }

    // O vetor zero tambem e candidato (HUD, textos e cenario parado)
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

// Vetor (em px de tela) do bloco b da textura de fluxo
float2 FlowAt(int2 b, int2 dims)
{
    return gFlowIn.Load(int3(clamp(b, int2(0, 0), dims - 1), 0)) * gFlowScale;
}

// -----------------------------------------------------------------------------
// 5. Escolha do vetor por pixel, em meia resolucao (Equilibrado e Qualidade)
//
//    O campo de fluxo e por blocos e esta na grade do quadro ATUAL. Misturar
//    vetores de blocos vizinhos na borda entre um objeto e o fundo cria um vetor
//    que nao pertence a nenhum dos dois, e e isso que "entorta" a imagem. Por
//    isso testamos candidatos e ficamos com o que faz o quadro anterior e o
//    atual concordarem. Fazer isso na luminancia em 1/2 custa ~1/8 do que custava
//    em cores na resolucao cheia e erra menos (a imagem reduzida tem menos ruido).
//    gSrcSize/gDstSize = tamanho da luminancia 1/2; vetores em px de tela.
// -----------------------------------------------------------------------------
float LumaCost(float2 hp, float2 mvPx, float t, uint taps, float2 invHalf)
{
    float2 mvH = mvPx * 0.5;                          // px de tela -> px de meia resolucao
    float2 ua = (hp - t * mvH) * invHalf;
    float2 ub = (hp + (1 - t) * mvH) * invHalf;
    float2 o  = invHalf;                              // 1 px de meia resolucao = 2 px de tela
    float c = 2.0 * abs(gPrevLuma.SampleLevel(gLinear, ua, 0) - gCurLuma.SampleLevel(gLinear, ub, 0));
    float n = 2.0;
    c += abs(gPrevLuma.SampleLevel(gLinear, ua + o, 0) - gCurLuma.SampleLevel(gLinear, ub + o, 0));
    c += abs(gPrevLuma.SampleLevel(gLinear, ua - o, 0) - gCurLuma.SampleLevel(gLinear, ub - o, 0));
    n += 2.0;
    if (taps >= 5)
    {
        float2 o2 = float2(-o.x, o.y);
        c += abs(gPrevLuma.SampleLevel(gLinear, ua + o2, 0) - gCurLuma.SampleLevel(gLinear, ub + o2, 0));
        c += abs(gPrevLuma.SampleLevel(gLinear, ua - o2, 0) - gCurLuma.SampleLevel(gLinear, ub - o2, 0));
        n += 2.0;
    }
    bool outA = any(ua < 0.0) || any(ua > 1.0);
    bool outB = any(ub < 0.0) || any(ub > 1.0);
    return c / n + (outA || outB ? 0.05 : 0.0);
}

[numthreads(8, 8, 1)]
void CS_Select(uint3 id : SV_DispatchThreadID)
{
    if (any(id.xy >= gDstSize)) return;
    uint fw, fh; gFlowIn.GetDimensions(fw, fh);
    int2 dims = int2(fw, fh);
    float2 invHalf = 1.0 / float2(gSrcSize);
    float2 hp = float2(id.xy) + 0.5;                  // centro em px de meia resolucao
    float2 px = hp * 2.0;                             // em px de tela
    float  t  = gT;

    float2 mvSmooth = gFlowIn.SampleLevel(gLinear, px * gFlowUVScale, 0) * gFlowScale;
    float2 bf    = px * gFlowUVScale * float2(dims) - 0.5;   // posicao em blocos
    int2   b0    = int2(floor(bf));
    float2 pProj = bf + 0.5 + (1 - t) * mvSmooth / (gFlowScale * BLOCK);
    float2 pBack = bf + 0.5 - t * mvSmooth / (gFlowScale * BLOCK);

    // Pequena preferencia pelo vetor suave (0.80) e pelo zero (0.90), para nao
    // trocar de vetor a toa em areas lisas (onde todos os candidatos empatam).
    float2 mv = mvSmooth;
    float  bestCost = 1e30;
    if (gQuality == 1)
    {
        float2 cand[5];
        cand[0] = mvSmooth;                                      // suave
        cand[1] = FlowAt(int2(floor(bf + 0.5)), dims);           // bloco mais proximo
        cand[2] = float2(0, 0);                                  // parado (HUD, texto)
        cand[3] = FlowAt(int2(floor(pProj)), dims);              // para onde o objeto vai
        cand[4] = FlowAt(int2(floor(pBack)), dims);              // de onde o objeto veio
        static const float kBias5[5] = { 0.80, 1.0, 0.90, 1.0, 1.0 };
        [unroll] for (int k = 0; k < 5; k++)
        {
            float c = (LumaCost(hp, cand[k], t, 3, invHalf) + 0.004) * kBias5[k];
            if (c < bestCost) { bestCost = c; mv = cand[k]; }
        }
    }
    else
    {
        float2 cand[8];
        cand[0] = mvSmooth;                                      // suave (bom no meio dos objetos)
        cand[1] = FlowAt(b0,               dims);                // 4 blocos mais proximos
        cand[2] = FlowAt(b0 + int2(1, 0),  dims);
        cand[3] = FlowAt(b0 + int2(0, 1),  dims);
        cand[4] = FlowAt(b0 + int2(1, 1),  dims);
        cand[5] = float2(0, 0);                                  // parado (HUD, texto)
        // O que esta neste ponto no tempo t estara em p + (1-t)*mv no quadro
        // atual: o vetor daquele bloco e candidato forte para objetos rapidos.
        cand[6] = FlowAt(int2(floor(pProj)), dims);
        cand[7] = FlowAt(int2(floor(pBack)), dims);
        static const float kBias8[8] = { 0.80, 1.0, 1.0, 1.0, 1.0, 0.90, 1.0, 1.0 };
        [unroll] for (int k = 0; k < 8; k++)
        {
            float c = (LumaCost(hp, cand[k], t, 5, invHalf) + 0.004) * kBias8[k];
            if (c < bestCost) { bestCost = c; mv = cand[k]; }
        }
    }
    gOutFlow[id.xy] = mv;
}

// -----------------------------------------------------------------------------
// 6. Geracao do quadro intermediario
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

float Luma(Texture2D<float4> tex, float2 uv)
{
    return dot(tex.SampleLevel(gLinear, uv, 0).rgb, kLuma);
}

// Erro de um vetor candidato no ponto uv do quadro gerado: compara o anterior
// (recuado t*mv) com o atual (avancado (1-t)*mv). Vetor certo -> as duas
// imagens concordam -> erro baixo. taps: 1 (so o centro), 3 ou 5 pontos.
float MatchCost(float2 uv, float2 mvPx, float t, uint taps)
{
    float2 mvUV = mvPx * gInvOut;
    float2 ua = uv - t * mvUV;
    float2 ub = uv + (1 - t) * mvUV;
    float2 o  = 2.0 * gInvOut;
    float c = 2.0 * abs(Luma(gPrevColor, ua) - Luma(gCurColor, ub));
    float n = 2.0;
    if (taps >= 3)
    {
        c += abs(Luma(gPrevColor, ua + float2( o.x,  o.y)) - Luma(gCurColor, ub + float2( o.x,  o.y)));
        c += abs(Luma(gPrevColor, ua + float2(-o.x, -o.y)) - Luma(gCurColor, ub + float2(-o.x, -o.y)));
        n += 2.0;
    }
    if (taps >= 5)
    {
        c += abs(Luma(gPrevColor, ua + float2(-o.x,  o.y)) - Luma(gCurColor, ub + float2(-o.x,  o.y)));
        c += abs(Luma(gPrevColor, ua + float2( o.x, -o.y)) - Luma(gCurColor, ub + float2( o.x, -o.y)));
        n += 2.0;
    }
    // Amostras fora da tela nao valem: penaliza
    bool outA = any(ua < 0.0) || any(ua > 1.0);
    bool outB = any(ub < 0.0) || any(ub > 1.0);
    return c / n + (outA || outB ? 0.05 : 0.0);
}

float4 PS_Interp(VSOut i) : SV_Target
{
    uint fw, fh; gFlowIn.GetDimensions(fw, fh);
    int2 dims = int2(fw, fh);
    float2 mvSmooth = gFlowIn.SampleLevel(gLinear, i.pos.xy * gFlowUVScale, 0) * gFlowScale;

    if (gMode == 1) return float4(FlowColor(mvSmooth), 1);
    if (gMode == 2) return float4(gCurColor.SampleLevel(gLinear, i.uv, 0).rgb, 1);

    float t = gT;

    float2 mv = mvSmooth;
    if (gQuality == 0)
    {
        // Desempenho: so o vetor suave ou "parado", testados num ponto
        float cs = (MatchCost(i.uv, mvSmooth, t, 1) + 0.004) * 0.80;
        float cz = (MatchCost(i.uv, float2(0, 0), t, 1) + 0.004) * 0.90;
        if (cz < cs) mv = float2(0, 0);
    }
    else
    {
        // Equilibrado/Qualidade: o CS_Select ja escolheu um vetor a cada 2x2 px.
        // Aqui, em resolucao cheia, ficamos com o melhor dos 4 vizinhos, para a
        // borda dos objetos continuar nitida.
        uint sw, sh; gSelFlow.GetDimensions(sw, sh);
        int2   sMax = int2(sw, sh) - 1;
        float2 hpos = i.pos.xy * 0.5 - 0.5;
        int2   h0 = clamp(int2(floor(hpos)), int2(0, 0), sMax);
        int2   h1 = min(h0 + 1, sMax);
        float2 c[4];
        c[0] = gSelFlow.Load(int3(h0, 0));
        c[1] = gSelFlow.Load(int3(h1.x, h0.y, 0));
        c[2] = gSelFlow.Load(int3(h0.x, h1.y, 0));
        c[3] = gSelFlow.Load(int3(h1, 0));
        float2 d = max(max(abs(c[1] - c[0]), abs(c[2] - c[0])), abs(c[3] - c[0]));
        mv = c[0];
        if (max(d.x, d.y) > 0.25)                     // vizinhos discordam: borda de objeto
        {
            float bestCost = MatchCost(i.uv, c[0], t, 1);
            [unroll] for (int k = 1; k < 4; k++)
            {
                float cost = MatchCost(i.uv, c[k], t, 1);
                if (cost < bestCost - 1e-6) { bestCost = cost; mv = c[k]; }
            }
        }
    }

    float2 mvUV = mv * gInvOut;
    float2 ua = i.uv - t * mvUV;
    float2 ub = i.uv + (1 - t) * mvUV;
    float3 a = gPrevColor.SampleLevel(gLinear, ua, 0).rgb;
    float3 b = gCurColor .SampleLevel(gLinear, ub, 0).rgb;

    // Mistura normal ponderada pelo tempo. Se nem o melhor vetor faz as duas
    // imagens concordarem (area que apareceu/sumiu), usa so o quadro real mais
    // proximo no tempo, em vez de misturar dois "fantasmas".
    float w = t;
    float agree = saturate(1.0 - (dot(abs(a - b), kLuma) - 0.03) * 6.0);
    w = lerp(t < 0.5 ? 0.0 : 1.0, w, agree);

    // Se um dos lados saiu da tela, usa o outro
    if (any(ua < 0.0) || any(ua > 1.0)) w = 1.0;
    if (any(ub < 0.0) || any(ub > 1.0)) w = 0.0;

    return float4(lerp(a, b, w), 1);
}
