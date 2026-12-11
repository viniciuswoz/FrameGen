// =============================================================================
//  FrameGen - gerador de quadros por captura de tela (estilo Lossless Scaling)
//  Direct3D 11 + DXGI Desktop Duplication + DirectComposition
//
//  Como funciona:
//    - Captura o monitor principal (o jogo deve estar em "tela cheia sem bordas").
//    - Para cada quadro real novo, calcula o movimento entre ele e o anterior.
//    - Mostra (N-1) quadros gerados + o quadro real numa janela transparente a
//      cliques por cima do jogo. A propria janela e excluida da captura.
//
//  Atalhos:
//    Ctrl+Alt+F  liga/desliga          Ctrl+Alt+2/3/4  multiplicador 2x/3x/4x
//    Ctrl+Alt+V  ver vetores de fluxo  Ctrl+Alt+Q      sair
//    Ctrl+Alt+G  troca o gerador (Desempenho / Equilibrado / Qualidade)
// =============================================================================
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <d3d11.h>
#include <dxgi1_2.h>
#include <dxgi1_3.h>
#include <avrt.h>
#include <dcomp.h>
#include <d2d1_1.h>
#include <dwrite.h>
#include <d3dcompiler.h>
#include <wrl/client.h>
#include <cstdio>
#include <cstdint>
#include <string>
#include <cstring>
#include <cwchar>
#include <cmath>
#include <algorithm>
#include <initializer_list>
#include <utility>
#include "ui.h"

using Microsoft::WRL::ComPtr;

// ---------------------------------------------------------------------------
// Configuracao
// ---------------------------------------------------------------------------
static const int    kLevels        = 4;     // piramide: 1/2, 1/4, 1/8, 1/16
static const int    kRadiusCoarse  = 4;     // raio de busca no nivel mais grosso
static const int    kRadiusFine    = 2;     // raio de refinamento nos demais
static const float  kLambda        = 0.03f; // suavidade do campo de movimento (maior = menos vetores soltos)

// ---------------------------------------------------------------------------
// Estado global
// ---------------------------------------------------------------------------
struct Params {                    // deve bater com o cbuffer do HLSL (64 bytes)
    uint32_t srcSize[2];
    uint32_t dstSize[2];
    int32_t  radius;
    float    lambda;
    float    t;
    uint32_t mode;
    float    flowUVScale[2];
    float    invOut[2];
    float    flowScale;
    uint32_t hasCoarse;
    uint32_t coarseSize[2];
    uint32_t quality;              // gerador escolhido (ui.h: Generator)
    uint32_t pad[3];
};
static_assert(sizeof(Params) == 80, "Params precisa ter 80 bytes");

struct Tex {
    ComPtr<ID3D11Texture2D>           tex;
    ComPtr<ID3D11ShaderResourceView> srv;
    ComPtr<ID3D11UnorderedAccessView> uav;
    UINT w = 0, h = 0;
};

SharedState gState;                        // compartilhado com a janela de controle (ui.cpp)
SystemInfo  gSysInfo;                      // placa de video e monitor detectados
static auto& gRunning    = gState.running;
static auto& gEnabled    = gState.enabled;
static auto& gDebugFlow  = gState.debugFlow;
static auto& gMultiplier = gState.multiplier;
static auto& gGenerator  = gState.generator;

static HWND  gHwnd       = nullptr;
static bool  gResetHistory = true;

static ComPtr<ID3D11Device>           gDev;
static ComPtr<ID3D11DeviceContext>    gCtx;
static ComPtr<IDXGIOutput1>           gOutput;
static ComPtr<IDXGIOutputDuplication> gDupl;
static ComPtr<IDXGISwapChain1>        gSwap;
static ComPtr<ID3D11RenderTargetView> gRtv;
static ComPtr<IDCompositionDevice>    gDcomp;
static ComPtr<IDCompositionTarget>    gDcompTarget;
static ComPtr<IDCompositionVisual>    gDcompVisual;

static ComPtr<ID3D11ComputeShader> gCsLuma, gCsDown, gCsMotion, gCsMedian, gCsSelect;
static ComPtr<ID3D11VertexShader>  gVsFull;
static ComPtr<ID3D11PixelShader>   gPsInterp;
static ComPtr<ID3D11Buffer>        gCb;
static ComPtr<ID3D11SamplerState>  gSampler;

static UINT gW = 0, gH = 0;                // resolucao da tela
static Tex  gCap[2];                       // quadros reais (anterior/atual)
static Tex  gLuma[2][kLevels];             // piramides de luminancia
static Tex  gFlow[kLevels];                // fluxo por nivel (em blocos 8x8)
static Tex  gFlowMed;                      // fluxo final filtrado
static Tex  gSel;                          // vetor escolhido por pixel (meia resolucao)
static int  gCur = 0;                      // indice do quadro atual

static double gQpcFreq = 1.0;

// Indicador no jogo (definidos mais abaixo; o back buffer muda de tamanho antes)
static void OsdReleaseTarget();
static void OsdBindTarget();

// ---------------------------------------------------------------------------
// Utilidades
// ---------------------------------------------------------------------------
static void Fail(const char* what, HRESULT hr, const char* details = nullptr)
{
    fprintf(stderr, "[ERRO] %s (hr=0x%08lX)\n", what, (unsigned long)hr);
    std::string msg = what;
    char code[32]; snprintf(code, sizeof(code), "\n\nCodigo: 0x%08lX", (unsigned long)hr);
    msg += code;
    if (details) { msg += "\n\n"; msg += details; }
    MessageBoxA(nullptr, msg.c_str(), "FrameGen - erro", MB_ICONERROR);
    ExitProcess(1);
}
#define CHECK(x, msg) do { HRESULT _hr = (x); if (FAILED(_hr)) Fail(msg, _hr); } while (0)

static double NowSec()
{
    LARGE_INTEGER t; QueryPerformanceCounter(&t);
    return double(t.QuadPart) / gQpcFreq;
}

static HANDLE gTimer = nullptr;
static void WaitUntil(double target)
{
    double rem = target - NowSec();
    if (rem > 0.002) {                       // dorme ate ~1 ms antes
        LARGE_INTEGER due; due.QuadPart = -(LONGLONG)((rem - 0.001) * 1e7);
        SetWaitableTimer(gTimer, &due, 0, nullptr, nullptr, FALSE);
        WaitForSingleObject(gTimer, INFINITE);
    }
    while (NowSec() < target) YieldProcessor(); // espera fina
}

static UINT DivUp(UINT a, UINT b) { return (a + b - 1) / b; }

