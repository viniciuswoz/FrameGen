// =============================================================================
//  FrameGen - janela de controle
//  Visual minimalista (preto + roxo), desenhado com Direct2D/DirectWrite.
//  Sem dependencias externas: so APIs do Windows.
// =============================================================================
#include "ui.h"
#include <windowsx.h>
#include <d2d1.h>
#include <dwrite.h>
#include <dwmapi.h>
#include <objbase.h>
#include <wincodec.h>
#include <wrl/client.h>
#include <cmath>
#include <cstdio>
#include <cwchar>
#include <algorithm>

using Microsoft::WRL::ComPtr;

#ifndef DWMWA_USE_IMMERSIVE_DARK_MODE
#define DWMWA_USE_IMMERSIVE_DARK_MODE 20
#endif
#ifndef DWMWA_WINDOW_CORNER_PREFERENCE
#define DWMWA_WINDOW_CORNER_PREFERENCE 33
#endif
#ifndef DWMWA_BORDER_COLOR
#define DWMWA_BORDER_COLOR 34
#endif

// ---------------------------------------------------------------------------
// Paleta e medidas (em DIPs: 1 DIP = 1 px a 100% de escala)
// ---------------------------------------------------------------------------
static D2D1_COLOR_F Hex(uint32_t rgb, float a = 1.0f)
{
    return D2D1::ColorF(((rgb >> 16) & 0xFF) / 255.0f, ((rgb >> 8) & 0xFF) / 255.0f,
                        (rgb & 0xFF) / 255.0f, a);
}
static D2D1_COLOR_F Mix(D2D1_COLOR_F a, D2D1_COLOR_F b, float t)
{
    return D2D1::ColorF(a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t,
                        a.b + (b.b - a.b) * t, a.a + (b.a - a.a) * t);
}

static const uint32_t kBg         = 0x0B0A10;
static const uint32_t kCard       = 0x16141F;
static const uint32_t kCardHover  = 0x1D1A29;
static const uint32_t kTrackOff   = 0x2C2938;
static const uint32_t kText       = 0xF5F3FF;
static const uint32_t kTextDim    = 0x8E8A9E;
static const uint32_t kAccent     = 0x8B5CF6;
static const uint32_t kAccentHi   = 0xA78BFA;
static const uint32_t kAccentDeep = 0x6D28D9;

static const float W = 720.0f;              // largura da janela (duas colunas)
static float       H = 480.0f;              // altura (depende da secao da GPU, ver ComputeLayout)
static const float M = 24.0f;               // margem
static const float kColW = (W - 3 * M) / 2; // largura de cada coluna
static const float kColL = M;               // x da coluna da esquerda (controles)
static const float kColR = 2 * M + kColW;   // x da coluna da direita (informacoes)
static const float kBodyY = 124.0f;         // onde comecam as colunas, abaixo do cabecalho
static const float kLabelH = 22.0f;         // titulo de secao acima de cada bloco

// Elementos clicaveis
enum Hit { H_NONE, H_CLOSE, H_MIN, H_MAIN, H_SEGA, H_SEG2, H_SEG3, H_SEG4, H_DEBUG, H_GEN0, H_GEN1, H_GEN2,
           H_FPS0, H_FPS1, H_FPS2, H_FPSDN, H_FPSUP, H_OSD, H_COUNT };

static D2D1_RECT_F R(float x, float y, float w, float h) { return D2D1::RectF(x, y, x + w, y + h); }

static const D2D1_POINT_2F kClosePt = {24.0f, 24.0f};
static const D2D1_POINT_2F kMinPt   = {44.0f, 24.0f};
static const float         kDotR    = 6.0f;
static const float         kLogo    = 52.0f;
static const D2D1_RECT_F   kLogoRect  = R(M, 50, kLogo, kLogo);

// Coluna da esquerda (ritmo): liga/desliga, FPS do jogo, multiplicador e o
// resultado na tela, e a opcao avancada embaixo
static const D2D1_RECT_F   kMainCard  = R(kColL, kBodyY + kLabelH, kColW, 64);
static const float         kStepW     = 128.0f;   // seletor − valor + do FPS livre
static const D2D1_RECT_F   kFpsSeg    = R(kColL, kMainCard.bottom + 16 + kLabelH, kColW - kStepW - 8, 40);
static const D2D1_RECT_F   kFpsStep   = R(kColL + kColW - kStepW, kFpsSeg.top, kStepW, 40);
static const D2D1_RECT_F   kFpsDn     = R(kFpsStep.left, kFpsStep.top, 40, 40);
static const D2D1_RECT_F   kFpsUp     = R(kFpsStep.right - 40, kFpsStep.top, 40, 40);
static const D2D1_RECT_F   kSeg       = R(kColL, kFpsSeg.bottom + 16 + kLabelH, kColW, 40);
static const float         kAdvRowH   = 50.0f;    // cada linha do cartao "Avancado"
static const D2D1_RECT_F   kTip       = R(kColL, kSeg.bottom + 10, kColW, 34);

// Coluna da direita: taxa de quadros, gerador, placa de video
static const float         kStatW     = (kColW - 12) / 2;
static const D2D1_RECT_F   kStatBase  = R(kColR, kBodyY + kLabelH, kStatW, 80);
static const D2D1_RECT_F   kStatOut   = R(kColR + kStatW + 12, kBodyY + kLabelH, kStatW, 80);
static const D2D1_RECT_F   kGen       = R(kColR, kStatBase.bottom + 16 + kLabelH, kColW, 40);
static const float         kRowH      = 22.0f;  // linhas de detalhe no cartao da GPU
static D2D1_RECT_F         kGpuCard   = {};
static D2D1_RECT_F         kDebugCard = {};
static int                 gGpuRows   = 4;

// A secao da GPU ganha uma linha extra em notebooks hibridos. As duas colunas
// terminam na mesma altura: o que for mais baixo e esticado.
static void ComputeLayout()
{
    gGpuRows = gSysInfo.otherGpu[0] ? 5 : 4;
    const float gpuTop = kGen.bottom + 16 + kLabelH;
    const float gpuContent = gpuTop + 52 + gGpuRows * kRowH + 10;
    const float debugMin = kTip.bottom + 16 + kLabelH + 2 * kAdvRowH;
    const float bottom = std::max(gpuContent, debugMin);
    kGpuCard   = D2D1::RectF(kColR, gpuTop, kColR + kColW, bottom);
    kDebugCard = D2D1::RectF(kColL, bottom - 2 * kAdvRowH, kColL + kColW, bottom);
    H = bottom + M;
}

static bool In(const D2D1_RECT_F& r, float x, float y)
{
    return x >= r.left && x < r.right && y >= r.top && y < r.bottom;
}

// ---------------------------------------------------------------------------
// Estado da janela
// ---------------------------------------------------------------------------
static HWND gOverlay = nullptr;
static std::atomic<HWND> gUi{nullptr};

static ComPtr<ID2D1Factory>          gD2d;
static ComPtr<IDWriteFactory>        gDw;
static ComPtr<IWICImagingFactory>    gWic;
static ComPtr<ID2D1HwndRenderTarget> gRt;
static ComPtr<ID2D1SolidColorBrush>  gBrush;
static ComPtr<ID2D1Bitmap>           gLogo;

static ComPtr<IDWriteTextFormat> fTitleL, fStatus, fLabel, fSub, fSection, fSectionR, fSeg, fSegSmall, fValue, fUnit, fBody,
                                 fGpu, fPill, fRowValue;
static ComPtr<IDWriteInlineObject> gEllipsis;

static float gDpi = 96.0f;
static int   gHover = H_NONE, gPressed = H_NONE;
static int   gRepeatCount = 0;           // quantas repeticoes ao segurar \u2212/+
static bool  gTracking = false;

// Animacoes (0..1 ou indice continuo)
static float aMain = 0, aDebug = 0, aSeg = 0, aGen = 0, aFps = 0, aGlow = 0, aFpsSel = 1, aOsd = 1;
static float aHover[H_COUNT] = {};
static LARGE_INTEGER gLastTick = {};
static bool  gAnimating = false;
enum { TIMER_STATS = 1, TIMER_ANIM = 2, TIMER_REPEAT = 3 };

static float Scale() { return gDpi / 96.0f; }

// ---------------------------------------------------------------------------
// Recursos
// ---------------------------------------------------------------------------
static ComPtr<IDWriteTextFormat> MakeFormat(const wchar_t* family, float size, DWRITE_FONT_WEIGHT weight,
                                            DWRITE_TEXT_ALIGNMENT align)
{
    ComPtr<IDWriteTextFormat> f;
    gDw->CreateTextFormat(family, nullptr, weight, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
                          size, L"pt-br", &f);
    if (f) {
        f->SetTextAlignment(align);
        f->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        f->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
    }
    return f;
}

static bool HasFont(const wchar_t* name)
{
    ComPtr<IDWriteFontCollection> fc;
    if (FAILED(gDw->GetSystemFontCollection(&fc))) return false;
    UINT32 idx; BOOL exists = FALSE;
    fc->FindFamilyName(name, &idx, &exists);
    return exists != FALSE;
}

static void CreateDeviceIndependent()
{
    D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, gD2d.GetAddressOf());
    DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                        reinterpret_cast<IUnknown**>(gDw.GetAddressOf()));
    CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&gWic));

    // Windows 11 tem a Segoe UI Variable (mais proxima da SF Pro); no 10, Segoe UI
    const bool variable = HasFont(L"Segoe UI Variable Display");
    const wchar_t* display = variable ? L"Segoe UI Variable Display" : L"Segoe UI";
    const wchar_t* text    = variable ? L"Segoe UI Variable Text"    : L"Segoe UI";

    fTitleL  = MakeFormat(display, 24, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_TEXT_ALIGNMENT_LEADING);
    fStatus  = MakeFormat(text,    13, DWRITE_FONT_WEIGHT_NORMAL,    DWRITE_TEXT_ALIGNMENT_LEADING);
    fLabel   = MakeFormat(text,    15, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_TEXT_ALIGNMENT_LEADING);
    fSub     = MakeFormat(text,    12, DWRITE_FONT_WEIGHT_NORMAL,    DWRITE_TEXT_ALIGNMENT_LEADING);
    fSection = MakeFormat(text,    11, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_TEXT_ALIGNMENT_LEADING);
    fSeg     = MakeFormat(text,    14, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_TEXT_ALIGNMENT_CENTER);
    fSegSmall= MakeFormat(text,    13, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_TEXT_ALIGNMENT_CENTER);
    fValue   = MakeFormat(display, 34, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_TEXT_ALIGNMENT_LEADING);
    fUnit    = MakeFormat(text,    12, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_TEXT_ALIGNMENT_LEADING);
    fBody    = MakeFormat(text,    14, DWRITE_FONT_WEIGHT_NORMAL,    DWRITE_TEXT_ALIGNMENT_LEADING);
    fSectionR= MakeFormat(text,    11, DWRITE_FONT_WEIGHT_NORMAL,    DWRITE_TEXT_ALIGNMENT_TRAILING);
    fGpu     = MakeFormat(text,    14, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_TEXT_ALIGNMENT_LEADING);
    fPill    = MakeFormat(text,    10, DWRITE_FONT_WEIGHT_BOLD,      DWRITE_TEXT_ALIGNMENT_CENTER);
    fRowValue= MakeFormat(text,    12, DWRITE_FONT_WEIGHT_NORMAL,    DWRITE_TEXT_ALIGNMENT_TRAILING);

    // Nomes longos (GPU, driver) terminam em "..." em vez de vazar do cartao
    if (fGpu && SUCCEEDED(gDw->CreateEllipsisTrimmingSign(fGpu.Get(), &gEllipsis))) {
        DWRITE_TRIMMING trim = {DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0};
        fGpu->SetTrimming(&trim, gEllipsis.Get());
        fRowValue->SetTrimming(&trim, gEllipsis.Get());
    }
}