static Tex MakeTex(UINT w, UINT h, DXGI_FORMAT fmt, bool uav)
{
    Tex t; t.w = w; t.h = h;
    D3D11_TEXTURE2D_DESC d = {};
    d.Width = w; d.Height = h; d.MipLevels = 1; d.ArraySize = 1;
    d.Format = fmt; d.SampleDesc.Count = 1; d.Usage = D3D11_USAGE_DEFAULT;
    d.BindFlags = D3D11_BIND_SHADER_RESOURCE | (uav ? D3D11_BIND_UNORDERED_ACCESS : 0);
    CHECK(gDev->CreateTexture2D(&d, nullptr, &t.tex), "CreateTexture2D");
    CHECK(gDev->CreateShaderResourceView(t.tex.Get(), nullptr, &t.srv), "CreateSRV");
    if (uav) CHECK(gDev->CreateUnorderedAccessView(t.tex.Get(), nullptr, &t.uav), "CreateUAV");
    return t;
}

// ---------------------------------------------------------------------------
// Shaders
// ---------------------------------------------------------------------------
static std::wstring ExeDir()
{
    wchar_t path[MAX_PATH]; GetModuleFileNameW(nullptr, path, MAX_PATH);
    std::wstring s(path);
    return s.substr(0, s.find_last_of(L"\\/") + 1);
}

static ComPtr<ID3DBlob> Compile(const char* entry, const char* target)
{
    std::wstring file = ExeDir() + L"shaders\\framegen.hlsl";
    ComPtr<ID3DBlob> code, err;
    HRESULT hr = D3DCompileFromFile(file.c_str(), nullptr, nullptr, entry, target,
                                    D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &code, &err);
    if (FAILED(hr)) {
        const char* details = err ? (const char*)err->GetBufferPointer()
                                  : "Verifique se a pasta 'shaders' esta junto do FrameGen.exe.";
        Fail("Falha ao compilar shaders/framegen.hlsl", hr, details);
    }
    return code;
}

static void CreateShaders()
{
    auto cs = [](const char* e, ComPtr<ID3D11ComputeShader>& out) {
        auto b = Compile(e, "cs_5_0");
        CHECK(gDev->CreateComputeShader(b->GetBufferPointer(), b->GetBufferSize(), nullptr, &out), e);
    };
    cs("CS_Luma", gCsLuma);
    cs("CS_Down", gCsDown);
    cs("CS_Motion", gCsMotion);
    cs("CS_Median", gCsMedian);
    cs("CS_Select", gCsSelect);

    auto vs = Compile("VS_Full", "vs_5_0");
    CHECK(gDev->CreateVertexShader(vs->GetBufferPointer(), vs->GetBufferSize(), nullptr, &gVsFull), "VS");
    auto ps = Compile("PS_Interp", "ps_5_0");
    CHECK(gDev->CreatePixelShader(ps->GetBufferPointer(), ps->GetBufferSize(), nullptr, &gPsInterp), "PS");

    D3D11_BUFFER_DESC bd = {};
    bd.ByteWidth = sizeof(Params); bd.Usage = D3D11_USAGE_DEFAULT;
    bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    CHECK(gDev->CreateBuffer(&bd, nullptr, &gCb), "CreateBuffer CB");

    D3D11_SAMPLER_DESC sd = {};
    sd.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    sd.MaxLOD = D3D11_FLOAT32_MAX;
    CHECK(gDev->CreateSamplerState(&sd, &gSampler), "CreateSampler");
}

// ---------------------------------------------------------------------------
// Recursos dependentes da resolucao
// ---------------------------------------------------------------------------
static void CreateSizedResources(UINT w, UINT h, DXGI_FORMAT capFmt)
{
    gW = w; gH = h;
    for (int i = 0; i < 2; i++) gCap[i] = MakeTex(w, h, capFmt, false);

    UINT lw = DivUp(w, 2), lh = DivUp(h, 2);
    for (int l = 0; l < kLevels; l++) {
        for (int i = 0; i < 2; i++) gLuma[i][l] = MakeTex(lw, lh, DXGI_FORMAT_R16_FLOAT, true);
        gFlow[l] = MakeTex(DivUp(lw, 8), DivUp(lh, 8), DXGI_FORMAT_R16G16_FLOAT, true);
        lw = DivUp(lw, 2); lh = DivUp(lh, 2);
    }
    gFlowMed = MakeTex(gFlow[0].w, gFlow[0].h, DXGI_FORMAT_R16G16_FLOAT, true);
    gSel     = MakeTex(gLuma[0][0].w, gLuma[0][0].h, DXGI_FORMAT_R16G16_FLOAT, true);

    gRtv.Reset();
    OsdReleaseTarget();
    CHECK(gSwap->ResizeBuffers(2, w, h, DXGI_FORMAT_B8G8R8A8_UNORM, 0), "ResizeBuffers");
    ComPtr<ID3D11Texture2D> bb;
    CHECK(gSwap->GetBuffer(0, IID_PPV_ARGS(&bb)), "GetBuffer");
    CHECK(gDev->CreateRenderTargetView(bb.Get(), nullptr, &gRtv), "CreateRTV");
    bb.Reset();
    OsdBindTarget();
    gResetHistory = true;
    printf("Resolucao: %ux%u\n", w, h);
}

// ---------------------------------------------------------------------------
// Passes de GPU
// ---------------------------------------------------------------------------
static void SetParams(const Params& p) { gCtx->UpdateSubresource(gCb.Get(), 0, nullptr, &p, 0, 0); }

static void UnbindCompute()
{
    ID3D11ShaderResourceView*  nullSrv[8] = {};
    ID3D11UnorderedAccessView* nullUav[2] = {};
    gCtx->CSSetShaderResources(0, 8, nullSrv);
    gCtx->CSSetUnorderedAccessViews(0, 2, nullUav, nullptr);
}

static void Dispatch(ID3D11ComputeShader* cs, const Params& p,
                     std::initializer_list<std::pair<UINT, ID3D11ShaderResourceView*>> srvs,
                     UINT uavSlot, ID3D11UnorderedAccessView* uav)
{
    SetParams(p);
    gCtx->CSSetShader(cs, nullptr, 0);
    gCtx->CSSetConstantBuffers(0, 1, gCb.GetAddressOf());
    for (auto& s : srvs) gCtx->CSSetShaderResources(s.first, 1, &s.second);
    gCtx->CSSetUnorderedAccessViews(uavSlot, 1, &uav, nullptr);
    gCtx->Dispatch(DivUp(p.dstSize[0], 8), DivUp(p.dstSize[1], 8), 1);
    UnbindCompute();
}