// Carrega o icone do .exe no tamanho exato em pixels (reduzido com o filtro Fant)
static void LoadLogo(float sizeDip)
{
    gLogo.Reset();
    if (!gWic || !gRt) return;
    UINT px = (UINT)std::lround(sizeDip * Scale());
    HICON icon = (HICON)LoadImageW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(1), IMAGE_ICON,
                                   256, 256, LR_DEFAULTCOLOR);
    if (!icon) return;
    ComPtr<IWICBitmap> src;
    ComPtr<IWICBitmapScaler> scaler;
    ComPtr<IWICFormatConverter> conv;
    if (SUCCEEDED(gWic->CreateBitmapFromHICON(icon, &src)) &&
        SUCCEEDED(gWic->CreateBitmapScaler(&scaler)) &&
        SUCCEEDED(scaler->Initialize(src.Get(), px, px, WICBitmapInterpolationModeFant)) &&
        SUCCEEDED(gWic->CreateFormatConverter(&conv)) &&
        SUCCEEDED(conv->Initialize(scaler.Get(), GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone,
                                   nullptr, 0, WICBitmapPaletteTypeMedianCut))) {
        D2D1_BITMAP_PROPERTIES bp = D2D1::BitmapProperties(
            D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED), gDpi, gDpi);
        gRt->CreateBitmapFromWicBitmap(conv.Get(), &bp, &gLogo);
    }
    DestroyIcon(icon);
}

static bool EnsureTarget()
{
    if (gRt) return true;
    RECT rc; GetClientRect(gUi, &rc);
    D2D1_RENDER_TARGET_PROPERTIES rp = D2D1::RenderTargetProperties(
        D2D1_RENDER_TARGET_TYPE_DEFAULT,
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE), gDpi, gDpi);
    D2D1_HWND_RENDER_TARGET_PROPERTIES hp = D2D1::HwndRenderTargetProperties(
        gUi, D2D1::SizeU(rc.right - rc.left, rc.bottom - rc.top));
    if (FAILED(gD2d->CreateHwndRenderTarget(rp, hp, &gRt))) return false;
    gRt->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
    gRt->CreateSolidColorBrush(Hex(kText), &gBrush);
    LoadLogo(kLogo);
    return true;
}

// ---------------------------------------------------------------------------
// Primitivas de desenho
// ---------------------------------------------------------------------------
static ID2D1SolidColorBrush* B(D2D1_COLOR_F c) { gBrush->SetColor(c); return gBrush.Get(); }

static void Text(const wchar_t* s, IDWriteTextFormat* f, D2D1_RECT_F r, D2D1_COLOR_F c)
{
    gRt->DrawText(s, (UINT32)wcslen(s), f, r, B(c), D2D1_DRAW_TEXT_OPTIONS_NONE);
}

static float TextWidth(const wchar_t* s, IDWriteTextFormat* f)
{
    ComPtr<IDWriteTextLayout> l;
    if (FAILED(gDw->CreateTextLayout(s, (UINT32)wcslen(s), f, 1000.0f, 100.0f, &l))) return 0;
    DWRITE_TEXT_METRICS m; l->GetMetrics(&m);
    return m.widthIncludingTrailingWhitespace;
}

static void Card(D2D1_RECT_F r, float radius, float hover)
{
    auto rr = D2D1::RoundedRect(r, radius, radius);
    gRt->FillRoundedRectangle(rr, B(Mix(Hex(kCard), Hex(kCardHover), hover)));
    auto edge = D2D1::RoundedRect(D2D1::RectF(r.left + 0.5f, r.top + 0.5f, r.right - 0.5f, r.bottom - 0.5f),
                                  radius, radius);
    gRt->DrawRoundedRectangle(edge, B(Hex(0xFFFFFF, 0.06f + 0.04f * hover)), 1.0f);
}

// Interruptor estilo iOS. k = 0 (desligado) .. 1 (ligado)
static void Switch(float x, float y, float w, float h, float k)
{
    float r = h / 2;
    gRt->FillRoundedRectangle(D2D1::RoundedRect(R(x, y, w, h), r, r),
                              B(Mix(Hex(kTrackOff), Hex(kAccent), k)));
    float kr = r - 2.5f;
    float cx = x + r + (w - 2 * r) * k;
    float cy = y + r;
    gRt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy + 1.0f), kr + 0.5f, kr + 0.5f), B(Hex(0x000000, 0.25f)));
    gRt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), kr, kr), B(Hex(0xFFFFFF)));
}

// Titulo de secao (MAIUSCULAS) acima de um bloco, com dica opcional a direita
static void Section(const wchar_t* title, const wchar_t* hint, float x, float blockTop)
{
    D2D1_RECT_F r = R(x + 4, blockTop - kLabelH, kColW - 8, 16);
    Text(title, fSection.Get(), r, Hex(kTextDim));
    if (hint) Text(hint, fSectionR.Get(), r, Hex(0x5E5A6E));
}

// Posicao no seletor do multiplicador: Auto, 2x, 3x, 4x
static int MultIndex()
{
    const int m = gState.multiplier.load();
    return m <= 0 ? 0 : std::clamp(m - 1, 1, 3);
}

// Botao de preset que corresponde ao FPS atual (-1 = valor livre)
static int FpsPreset()
{
    const int f = gState.baseFps.load();
    return f == 30 ? 0 : f == 60 ? 1 : f == 120 ? 2 : -1;
}
static int gFpsLastPreset = 1;             // onde o indicador fica (apagado) com valor livre
static int FpsIndex()
{
    const int p = FpsPreset();
    if (p >= 0) gFpsLastPreset = p;
    return gFpsLastPreset;
}

static const wchar_t* GeneratorLabel()
{
    switch (gState.generator.load()) {
    case GEN_FAST:     return L"Desempenho";
    case GEN_BALANCED: return L"Equilibrado";
    default:           return L"Qualidade";
    }
}