// ---------------------------------------------------------------------------
// Medicao do tempo de GPU (consultas de timestamp, lidas sem bloquear)
// ---------------------------------------------------------------------------
struct GpuTimer { ComPtr<ID3D11Query> disjoint, t0, t1; bool pending = false; };
static GpuTimer  gGpuT[8];
static int       gGpuNext = 0;
static GpuTimer* gGpuOpen = nullptr;
static double    gGpuSumMs = 0;            // soma do tempo de GPU desde a ultima estatistica

static void GpuTimerInit()
{
    D3D11_QUERY_DESC dj = {D3D11_QUERY_TIMESTAMP_DISJOINT, 0}, ts = {D3D11_QUERY_TIMESTAMP, 0};
    for (auto& g : gGpuT) {
        if (FAILED(gDev->CreateQuery(&dj, &g.disjoint)) || FAILED(gDev->CreateQuery(&ts, &g.t0)) ||
            FAILED(gDev->CreateQuery(&ts, &g.t1))) { g.disjoint.Reset(); }
    }
}
static void GpuBegin()
{
    if (gGpuOpen) return;
    GpuTimer& g = gGpuT[gGpuNext];
    if (!g.disjoint || g.pending) return;      // ainda esperando o resultado anterior: pula
    gCtx->Begin(g.disjoint.Get());
    gCtx->End(g.t0.Get());
    gGpuOpen = &g;
}
static void GpuEnd()
{
    if (!gGpuOpen) return;
    gCtx->End(gGpuOpen->t1.Get());
    gCtx->End(gGpuOpen->disjoint.Get());
    gGpuOpen->pending = true;
    gGpuOpen = nullptr;
    gGpuNext = (gGpuNext + 1) % 8;
}
static void GpuCollect()
{
    for (auto& g : gGpuT) {
        if (!g.pending) continue;
        D3D11_QUERY_DATA_TIMESTAMP_DISJOINT dj; UINT64 a = 0, b = 0;
        const UINT f = D3D11_ASYNC_GETDATA_DONOTFLUSH;
        if (gCtx->GetData(g.disjoint.Get(), &dj, sizeof(dj), f) != S_OK) continue;
        if (gCtx->GetData(g.t0.Get(), &a, sizeof(a), f) != S_OK) continue;
        if (gCtx->GetData(g.t1.Get(), &b, sizeof(b), f) != S_OK) continue;
        g.pending = false;
        if (!dj.Disjoint && dj.Frequency && b > a) gGpuSumMs += double(b - a) * 1000.0 / double(dj.Frequency);
    }
}

// ---------------------------------------------------------------------------
// Indicador no jogo: um selo no canto da tela, desenhado com Direct2D por cima
// do quadro gerado. Como o overlay fica fora da captura, ele nao entra no
// proximo quadro. A fileira de tracos mostra os ultimos refreshes: branco =
// chegou quadro novo do jogo, roxo = quadro que so existe porque o FrameGen gerou.
// ---------------------------------------------------------------------------
static ComPtr<ID2D1Factory1>       gD2dFactory;
static ComPtr<ID2D1DeviceContext>  gD2dCtx;
static ComPtr<ID2D1Bitmap1>        gD2dTarget;
static ComPtr<ID2D1SolidColorBrush> gOsdBrush;
static ComPtr<IDWriteTextFormat>   gOsdTitle, gOsdText, gOsdTextR;
static bool     gOsdOk = false;
static float    gOsdScale = 1.0f;
static uint32_t gOsdBits = 0;              // 1 bit por quadro exibido (1 = gerado)
static const int kOsdTicks = 24;

static void OsdInit()
{
    D2D1_FACTORY_OPTIONS fo = {};
    if (FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, __uuidof(ID2D1Factory1), &fo,
                                 reinterpret_cast<void**>(gD2dFactory.GetAddressOf())))) return;
    ComPtr<IDXGIDevice> dxgi;
    ComPtr<ID2D1Device> dev;
    if (FAILED(gDev.As(&dxgi)) || FAILED(gD2dFactory->CreateDevice(dxgi.Get(), &dev)) ||
        FAILED(dev->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE, &gD2dCtx))) return;
    ComPtr<IDWriteFactory> dw;
    if (FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                                   reinterpret_cast<IUnknown**>(dw.GetAddressOf())))) return;
    gOsdScale = std::max(1.0f, GetDpiForWindow(gHwnd) / 96.0f);
    const float s = gOsdScale;
    if (FAILED(dw->CreateTextFormat(L"Segoe UI", nullptr, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_FONT_STYLE_NORMAL,
                                    DWRITE_FONT_STRETCH_NORMAL, 13.0f * s, L"pt-br", &gOsdTitle)) ||
        FAILED(dw->CreateTextFormat(L"Segoe UI", nullptr, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_NORMAL,
                                    DWRITE_FONT_STRETCH_NORMAL, 12.0f * s, L"pt-br", &gOsdText)) ||
        FAILED(dw->CreateTextFormat(L"Segoe UI", nullptr, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_FONT_STYLE_NORMAL,
                                    DWRITE_FONT_STRETCH_NORMAL, 12.0f * s, L"pt-br", &gOsdTextR))) return;
    for (auto* f : {gOsdTitle.Get(), gOsdText.Get(), gOsdTextR.Get()})
        f->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    gOsdTextR->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_TRAILING);
    if (FAILED(gD2dCtx->CreateSolidColorBrush(D2D1::ColorF(1, 1, 1), &gOsdBrush))) return;
    gOsdOk = true;
    if (gW) OsdBindTarget();                  // o back buffer ja existe
}

// O alvo aponta para o back buffer: solta antes de redimensionar e refaz depois
static void OsdReleaseTarget()
{
    if (gD2dCtx) gD2dCtx->SetTarget(nullptr);
    gD2dTarget.Reset();
}
static void OsdBindTarget()
{
    if (!gOsdOk) return;
    ComPtr<IDXGISurface> surf;
    if (FAILED(gSwap->GetBuffer(0, IID_PPV_ARGS(&surf)))) { gOsdOk = false; return; }
    D2D1_BITMAP_PROPERTIES1 bp = D2D1::BitmapProperties1(
        D2D1_BITMAP_OPTIONS_TARGET | D2D1_BITMAP_OPTIONS_CANNOT_DRAW,
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE));
    if (FAILED(gD2dCtx->CreateBitmapFromDxgiSurface(surf.Get(), &bp, &gD2dTarget))) { gOsdOk = false; return; }
    gD2dCtx->SetTarget(gD2dTarget.Get());
}