// Controle segmentado com indicador deslizante (pos = 0..count-1, animado)
static void Segmented(D2D1_RECT_F r, const wchar_t* const* labels, int count, float pos, int firstHit,
                      IDWriteTextFormat* fmt, float selAlpha = 1.0f)
{
    gRt->FillRoundedRectangle(D2D1::RoundedRect(r, 12, 12), B(Hex(kCard)));
    const float pad = 4, sw = (r.right - r.left - 2 * pad) / count;
    D2D1_RECT_F ind = R(r.left + pad + sw * pos, r.top + pad, sw, r.bottom - r.top - 2 * pad);
    D2D1_GRADIENT_STOP stops[2] = {{0.0f, Hex(kAccent)}, {1.0f, Hex(0x7C3AED)}};
    ComPtr<ID2D1GradientStopCollection> sc;
    gRt->CreateGradientStopCollection(stops, 2, &sc);
    ComPtr<ID2D1LinearGradientBrush> lg;
    gRt->CreateLinearGradientBrush(
        D2D1::LinearGradientBrushProperties(D2D1::Point2F(0, ind.top), D2D1::Point2F(0, ind.bottom)),
        sc.Get(), &lg);
    if (lg) { lg->SetOpacity(selAlpha); gRt->FillRoundedRectangle(D2D1::RoundedRect(ind, 9, 9), lg.Get()); }

    for (int i = 0; i < count; i++) {
        D2D1_RECT_F cell = R(r.left + pad + sw * i, r.top, sw, r.bottom - r.top);
        float sel = std::max(0.0f, 1.0f - std::fabs(pos - i)) * selAlpha;
        D2D1_COLOR_F c = Mix(Mix(Hex(kTextDim), Hex(kText), aHover[firstHit + i] * 0.7f), Hex(0xFFFFFF), sel);
        Text(labels[i], fmt, cell, c);
    }
}

// ---------------------------------------------------------------------------
// Desenho da janela
// ---------------------------------------------------------------------------
static void Paint()
{
    if (!EnsureTarget()) return;
    const bool  on   = gState.enabled.load();
    const int   mult = gState.multiplier.load();
    const float fb   = gState.fpsBase.load();
    const float fo   = gState.fpsOut.load();

    gRt->BeginDraw();
    gRt->SetTransform(D2D1::Matrix3x2F::Identity());
    gRt->Clear(Hex(kBg));

    // Brilho roxo atras do icone (mais forte quando ligado)
    {
        D2D1_GRADIENT_STOP stops[2] = {{0.0f, Hex(kAccentDeep, 0.20f + 0.25f * aGlow)},
                                       {1.0f, Hex(kAccentDeep, 0.0f)}};
        ComPtr<ID2D1GradientStopCollection> sc;
        gRt->CreateGradientStopCollection(stops, 2, &sc);
        ComPtr<ID2D1RadialGradientBrush> rg;
        gRt->CreateRadialGradientBrush(
            D2D1::RadialGradientBrushProperties(D2D1::Point2F(M + kLogo / 2, 76), D2D1::Point2F(0, 0), 260, 150),
            sc.Get(), &rg);
        if (rg) gRt->FillRectangle(R(0, 0, W, 240), rg.Get());
    }

    // Botoes da janela (bolinhas no canto, estilo macOS, em tons de roxo)
    {
        const D2D1_POINT_2F pts[2] = {kClosePt, kMinPt};
        const int ids[2] = {H_CLOSE, H_MIN};
        bool groupHover = gHover == H_CLOSE || gHover == H_MIN;
        for (int i = 0; i < 2; i++) {
            float hv = aHover[ids[i]];
            D2D1_COLOR_F c = groupHover ? Mix(Hex(0x3A3548), Hex(kAccentHi), hv * 0.6f + 0.4f) : Hex(0x3A3548);
            gRt->FillEllipse(D2D1::Ellipse(pts[i], kDotR, kDotR), B(c));
            if (groupHover) {
                auto ink = B(Hex(0x1A1026, 0.85f));
                float s = 2.6f;
                if (ids[i] == H_CLOSE) {
                    gRt->DrawLine(D2D1::Point2F(pts[i].x - s, pts[i].y - s), D2D1::Point2F(pts[i].x + s, pts[i].y + s), ink, 1.3f);
                    gRt->DrawLine(D2D1::Point2F(pts[i].x - s, pts[i].y + s), D2D1::Point2F(pts[i].x + s, pts[i].y - s), ink, 1.3f);
                } else {
                    gRt->DrawLine(D2D1::Point2F(pts[i].x - s - 0.5f, pts[i].y), D2D1::Point2F(pts[i].x + s + 0.5f, pts[i].y), ink, 1.3f);
                }
            }
        }
    }

    // Cabecalho: icone + titulo + status, alinhados a esquerda
    if (gLogo) gRt->DrawBitmap(gLogo.Get(), kLogoRect);
    const float hx = kLogoRect.right + 14;
    Text(L"FrameGen", fTitleL.Get(), R(hx, 50, 300, 30), Hex(kText));
    {
        wchar_t s[64];
        wchar_t ml[8];
        if (mult == 0) swprintf(ml, 8, L"Auto"); else swprintf(ml, 8, L"%dx", mult);
        if (on) swprintf(s, 64, L"Ativo \u00B7 %ls \u00B7 %ls", ml, GeneratorLabel());
        else    swprintf(s, 64, L"Desligado");
        gRt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(hx + 4, 91), 3.5f, 3.5f),
                         B(Mix(Hex(0x55506A), Hex(kAccentHi), aGlow)));
        Text(s, fStatus.Get(), R(hx + 14, 81, 360, 20), Hex(kTextDim));
    }
    Text(L"Ctrl+Alt+Q sair", fSectionR.Get(), R(W - M - 200, 81, 200, 20), Hex(0x5E5A6E));

    // ---------------- Coluna da esquerda ----------------
    Section(L"GERA\u00C7\u00C3O", nullptr, kColL, kMainCard.top);
    Card(kMainCard, 16, aHover[H_MAIN]);
    Text(L"Gera\u00E7\u00E3o de quadros", fLabel.Get(), R(kMainCard.left + 18, kMainCard.top + 11, 220, 22), Hex(kText));
    Text(L"Ctrl+Alt+F", fSub.Get(), R(kMainCard.left + 18, kMainCard.top + 33, 220, 18), Hex(kTextDim));
    Switch(kMainCard.right - 18 - 51, kMainCard.top + (64 - 31) / 2, 51, 31, aMain);

    Section(L"MULTIPLICADOR", L"Ctrl+Alt+1/2/3/4", kColL, kSeg.top);
    {
        const wchar_t* labels[4] = {L"Auto", L"2x", L"3x", L"4x"};
        Segmented(kSeg, labels, 4, aSeg, H_SEGA, fSeg.Get());
    }

    {
        static const wchar_t* hints[3] = {L"mais leve \u00B7 Ctrl+Alt+G", L"meio-termo \u00B7 Ctrl+Alt+G",
                                          L"menos distor\u00E7\u00E3o \u00B7 Ctrl+Alt+G"};
        const int g = std::clamp(gState.generator.load(), 0, 2);
        Section(L"GERADOR", hints[g], kColR, kGen.top);
        const wchar_t* labels[3] = {L"Desempenho", L"Equilibrado", L"Qualidade"};
        Segmented(kGen, labels, 3, aGen, H_GEN0, fSegSmall.Get());
    }

    Section(L"AVAN\u00C7ADO", L"Ctrl+Alt+I / V", kColL, kDebugCard.top);
    Card(kDebugCard, 16, std::max(aHover[H_OSD], aHover[H_DEBUG]));
    {
        const float y0 = kDebugCard.top, y1 = y0 + kAdvRowH;
        Text(L"Indicador no jogo", fBody.Get(), R(kDebugCard.left + 18, y0, 240, kAdvRowH), Hex(kText));
        Switch(kDebugCard.right - 18 - 40, y0 + (kAdvRowH - 24) / 2, 40, 24, aOsd);
        gRt->FillRectangle(D2D1::RectF(kDebugCard.left + 18, y1 - 0.5f, kDebugCard.right - 18, y1 + 0.5f),
                           B(Hex(0xFFFFFF, 0.06f)));
        Text(L"Mostrar vetores de movimento", fBody.Get(), R(kDebugCard.left + 18, y1, 240, kAdvRowH), Hex(kText));
        Switch(kDebugCard.right - 18 - 40, y1 + (kAdvRowH - 24) / 2, 40, 24, aDebug);
    }

    // ---------------- Coluna da direita ----------------
    {
        // Custo do FrameGen na placa: ajuda a escolher o gerador
        wchar_t gpu[64] = L"";
        const float ms = gState.gpuMs.load(), load = gState.gpuLoad.load();
        if (on && ms > 0) swprintf(gpu, 64, L"GPU %.1f ms por quadro \u00B7 %.0f%%", ms, load * 100.0f);
        const bool heavy = on && load > 0.5f;  // pesado: destaca em laranja
        Section(L"TAXA DE QUADROS", gpu[0] && !heavy ? gpu : nullptr, kColR, kStatBase.top);
        if (heavy && gpu[0]) {
            D2D1_RECT_F r = R(kColR + 4, kStatBase.top - kLabelH, kColW - 8, 16);
            Text(gpu, fSectionR.Get(), r, Hex(0xF0A35E));
        }
    }
    {
        const D2D1_RECT_F cards[2] = {kStatBase, kStatOut};
        const wchar_t* names[2] = {L"Base", L"Sa\u00EDda"};
        const float vals[2] = {fb, fo};
        for (int i = 0; i < 2; i++) {
            const D2D1_RECT_F& c = cards[i];
            Card(c, 16, 0);
            Text(names[i], fSub.Get(), R(c.left + 16, c.top + 12, 120, 18), Hex(kTextDim));
            const bool has = on && vals[i] > 0.5f;
            wchar_t v[16];
            if (has) swprintf(v, 16, L"%.0f", vals[i]);
            else     swprintf(v, 16, L"0");
            D2D1_COLOR_F vc = !has ? Hex(0x4A4658) : (i == 1 ? Mix(Hex(kText), Hex(kAccentHi), aGlow) : Hex(kText));
            Text(v, fValue.Get(), R(c.left + 14, c.top + 28, 100, 44), vc);
            float tw = TextWidth(v, fValue.Get());
            Text(L"FPS", fUnit.Get(), R(c.left + 14 + tw + 5, c.top + 44, 40, 20), Hex(kTextDim));
        }
    }

    // FPS do jogo (o usuario informa; o multiplicador e ajustado sozinho)
    Section(L"FPS DO JOGO", L"trave no jogo ou no Radeon Chill", kColL, kFpsSeg.top);
    {
        const wchar_t* labels[3] = {L"30", L"60", L"120"};
        Segmented(kFpsSeg, labels, 3, aFps, H_FPS0, fSeg.Get(), aFpsSel);

        // Valor livre: − 72 +  (clique, segure ou use a roda do mouse)
        const int fps = gState.baseFps.load();
        const bool custom = FpsPreset() < 0;
        gRt->FillRoundedRectangle(D2D1::RoundedRect(kFpsStep, 12, 12), B(Hex(kCard)));
        if (custom) gRt->DrawRoundedRectangle(D2D1::RoundedRect(kFpsStep, 12, 12), B(Hex(kAccent, 0.9f)), 1.5f);
        const D2D1_RECT_F btn[2] = {kFpsDn, kFpsUp};
        const int hits[2] = {H_FPSDN, H_FPSUP};
        const wchar_t* glyph[2] = {L"\u2212", L"+"};
        for (int i = 0; i < 2; i++) {
            const bool dis = (i == 0) ? fps <= kMinBaseFps : fps >= kMaxBaseFps;
            D2D1_RECT_F b = D2D1::RectF(btn[i].left + 4, btn[i].top + 4, btn[i].right - 4, btn[i].bottom - 4);
            gRt->FillRoundedRectangle(D2D1::RoundedRect(b, 9, 9), B(Hex(0xFFFFFF, 0.03f + 0.07f * aHover[hits[i]])));
            Text(glyph[i], fSeg.Get(), btn[i], dis ? Hex(0x4A4658) : Mix(Hex(kTextDim), Hex(kText), aHover[hits[i]]));
        }
        wchar_t v[16]; swprintf(v, 16, L"%d", fps);
        Text(v, fSeg.Get(), D2D1::RectF(kFpsDn.right, kFpsStep.top, kFpsUp.left, kFpsStep.bottom),
             custom ? Hex(0xFFFFFF) : Hex(kTextDim));
    }

    // Resultado: quantos FPS chegam na tela com o multiplicador atual
    {
        const unsigned hz = gSysInfo.refreshHz;
        const unsigned base = (unsigned)gState.baseFps.load();
        const unsigned raw = mult == 0 ? hz : base * (unsigned)mult;
        const unsigned outFps = std::min(raw, hz);
        // Abaixo da taxa do monitor, alguns refreshes repetem o quadro: menos fluido
        const bool under = raw + hz / 50 < hz;
        gRt->FillRoundedRectangle(D2D1::RoundedRect(kTip, 10, 10), B(Hex(kAccent, 0.08f)));
        gRt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(kTip.left + 16, (kTip.top + kTip.bottom) / 2), 3.0f, 3.0f),
                         B(under ? Hex(0xF0A35E) : Hex(kAccentHi)));
        wchar_t tip[96];
        swprintf(tip, 96, under ? L"Na tela: %u FPS (menos fluido)" : L"Na tela: %u FPS", outFps);
        Text(tip, fSub.Get(), D2D1::RectF(kTip.left + 28, kTip.top, kTip.right - 12, kTip.bottom),
             under ? Hex(0xF5C89A) : Hex(0xC4B5FD));
        wchar_t calc[64];
        if (mult == 0)      swprintf(calc, 64, L"1 quadro por refresh \u00B7 %u Hz", hz);
        else if (under)     swprintf(calc, 64, L"Auto daria %u FPS", hz);
        else if (raw > hz)  swprintf(calc, 64, L"%u \u00D7 %dx, limitado a %u Hz", base, mult, hz);
        else                swprintf(calc, 64, L"%u \u00D7 %dx \u00B7 monitor %u Hz", base, mult, hz);
        Text(calc, fRowValue.Get(), D2D1::RectF(kTip.left + 28, kTip.top, kTip.right - 14, kTip.bottom), Hex(0x6E6A80));
    }

    // Placa de video detectada
    Section(L"PLACA DE V\u00CDDEO", L"detectada automaticamente", kColR, kGpuCard.top);
    Card(kGpuCard, 16, 0);
    {
        const float l = kGpuCard.left + 16, r = kGpuCard.right - 16, t = kGpuCard.top;
        // Selo do fabricante
        const wchar_t* vendor = gSysInfo.vendor[0] ? gSysInfo.vendor : L"GPU";
        float pw = TextWidth(vendor, fPill.Get()) + 14;
        D2D1_RECT_F pill = R(l, t + 15, pw, 20);
        gRt->FillRoundedRectangle(D2D1::RoundedRect(pill, 6, 6), B(Hex(kAccent, 0.18f)));
        Text(vendor, fPill.Get(), pill, Hex(kAccentHi));
        Text(gSysInfo.gpu[0] ? gSysInfo.gpu : L"Detectando\u2026", fGpu.Get(),
             D2D1::RectF(pill.right + 10, t + 12, r, t + 38), Hex(kText));
        gRt->FillRectangle(D2D1::RectF(l, t + 50, r, t + 51), B(Hex(0xFFFFFF, 0.06f)));

        const wchar_t* labels[5] = {L"Driver", L"Mem\u00F3ria", L"API", L"Monitor", L"Outra GPU"};
        const wchar_t* values[5] = {gSysInfo.driver, gSysInfo.memory, gSysInfo.api, gSysInfo.display,
                                    gSysInfo.otherGpu};
        for (int i = 0; i < gGpuRows; i++) {
            float y = t + 56 + i * kRowH;
            Text(labels[i], fSub.Get(), D2D1::RectF(l, y, l + 90, y + kRowH), Hex(kTextDim));
            Text(values[i][0] ? values[i] : L"\u2014", fRowValue.Get(), D2D1::RectF(l + 80, y, r, y + kRowH),
                 i == 4 ? Hex(kAccentHi) : Hex(0xD4D0E0));
        }
    }

    HRESULT hr = gRt->EndDraw();
    if (hr == D2DERR_RECREATE_TARGET) { gRt.Reset(); gBrush.Reset(); gLogo.Reset(); }

}