static void OsdDraw(bool generated)
{
    gOsdBits = (gOsdBits << 1) | (generated ? 1u : 0u);
    if (!gOsdOk || !gD2dTarget || !gState.osd) return;
    const float s = gOsdScale;
    const float x = 20 * s, y = 20 * s, w = 248 * s, h = 60 * s;
    auto col = [&](uint32_t rgb, float a) {
        gOsdBrush->SetColor(D2D1::ColorF(((rgb >> 16) & 255) / 255.0f, ((rgb >> 8) & 255) / 255.0f,
                                         (rgb & 255) / 255.0f, a));
        return gOsdBrush.Get();
    };
    const int base = (int)std::lround(gState.fpsBase.load()), out = (int)std::lround(gState.fpsOut.load());
    const bool active = (gOsdBits & 0xFFFF) != 0;      // gerou algum quadro recentemente

    gD2dCtx->BeginDraw();
    gD2dCtx->SetTransform(D2D1::Matrix3x2F::Identity());
    D2D1_ROUNDED_RECT card = D2D1::RoundedRect(D2D1::RectF(x, y, x + w, y + h), 14 * s, 14 * s);
    gD2dCtx->FillRoundedRectangle(card, col(0x0B0A10, 0.84f));
    gD2dCtx->DrawRoundedRectangle(card, col(0x8B5CF6, active ? 0.65f : 0.25f), 1.0f * s);

    // Linha 1: ponto de status, nome e FPS (jogo -> tela)
    const float cy = y + 20 * s;
    gD2dCtx->FillEllipse(D2D1::Ellipse(D2D1::Point2F(x + 18 * s, cy), 8 * s, 8 * s), col(0x8B5CF6, active ? 0.25f : 0.0f));
    gD2dCtx->FillEllipse(D2D1::Ellipse(D2D1::Point2F(x + 18 * s, cy), 4 * s, 4 * s), col(active ? 0xA78BFA : 0x6E6A80, 1.0f));
    gD2dCtx->DrawTextW(L"FrameGen", 8, gOsdTitle.Get(), D2D1::RectF(x + 32 * s, cy - 10 * s, x + 130 * s, cy + 10 * s),
                       col(0xF5F3FF, 1.0f));
    wchar_t fps[48];
    if (base > 0 && out > 0) swprintf(fps, 48, L"%d \u2192 %d FPS", base, out);
    else                     swprintf(fps, 48, L"aguardando o jogo");
    gD2dCtx->DrawTextW(fps, (UINT32)wcslen(fps), gOsdTextR.Get(),
                       D2D1::RectF(x + 110 * s, cy - 10 * s, x + w - 14 * s, cy + 10 * s), col(0xC4B5FD, 1.0f));

    // Linha 2: ultimos quadros exibidos (roxo = gerado, branco = real) e o gerador
    const float ty = y + 36 * s, th = 12 * s, tw = 4 * s, gap = 2.5f * s;
    for (int i = 0; i < kOsdTicks; i++) {
        const bool g = (gOsdBits >> (kOsdTicks - 1 - i)) & 1u;
        const float tx = x + 14 * s + i * (tw + gap);
        gD2dCtx->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(tx, ty, tx + tw, ty + th), 1.5f * s, 1.5f * s),
                                      g ? col(0x8B5CF6, 1.0f) : col(0xF5F3FF, 0.85f));
    }
    const int gen = gState.generator.load();
    const wchar_t* gname = gen == GEN_FAST ? L"Desempenho" : gen == GEN_BALANCED ? L"Equilibrado" : L"Qualidade";
    gD2dCtx->DrawTextW(gname, (UINT32)wcslen(gname), gOsdText.Get(),
                       D2D1::RectF(x + w - 92 * s, ty - 4 * s, x + w - 14 * s, ty + th + 4 * s), col(0x8E8A9E, 1.0f));
    if (gD2dCtx->EndDraw() == D2DERR_RECREATE_TARGET) { OsdReleaseTarget(); OsdBindTarget(); }
}

// Constroi a piramide de luminancia do quadro atual
static void BuildPyramid(int idx)
{
    Params p = {};
    p.srcSize[0] = gW; p.srcSize[1] = gH;
    p.dstSize[0] = gLuma[idx][0].w; p.dstSize[1] = gLuma[idx][0].h;
    Dispatch(gCsLuma.Get(), p, {{0, gCap[idx].srv.Get()}}, 0, gLuma[idx][0].uav.Get());
    for (int l = 1; l < kLevels; l++) {
        p.srcSize[0] = gLuma[idx][l - 1].w; p.srcSize[1] = gLuma[idx][l - 1].h;
        p.dstSize[0] = gLuma[idx][l].w;     p.dstSize[1] = gLuma[idx][l].h;
        Dispatch(gCsDown.Get(), p, {{1, gLuma[idx][l - 1].srv.Get()}}, 0, gLuma[idx][l].uav.Get());
    }
}

// Estima o movimento anterior -> atual
static void EstimateMotion(int prev, int cur)
{
    for (int l = kLevels - 1; l >= 0; l--) {
        Params p = {};
        p.srcSize[0] = gLuma[cur][l].w; p.srcSize[1] = gLuma[cur][l].h;
        p.dstSize[0] = gFlow[l].w;      p.dstSize[1] = gFlow[l].h;
        p.radius = (l == kLevels - 1) ? kRadiusCoarse : kRadiusFine;
        p.lambda = kLambda;
        p.hasCoarse = (l < kLevels - 1) ? 1 : 0;
        ID3D11ShaderResourceView* coarse = nullptr;
        if (p.hasCoarse) {
            p.coarseSize[0] = gFlow[l + 1].w; p.coarseSize[1] = gFlow[l + 1].h;
            coarse = gFlow[l + 1].srv.Get();
        }
        Dispatch(gCsMotion.Get(), p,
                 {{2, gLuma[prev][l].srv.Get()}, {3, gLuma[cur][l].srv.Get()}, {4, coarse}},
                 1, gFlow[l].uav.Get());
    }
    Params p = {};
    p.dstSize[0] = gFlowMed.w; p.dstSize[1] = gFlowMed.h;
    Dispatch(gCsMedian.Get(), p, {{5, gFlow[0].srv.Get()}}, 1, gFlowMed.uav.Get());
}