// ---------------------------------------------------------------------------
// Animacao
// ---------------------------------------------------------------------------
static bool StepAnimations()
{
    LARGE_INTEGER now, freq; QueryPerformanceCounter(&now); QueryPerformanceFrequency(&freq);
    float dt = gLastTick.QuadPart ? float(double(now.QuadPart - gLastTick.QuadPart) / double(freq.QuadPart)) : 0.016f;
    gLastTick = now;
    dt = std::min(dt, 0.05f);
    const float k = 1.0f - std::exp(-dt * 16.0f);    // suavizacao exponencial

    bool moving = false;
    auto step = [&](float& v, float target) {
        v += (target - v) * k;
        if (std::fabs(target - v) < 0.002f) v = target; else moving = true;
    };
    step(aMain,  gState.enabled.load() ? 1.0f : 0.0f);
    step(aGlow,  gState.enabled.load() ? 1.0f : 0.0f);
    step(aDebug, gState.debugFlow.load() ? 1.0f : 0.0f);
    step(aSeg,   float(MultIndex()));
    step(aGen,   float(std::clamp(gState.generator.load(), 0, 2)));
    step(aFps,   float(FpsIndex()));
    step(aFpsSel, FpsPreset() >= 0 ? 1.0f : 0.0f);
    step(aOsd,   gState.osd.load() ? 1.0f : 0.0f);
    for (int i = 0; i < H_COUNT; i++) step(aHover[i], (gHover == i && i != H_NONE) ? 1.0f : 0.0f);
    return moving;
}

static void Animate()
{
    if (!gAnimating) {
        gAnimating = true;
        gLastTick.QuadPart = 0;
        SetTimer(gUi, TIMER_ANIM, 15, nullptr);
    }
    InvalidateRect(gUi, nullptr, FALSE);
}