// Desenha um quadro na tela: interpolado (mode 0), debug (1) ou real (2)
static void DrawFrame(int prev, int cur, float t, uint32_t mode)
{
    Params p = {};
    p.t = t; p.mode = gDebugFlow ? 1u : mode;
    p.quality = (uint32_t)gGenerator.load();
    p.flowUVScale[0] = 1.0f / (16.0f * gFlowMed.w);
    p.flowUVScale[1] = 1.0f / (16.0f * gFlowMed.h);
    p.invOut[0] = 1.0f / gW; p.invOut[1] = 1.0f / gH;
    p.flowScale = 2.0f;                       // nivel 0 tem metade da resolucao

    // Equilibrado/Qualidade: escolhe os vetores em meia resolucao antes de desenhar
    if (p.mode == 0 && p.quality != GEN_FAST) {
        Params ps = p;
        ps.srcSize[0] = ps.dstSize[0] = gSel.w;
        ps.srcSize[1] = ps.dstSize[1] = gSel.h;
        Dispatch(gCsSelect.Get(), ps,
                 {{2, gLuma[prev][0].srv.Get()}, {3, gLuma[cur][0].srv.Get()}, {5, gFlowMed.srv.Get()}},
                 1, gSel.uav.Get());
    }
    SetParams(p);

    D3D11_VIEWPORT vp = {0, 0, (float)gW, (float)gH, 0, 1};
    gCtx->RSSetViewports(1, &vp);
    gCtx->OMSetRenderTargets(1, gRtv.GetAddressOf(), nullptr);
    gCtx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    gCtx->IASetInputLayout(nullptr);
    gCtx->VSSetShader(gVsFull.Get(), nullptr, 0);
    gCtx->PSSetShader(gPsInterp.Get(), nullptr, 0);
    gCtx->PSSetConstantBuffers(0, 1, gCb.GetAddressOf());
    gCtx->PSSetSamplers(0, 1, gSampler.GetAddressOf());
    ID3D11ShaderResourceView* srvs[4] = {gFlowMed.srv.Get(), gCap[prev].srv.Get(), gCap[cur].srv.Get(),
                                         gSel.srv.Get()};
    gCtx->PSSetShaderResources(5, 4, srvs);
    gCtx->Draw(3, 0);
    ID3D11ShaderResourceView* nullSrv[4] = {};
    gCtx->PSSetShaderResources(5, 4, nullSrv);
}

// ---------------------------------------------------------------------------
// Janela overlay (transparente a cliques, fora da captura)
// ---------------------------------------------------------------------------
// Os mesmos ids servem para os atalhos e para os cliques da janela (ui.h)
enum { HK_TOGGLE = CMD_TOGGLE, HK_X2 = CMD_X2, HK_X3 = CMD_X3, HK_X4 = CMD_X4,
       HK_DEBUG = CMD_DEBUG, HK_QUIT = CMD_QUIT, HK_GEN_NEXT = CMD_GEN_NEXT, HK_XAUTO = CMD_XAUTO,
       HK_OSD = CMD_OSD };

static const char* GeneratorName(int g)
{
    return g == GEN_FAST ? "Desempenho" : g == GEN_BALANCED ? "Equilibrado" : "Qualidade";
}
// FPS em que o usuario travou o jogo: usado para espacar os quadros com o
// intervalo exato quando o jogo de fato roda nele
static void SetBaseFps(int fps)
{
    gState.baseFps = fps;
    printf("FPS do jogo: %d (monitor %u Hz)\n", fps, gSysInfo.refreshHz);
}
static void SetMultiplier(int m)
{
    gMultiplier = m;
    if (m == 0) printf("Multiplicador: Auto (um quadro por refresh do monitor)\n");
    else        printf("Multiplicador: %dx\n", m);
}

static void SetGenerator(int g)
{
    gGenerator = std::clamp(g, (int)GEN_FAST, (int)GEN_QUALITY);
    printf("Gerador: %s\n", GeneratorName(gGenerator));
}

static void SetEnabled(bool on)
{
    gEnabled = on;
    gResetHistory = true;
    ShowWindow(gHwnd, on ? SW_SHOWNOACTIVATE : SW_HIDE);
    if (on) SetWindowPos(gHwnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    gState.fpsBase = 0; gState.fpsOut = 0;
    printf("FrameGen %s (%dx)\n", on ? "LIGADO" : "desligado", gMultiplier.load());
    UiRefresh();
}

static LRESULT CALLBACK WndProc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    switch (m) {
    case WM_NCHITTEST: return HTTRANSPARENT;
    case WM_HOTKEY:
        switch ((int)w) {
        case HK_TOGGLE: SetEnabled(!gEnabled); break;
        case HK_XAUTO: SetMultiplier(0); break;
        case HK_X2: SetMultiplier(2); break;
        case HK_X3: SetMultiplier(3); break;
        case HK_X4: SetMultiplier(4); break;
        case HK_DEBUG: gDebugFlow = !gDebugFlow; printf("Visualizar fluxo: %s\n", gDebugFlow ? "sim" : "nao"); break;
        case HK_QUIT: gRunning = false; break;
        case CMD_GEN_FAST:     SetGenerator(GEN_FAST); break;
        case CMD_GEN_BALANCED: SetGenerator(GEN_BALANCED); break;
        case CMD_GEN_QUALITY:  SetGenerator(GEN_QUALITY); break;
        case HK_GEN_NEXT:      SetGenerator((gGenerator + 1) % 3); break;
        case CMD_FPS30:        SetBaseFps(30); break;
        case CMD_FPS60:        SetBaseFps(60); break;
        case CMD_FPS120:       SetBaseFps(120); break;
        case CMD_FPS_CUSTOM:   SetBaseFps(gState.baseFps); break;   // a janela ja gravou o valor
        case HK_OSD: gState.osd = !gState.osd; printf("Indicador no jogo: %s\n", gState.osd ? "sim" : "nao"); break;
        }
        UiRefresh();
        return 0;
    case WM_DESTROY: gRunning = false; PostQuitMessage(0); return 0;
    }
    return DefWindowProcW(h, m, w, l);
}