// ---------------------------------------------------------------------------
// Entrada
// ---------------------------------------------------------------------------
static int HitTest(float x, float y)
{
    auto onDot = [&](D2D1_POINT_2F p) { float dx = x - p.x, dy = y - p.y; return dx * dx + dy * dy <= 100.0f; };
    if (onDot(kClosePt)) return H_CLOSE;
    if (onDot(kMinPt))   return H_MIN;
    if (In(kMainCard, x, y))  return H_MAIN;
    if (In(kDebugCard, x, y)) return y < kDebugCard.top + kAdvRowH ? H_OSD : H_DEBUG;
    if (In(kFpsDn, x, y)) return H_FPSDN;
    if (In(kFpsUp, x, y)) return H_FPSUP;
    if (In(kFpsStep, x, y)) return H_NONE;
    if (In(kFpsSeg, x, y)) {
        float sw = (kFpsSeg.right - kFpsSeg.left) / 3;
        return H_FPS0 + std::clamp(int((x - kFpsSeg.left) / sw), 0, 2);
    }
    if (In(kGen, x, y)) {
        float sw = (kGen.right - kGen.left) / 3;
        return H_GEN0 + std::clamp(int((x - kGen.left) / sw), 0, 2);
    }
    if (In(kSeg, x, y)) {
        float sw = (kSeg.right - kSeg.left) / 4;
        return H_SEGA + std::clamp(int((x - kSeg.left) / sw), 0, 3);
    }
    return H_NONE;
}

static void Command(int cmd)
{
    if (cmd == CMD_QUIT) gState.running = false;
    PostMessageW(gOverlay, WM_HOTKEY, (WPARAM)cmd, 0);
}

// Muda o FPS do jogo para um valor livre (botoes \u2212/+ e roda do mouse)
static void StepFps(int delta)
{
    const int v = std::clamp(gState.baseFps.load() + delta, kMinBaseFps, kMaxBaseFps);
    if (v == gState.baseFps.load()) return;
    gState.baseFps = v;
    Command(CMD_FPS_CUSTOM);
    Animate();
}

static void Activate(int hit)
{
    switch (hit) {
    case H_CLOSE: Command(CMD_QUIT); DestroyWindow(gUi); break;
    case H_MIN:   ShowWindow(gUi, SW_MINIMIZE); break;
    case H_MAIN:  Command(CMD_TOGGLE); break;
    case H_SEGA:  Command(CMD_XAUTO); break;
    case H_SEG2:  Command(CMD_X2); break;
    case H_SEG3:  Command(CMD_X3); break;
    case H_SEG4:  Command(CMD_X4); break;
    case H_GEN0:  Command(CMD_GEN_FAST); break;
    case H_GEN1:  Command(CMD_GEN_BALANCED); break;
    case H_GEN2:  Command(CMD_GEN_QUALITY); break;
    case H_FPS0:  Command(CMD_FPS30); break;
    case H_FPS1:  Command(CMD_FPS60); break;
    case H_FPS2:  Command(CMD_FPS120); break;
    case H_DEBUG: Command(CMD_DEBUG); break;
    case H_OSD:   Command(CMD_OSD); break;
    }
}

static void SetHover(int h)
{
    if (h == gHover) return;
    gHover = h;
    SetCursor(LoadCursor(nullptr, h != H_NONE ? IDC_HAND : IDC_ARROW));
    Animate();
}

static void ApplyWindowSize()
{
    RECT wr; GetWindowRect(gUi, &wr);
    HMONITOR mon = MonitorFromWindow(gUi, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi = {sizeof(mi)}; GetMonitorInfoW(mon, &mi);
    int w = (int)std::lround(W * Scale()), h = (int)std::lround(H * Scale());
    int x = mi.rcWork.left + ((mi.rcWork.right - mi.rcWork.left) - w) / 2;
    int y = std::max((int)mi.rcWork.top, (int)(mi.rcWork.top + ((mi.rcWork.bottom - mi.rcWork.top) - h) / 2));
    SetWindowPos(gUi, nullptr, x, y, w, h, SWP_NOZORDER | SWP_NOACTIVATE);
}

static LRESULT CALLBACK UiProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_NCCALCSIZE:
        if (wp) return 0;                       // area cliente = janela inteira (sem barra do Windows)
        break;
    case WM_NCHITTEST: {
        POINT p = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        ScreenToClient(hwnd, &p);
        float s = Scale();
        // Fora dos controles, a janela inteira serve para arrastar
        return HitTest(p.x / s, p.y / s) == H_NONE ? HTCAPTION : HTCLIENT;
    }
    case WM_SETCURSOR:
        if (LOWORD(lp) == HTCLIENT) {
            SetCursor(LoadCursor(nullptr, gHover != H_NONE ? IDC_HAND : IDC_ARROW));
            return TRUE;
        }
        break;
    case WM_MOUSEMOVE: {
        if (!gTracking) {
            TRACKMOUSEEVENT t = {sizeof(t), TME_LEAVE, hwnd, 0};
            TrackMouseEvent(&t);
            gTracking = true;
        }
        float s = Scale();
        SetHover(HitTest(GET_X_LPARAM(lp) / s, GET_Y_LPARAM(lp) / s));
        return 0;
    }
    case WM_MOUSELEAVE:
        gTracking = false;
        SetHover(H_NONE);
        return 0;
    case WM_LBUTTONDOWN: {
        float s = Scale();
        gPressed = HitTest(GET_X_LPARAM(lp) / s, GET_Y_LPARAM(lp) / s);
        if (gPressed != H_NONE) SetCapture(hwnd);
        if (gPressed == H_FPSDN || gPressed == H_FPSUP) {     // age ja no clique; segurar repete
            StepFps(gPressed == H_FPSUP ? 1 : -1);
            gRepeatCount = 0;
            SetTimer(hwnd, TIMER_REPEAT, 400, nullptr);
        }
        return 0;
    }
    case WM_LBUTTONUP: {
        float s = Scale();
        int h = HitTest(GET_X_LPARAM(lp) / s, GET_Y_LPARAM(lp) / s);
        int p = gPressed;
        gPressed = H_NONE;
        KillTimer(hwnd, TIMER_REPEAT);
        if (GetCapture() == hwnd) ReleaseCapture();
        if (p == H_FPSDN || p == H_FPSUP) return 0;          // ja contou no clique
        if (h != H_NONE && h == p) Activate(h);
        return 0;
    }
    case WM_TIMER:
        if (wp == TIMER_ANIM) {
            if (!StepAnimations()) { KillTimer(hwnd, TIMER_ANIM); gAnimating = false; }
            InvalidateRect(hwnd, nullptr, FALSE);
        } else if (wp == TIMER_REPEAT) {
            // Segurando \u2212/+: repete, cada vez mais rapido (de 1 em 1, depois de 5 em 5)
            if (gPressed == H_FPSDN || gPressed == H_FPSUP) {
                const int step = ++gRepeatCount > 12 ? 5 : 1;
                StepFps(gPressed == H_FPSUP ? step : -step);
                SetTimer(hwnd, TIMER_REPEAT, 70, nullptr);
            } else KillTimer(hwnd, TIMER_REPEAT);
        } else if (wp == TIMER_STATS) {
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        return 0;
    case WM_MOUSEWHEEL: {                       // roda sobre o FPS do jogo: +1 / -1
        POINT p = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        ScreenToClient(hwnd, &p);
        const float s = Scale(), x = p.x / s, y = p.y / s;
        if (In(kFpsStep, x, y) || In(kFpsSeg, x, y)) {
            const int notches = GET_WHEEL_DELTA_WPARAM(wp) / WHEEL_DELTA;
            StepFps(notches != 0 ? notches : (GET_WHEEL_DELTA_WPARAM(wp) > 0 ? 1 : -1));
            return 0;
        }
        break;
    }
    case WM_APP:                                // UiRefresh(): o estado mudou
        Animate();
        return 0;
    case WM_PAINT: {
        PAINTSTRUCT ps; BeginPaint(hwnd, &ps);
        if (!gAnimating) {                      // o estado pode ter mudado por atalho
            if (StepAnimations()) Animate();
        }
        Paint();
        EndPaint(hwnd, &ps);
        return 0;
    }
    case WM_ERASEBKGND:
        return 1;
    case WM_SIZE:
        if (gRt) gRt->Resize(D2D1::SizeU(LOWORD(lp), HIWORD(lp)));
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    case WM_DPICHANGED: {
        gDpi = (float)HIWORD(wp);
        const RECT* r = reinterpret_cast<const RECT*>(lp);
        SetWindowPos(hwnd, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top,
                     SWP_NOZORDER | SWP_NOACTIVATE);
        if (gRt) { gRt->SetDpi(gDpi, gDpi); LoadLogo(kLogo); }
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    }
    case WM_KEYDOWN:
        if (wp == VK_ESCAPE) { ShowWindow(hwnd, SW_MINIMIZE); return 0; }
        if (wp == VK_SPACE)  { Command(CMD_TOGGLE); return 0; }
        break;
    case WM_CLOSE:                              // Alt+F4 / fechar pela barra de tarefas
        Command(CMD_QUIT);
        DestroyWindow(hwnd);
        return 0;
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

// ---------------------------------------------------------------------------
// Thread da janela
// ---------------------------------------------------------------------------
static DWORD WINAPI UiThread(LPVOID)
{
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    CreateDeviceIndependent();
    ComputeLayout();

    HINSTANCE inst = GetModuleHandleW(nullptr);
    WNDCLASSEXW wc = {sizeof(wc)};
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = UiProc;
    wc.hInstance = inst;
    wc.lpszClassName = L"FrameGenUI";
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.hIcon = (HICON)LoadImageW(inst, MAKEINTRESOURCEW(1), IMAGE_ICON,
                                 GetSystemMetrics(SM_CXICON), GetSystemMetrics(SM_CYICON), 0);
    wc.hIconSm = (HICON)LoadImageW(inst, MAKEINTRESOURCEW(1), IMAGE_ICON,
                                   GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), 0);
    RegisterClassExW(&wc);

    // WS_CAPTION mantem a sombra e a animacao de minimizar; a barra em si e removida no WM_NCCALCSIZE
    DWORD style = WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
    gUi = CreateWindowExW(WS_EX_APPWINDOW, wc.lpszClassName, L"FrameGen", style,
                          CW_USEDEFAULT, CW_USEDEFAULT, (int)W, (int)H, nullptr, nullptr, inst, nullptr);
    if (!gUi) return 1;

    BOOL dark = TRUE;
    DwmSetWindowAttribute(gUi, DWMWA_USE_IMMERSIVE_DARK_MODE, &dark, sizeof(dark));
    int corner = 2;                             // DWMWCP_ROUND (Windows 11)
    DwmSetWindowAttribute(gUi, DWMWA_WINDOW_CORNER_PREFERENCE, &corner, sizeof(corner));
    COLORREF border = RGB(0x2A, 0x24, 0x38);
    DwmSetWindowAttribute(gUi, DWMWA_BORDER_COLOR, &border, sizeof(border));
    MARGINS margins = {0, 0, 0, 1};             // garante a sombra do DWM sem barra de titulo
    DwmExtendFrameIntoClientArea(gUi, &margins);

    gDpi = (float)GetDpiForWindow(gUi);
    ApplyWindowSize();
    SetWindowPos(gUi, nullptr, 0, 0, 0, 0, SWP_FRAMECHANGED | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER);

    // Comeca ja no estado atual, sem animar
    aMain = aGlow = gState.enabled ? 1.0f : 0.0f;
    aDebug = gState.debugFlow ? 1.0f : 0.0f;
    aSeg = float(MultIndex());
    aGen = float(std::clamp(gState.generator.load(), 0, 2));
    aFps = float(FpsIndex());

    ShowWindow(gUi, SW_SHOW);
    SetForegroundWindow(gUi);
    SetTimer(gUi, TIMER_STATS, 500, nullptr);

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    gUi = nullptr;
    CoUninitialize();
    return 0;
}

void UiStart(HWND overlay)
{
    gOverlay = overlay;
    HANDLE t = CreateThread(nullptr, 0, UiThread, nullptr, 0, nullptr);
    if (t) CloseHandle(t);
}

void UiRefresh()
{
    HWND h = gUi;
    if (h) PostMessageW(h, WM_APP, 0, 0);
}