static void CreateOverlay(const RECT& r)
{
    WNDCLASSW wc = {};
    wc.lpfnWndProc = WndProc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"FrameGenOverlay";
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    RegisterClassW(&wc);

    DWORD ex = WS_EX_TOPMOST | WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE |
               WS_EX_TOOLWINDOW | WS_EX_NOREDIRECTIONBITMAP;
    gHwnd = CreateWindowExW(ex, wc.lpszClassName, L"FrameGen", WS_POPUP,
                            r.left, r.top, r.right - r.left, r.bottom - r.top,
                            nullptr, nullptr, wc.hInstance, nullptr);
    if (!gHwnd) Fail("CreateWindowEx", HRESULT_FROM_WIN32(GetLastError()));
    SetLayeredWindowAttributes(gHwnd, 0, 255, LWA_ALPHA);
    // Exclui o overlay da captura, senao capturariamos nossos proprios quadros
    if (!SetWindowDisplayAffinity(gHwnd, WDA_EXCLUDEFROMCAPTURE))
        Fail("SetWindowDisplayAffinity (precisa do Windows 10 2004 ou mais novo)",
             HRESULT_FROM_WIN32(GetLastError()));

    const UINT mod = MOD_CONTROL | MOD_ALT | MOD_NOREPEAT;
    RegisterHotKey(gHwnd, HK_TOGGLE, mod, 'F');
    RegisterHotKey(gHwnd, HK_XAUTO, mod, '1');
    RegisterHotKey(gHwnd, HK_X2, mod, '2');
    RegisterHotKey(gHwnd, HK_X3, mod, '3');
    RegisterHotKey(gHwnd, HK_X4, mod, '4');
    RegisterHotKey(gHwnd, HK_DEBUG, mod, 'V');
    RegisterHotKey(gHwnd, HK_QUIT, mod, 'Q');
    RegisterHotKey(gHwnd, HK_GEN_NEXT, mod, 'G');
    RegisterHotKey(gHwnd, HK_OSD, mod, 'I');
}

// ---------------------------------------------------------------------------
// Deteccao da placa de video e do monitor (mostrado na janela de controle)
// ---------------------------------------------------------------------------
static const wchar_t* VendorName(UINT id)
{
    switch (id) {
    case 0x1002: case 0x1022: return L"AMD";
    case 0x10DE: return L"NVIDIA";
    case 0x8086: return L"Intel";
    case 0x1414: return L"Microsoft";
    case 0x5143: return L"Qualcomm";
    }
    return L"GPU";
}

static void FormatMemory(wchar_t* out, size_t n, const DXGI_ADAPTER_DESC1& ad)
{
    const double gb = 1024.0 * 1024.0 * 1024.0;
    if (ad.DedicatedVideoMemory >= 512ull * 1024 * 1024)
        swprintf(out, n, L"%.0f GB dedicada", ad.DedicatedVideoMemory / gb);
    else
        swprintf(out, n, L"%.1f GB compartilhada", ad.SharedSystemMemory / gb);
}

static void DetectSystem(IDXGIFactory2* factory, IDXGIAdapter1* adapter, D3D_FEATURE_LEVEL fl)
{
    SystemInfo& si = gSysInfo;
    DXGI_ADAPTER_DESC1 ad; adapter->GetDesc1(&ad);
    wcsncpy_s(si.gpu, ad.Description, _TRUNCATE);
    wcsncpy_s(si.vendor, VendorName(ad.VendorId), _TRUNCATE);
    FormatMemory(si.memory, 64, ad);

    // Versao do driver (UMD), ex.: 32.0.21025.1000
    LARGE_INTEGER umd = {};
    if (SUCCEEDED(adapter->CheckInterfaceSupport(__uuidof(IDXGIDevice), &umd)))
        swprintf(si.driver, 64, L"%u.%u.%u.%u", HIWORD(umd.HighPart), LOWORD(umd.HighPart),
                 HIWORD(umd.LowPart), LOWORD(umd.LowPart));
    else
        wcsncpy_s(si.driver, L"desconhecido", _TRUNCATE);

    const wchar_t* fls = L"11_0";
    switch (fl) {
    case D3D_FEATURE_LEVEL_12_1: fls = L"12_1"; break;
    case D3D_FEATURE_LEVEL_12_0: fls = L"12_0"; break;
    case D3D_FEATURE_LEVEL_11_1: fls = L"11_1"; break;
    default: break;
    }
    swprintf(si.api, 64, L"Direct3D 11 \u00B7 FL %ls", fls);

    // Resolucao e taxa de atualizacao do monitor principal
    DXGI_OUTPUT_DESC od; gOutput->GetDesc(&od);
    MONITORINFOEXW mi = {}; mi.cbSize = sizeof(mi);
    GetMonitorInfoW(od.Monitor, &mi);
    DEVMODEW dm = {}; dm.dmSize = sizeof(dm);
    si.refreshHz = EnumDisplaySettingsW(mi.szDevice, ENUM_CURRENT_SETTINGS, &dm) ? dm.dmDisplayFrequency : 0;
    if (si.refreshHz <= 1) si.refreshHz = 60;   // 0/1 = "padrao do hardware"
    swprintf(si.display, 64, L"%ld\u00D7%ld \u00B7 %u Hz",
             (long)(od.DesktopCoordinates.right - od.DesktopCoordinates.left),
             (long)(od.DesktopCoordinates.bottom - od.DesktopCoordinates.top), si.refreshHz);

    // Notebook hibrido: outra GPU com mais memoria que nao esta ligada ao monitor.
    // A captura precisa rodar na GPU do monitor, entao so avisamos.
    ComPtr<IDXGIAdapter1> other;
    UINT64 best = ad.DedicatedVideoMemory;
    for (UINT a = 0; factory->EnumAdapters1(a, &other) != DXGI_ERROR_NOT_FOUND; a++, other.Reset()) {
        DXGI_ADAPTER_DESC1 od1; other->GetDesc1(&od1);
        if (od1.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) continue;
        if (od1.AdapterLuid.LowPart == ad.AdapterLuid.LowPart && od1.AdapterLuid.HighPart == ad.AdapterLuid.HighPart) continue;
        if (od1.DedicatedVideoMemory > best) {
            best = od1.DedicatedVideoMemory;
            wcsncpy_s(si.otherGpu, od1.Description, _TRUNCATE);
        }
    }

    wprintf(L"GPU: %ls (%ls) | Driver %ls | %ls | %ls | %ls\n",
            si.gpu, si.vendor, si.driver, si.memory, si.api, si.display);
    if (si.otherGpu[0])
        wprintf(L"Aviso: o monitor esta ligado em \"%ls\", mas existe \"%ls\". "
                L"O FrameGen roda na GPU do monitor.\n", si.gpu, si.otherGpu);
}

// ---------------------------------------------------------------------------
// Inicializacao D3D / captura / composicao
// ---------------------------------------------------------------------------
static void InitD3D()
{
    ComPtr<IDXGIFactory2> factory;
    CHECK(CreateDXGIFactory1(IID_PPV_ARGS(&factory)), "CreateDXGIFactory1");

    // Procura o adaptador que tem o monitor principal conectado
    ComPtr<IDXGIAdapter1> adapter;
    ComPtr<IDXGIOutput>   output;
    for (UINT a = 0; factory->EnumAdapters1(a, &adapter) != DXGI_ERROR_NOT_FOUND; a++) {
        for (UINT o = 0; adapter->EnumOutputs(o, &output) != DXGI_ERROR_NOT_FOUND; o++) {
            DXGI_OUTPUT_DESC od; output->GetDesc(&od);
            MONITORINFO mi = {sizeof(mi)}; GetMonitorInfoW(od.Monitor, &mi);
            if (mi.dwFlags & MONITORINFOF_PRIMARY) goto found;
            output.Reset();
        }
        adapter.Reset();
    }
    Fail("Monitor principal nao encontrado", E_FAIL);
found:
    CHECK(output.As(&gOutput), "IDXGIOutput1");

    // Pede o feature level mais alto que a placa suportar (os shaders usam SM 5.0,
    // mas um FL maior libera otimizacoes do driver). O runtime antigo sem 11_1
    // devolve E_INVALIDARG; nesse caso tenta sem ele.
    const D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_12_1, D3D_FEATURE_LEVEL_12_0,
                                        D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0};
    const UINT devFlags = D3D11_CREATE_DEVICE_BGRA_SUPPORT;
    D3D_FEATURE_LEVEL got = D3D_FEATURE_LEVEL_11_0;
    HRESULT hr = D3D11CreateDevice(adapter.Get(), D3D_DRIVER_TYPE_UNKNOWN, nullptr, devFlags,
                                   levels, 4, D3D11_SDK_VERSION, &gDev, &got, &gCtx);
    if (hr == E_INVALIDARG)
        hr = D3D11CreateDevice(adapter.Get(), D3D_DRIVER_TYPE_UNKNOWN, nullptr, devFlags,
                               levels + 3, 1, D3D11_SDK_VERSION, &gDev, &got, &gCtx);
    CHECK(hr, "D3D11CreateDevice (a placa precisa suportar DirectX 11)");

    ComPtr<IDXGIDevice1> dxgiDev;
    CHECK(gDev.As(&dxgiDev), "IDXGIDevice1");
    dxgiDev->SetMaximumFrameLatency(1);       // menos latencia
    dxgiDev->SetGPUThreadPriority(7);         // nosso trabalho de GPU passa na frente (melhor ritmo)

    DetectSystem(factory.Get(), adapter.Get(), got);

    DXGI_OUTPUT_DESC od; gOutput->GetDesc(&od);
    CreateOverlay(od.DesktopCoordinates);
    UINT w = od.DesktopCoordinates.right - od.DesktopCoordinates.left;
    UINT h = od.DesktopCoordinates.bottom - od.DesktopCoordinates.top;

    // Swapchain de composicao (permite janela transparente a cliques)
    DXGI_SWAP_CHAIN_DESC1 sd = {};
    sd.Width = w; sd.Height = h; sd.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    sd.SampleDesc.Count = 1; sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.BufferCount = 2; sd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;   // modelo flip moderno
    sd.AlphaMode = DXGI_ALPHA_MODE_IGNORE; sd.Scaling = DXGI_SCALING_STRETCH;
    CHECK(factory->CreateSwapChainForComposition(gDev.Get(), &sd, nullptr, &gSwap),
          "CreateSwapChainForComposition");

    CHECK(DCompositionCreateDevice(dxgiDev.Get(), IID_PPV_ARGS(&gDcomp)), "DCompositionCreateDevice");
    CHECK(gDcomp->CreateTargetForHwnd(gHwnd, TRUE, &gDcompTarget), "CreateTargetForHwnd");
    CHECK(gDcomp->CreateVisual(&gDcompVisual), "CreateVisual");
    CHECK(gDcompVisual->SetContent(gSwap.Get()), "SetContent");
    CHECK(gDcompTarget->SetRoot(gDcompVisual.Get()), "SetRoot");
    CHECK(gDcomp->Commit(), "Commit");

    CreateShaders();
}

static bool StartDuplication()
{
    gDupl.Reset();
    HRESULT hr = gOutput->DuplicateOutput(gDev.Get(), &gDupl);
    if (FAILED(hr)) {
        fprintf(stderr, "DuplicateOutput falhou (0x%08lX), tentando de novo...\n", (unsigned long)hr);
        return false;
    }
    return true;
}

// ---------------------------------------------------------------------------
// Loop principal
// ---------------------------------------------------------------------------
int main(int argc, char** argv)
{
    // O app abre sem console; use "FrameGen.exe --console" para ver o log
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--console") == 0 && AllocConsole()) {
            FILE* f;
            freopen_s(&f, "CONOUT$", "w", stdout);
            freopen_s(&f, "CONOUT$", "w", stderr);
        }
    }

    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    LARGE_INTEGER f; QueryPerformanceFrequency(&f); gQpcFreq = double(f.QuadPart);
    gTimer = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
    if (!gTimer) gTimer = CreateWaitableTimerW(nullptr, FALSE, nullptr);
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_HIGHEST);
    // MMCSS "Games": o agendador do Windows trata o loop de quadros como tarefa de jogo
    DWORD mmcssIdx = 0;
    HANDLE mmcss = AvSetMmThreadCharacteristicsW(L"Games", &mmcssIdx);
    if (mmcss) AvSetMmThreadPriority(mmcss, AVRT_PRIORITY_HIGH);

    printf("=== FrameGen ===\n"
           "Ctrl+Alt+F liga/desliga | Ctrl+Alt+1 Auto, 2/3/4 multiplicador | "
           "Ctrl+Alt+V ver fluxo | Ctrl+Alt+G gerador | Ctrl+Alt+I indicador | Ctrl+Alt+Q sair\n"
           "Use o jogo em TELA CHEIA SEM BORDAS no monitor principal.\n\n");

    InitD3D();
    GpuTimerInit();
    OsdInit();
    UiStart(gHwnd);
    while (gRunning && !StartDuplication()) Sleep(500);

    // Ritmo sincronizado com o monitor:
    //  - a cada vblank pegamos o quadro novo do jogo (se houver) sem esperar;
    //  - decidimos se este vblank recebe um quadro (cadencia = FPS base x multiplicador,
    //    limitada a taxa do monitor) e
    //  - geramos o quadro na posicao de tempo EXATA em que ele vai aparecer na tela
    //    (proximo vblank), atrasada de "lag" para ficar entre os dois quadros reais.
    //  Assim cada quadro mostra o movimento certo para o instante em que e exibido,
    //  e nenhum quadro e descartado por cair no mesmo refresh que outro.
    double tPrev = 0, tCur = 0;           // instantes (s) dos dois ultimos quadros reais
    double dtSmooth = 1.0 / 60.0;         // intervalo medio entre quadros reais
    double lag = -1;                      // atraso de exibicao (ajusta sozinho)
    double phase = 1.0;                   // acumulador da cadencia de saida
    bool   haveMotion = false;            // ja temos dois quadros e o fluxo entre eles
    bool   shownFinal = false;            // ja mostramos o quadro real (t = 1)
    bool   haveFrame = false;
    bool   freshReal = false;             // chegou quadro novo do jogo desde o ultimo exibido
    double statT0 = NowSec(); int statReal = 0, statOut = 0;

    while (gRunning) {
        MSG msg;
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&msg); DispatchMessageW(&msg);
        }
        if (!gEnabled) { Sleep(10); haveMotion = false; haveFrame = false; tCur = 0; continue; }

        // 1) Espera o proximo refresh do monitor
        const double refresh = 1.0 / std::max(30u, gSysInfo.refreshHz);
        const double before = NowSec();
        if (FAILED(gOutput->WaitForVBlank())) WaitUntil(before + refresh);
        const double vblank = NowSec();
        GpuCollect();

        // 2) Pega o quadro novo do jogo, se houver (sem esperar)
        DXGI_OUTDUPL_FRAME_INFO fi;
        ComPtr<IDXGIResource> res;
        HRESULT hr = gDupl->AcquireNextFrame(0, &fi, &res);
        if (hr == DXGI_ERROR_ACCESS_LOST) {    // troca de resolucao, UAC, etc.
            while (gRunning && !StartDuplication()) Sleep(200);
            gResetHistory = true; haveMotion = false; haveFrame = false; tCur = 0;
            continue;
        }
        if (FAILED(hr) && hr != DXGI_ERROR_WAIT_TIMEOUT) Fail("AcquireNextFrame", hr);

        if (hr == S_OK) {
            // So o mouse mexeu, ou nada mudou na imagem: ignora
            if (fi.LastPresentTime.QuadPart == 0 || fi.TotalMetadataBufferSize == 0) {
                gDupl->ReleaseFrame();
            } else {
                ComPtr<ID3D11Texture2D> frame;
                res.As(&frame);
                D3D11_TEXTURE2D_DESC fd; frame->GetDesc(&fd);
                if (fd.Width != gW || fd.Height != gH) CreateSizedResources(fd.Width, fd.Height, fd.Format);

                GpuBegin();
                gCur ^= 1;
                gCtx->CopyResource(gCap[gCur].tex.Get(), frame.Get());
                gDupl->ReleaseFrame();
                frame.Reset();
                BuildPyramid(gCur);
                statReal++;

                const double tReal = double(fi.LastPresentTime.QuadPart) / gQpcFreq;
                const double d = tReal - tCur;
                if (gResetHistory || !haveFrame || d <= 0 || d > 0.25) {
                    // Primeiro quadro, ou o jogo parou por um tempo: recomeca sem interpolar
                    gResetHistory = false;
                    haveMotion = false;
                    tPrev = tCur = tReal;
                } else {
                    tPrev = tCur; tCur = tReal;
                    dtSmooth = dtSmooth * 0.9 + std::clamp(d, 1.0 / 360.0, 0.1) * 0.1;
                    EstimateMotion(gCur ^ 1, gCur);
                    haveMotion = true;

                    // Ajusta o atraso para que, quando um quadro real chega, a exibicao
                    // esteja logo no comeco do intervalo [tPrev, tCur]
                    if (lag < 0) lag = dtSmooth + 1.5 * refresh;
                    const double showAt = vblank + refresh - lag;
                    const double err = (showAt - tPrev) - 0.4 * refresh;   // margem que melhor absorve a variacao da captura
                    lag = std::clamp(lag + 0.15 * err, refresh, 0.2);
                }
                GpuEnd();
                freshReal = true;
                haveFrame = true;
                shownFinal = false;
            }
        }
        if (!haveFrame) continue;

        // 3) Cadencia de saida. Auto (padrao): um quadro por refresh, o mais fluido.
        //    Fixo: FPS base x multiplicador, no maximo um por refresh; abaixo da taxa
        //    do monitor alguns refreshes repetem o quadro anterior.
        //    Se o jogo esta travado no FPS que o usuario informou (dentro de 25%), usa o
        //    valor exato, que e mais estavel que a media medida.
        double dt = dtSmooth;
        const int baseFps = gState.baseFps;
        if (baseFps > 0 && std::fabs(dt - 1.0 / baseFps) < 0.25 / baseFps) dt = 1.0 / baseFps;
        const int mult = gMultiplier;
        const double target = mult == 0 ? 1.0 / refresh : std::min(double(mult) / dt, 1.0 / refresh);
        phase += target * refresh;
        if (phase < 1.0) continue;               // este refresh fica com o quadro anterior
        phase = std::min(phase - 1.0, 1.0);

        // 4) Gera o quadro para o instante em que ele vai aparecer (proximo refresh)
        float t = 1.0f;
        if (haveMotion && tCur > tPrev) {
            const double showAt = vblank + refresh - (lag < 0 ? dt + 1.5 * refresh : lag);
            t = float(std::clamp((showAt - tPrev) / (tCur - tPrev), 0.0, 1.0));
        }
        if (t >= 0.999f && shownFinal) continue;  // jogo parado: nao ha nada novo a mostrar
        GpuBegin();
        if (t >= 0.999f) {
            DrawFrame(gCur, gCur, 1.0f, 2);
            shownFinal = true;
        } else {
            DrawFrame(gCur ^ 1, gCur, t, 0);
        }
        OsdDraw(!freshReal);                     // traco branco quando o refresh traz quadro novo do jogo
        freshReal = false;
        GpuEnd();
        gSwap->Present(0, 0); statOut++;

        // Garante que o overlay continua por cima e mostra estatisticas
        double now = NowSec();
        if (now - statT0 >= 1.0) {
            float fb = float(statReal / (now - statT0)), fo = float(statOut / (now - statT0));
            gState.fpsBase = fb; gState.fpsOut = fo;
            const float gpuMs = statOut ? float(gGpuSumMs / statOut) : 0.0f;
            const float load  = float(gGpuSumMs / 1000.0 / (now - statT0));
            gState.gpuMs = gpuMs; gState.gpuLoad = load;
            gGpuSumMs = 0;
            printf("\rBase: %5.1f FPS  ->  Saida: %5.1f FPS  (multiplicador %d, atraso %.1f ms, GPU %.2f ms/quadro = %.0f%%)   ",
                   fb, fo, gMultiplier.load(), lag * 1000.0, gpuMs, load * 100.0f);
            fflush(stdout);
            statReal = statOut = 0; statT0 = now;
            SetWindowPos(gHwnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        }
    }
    return 0;
}
