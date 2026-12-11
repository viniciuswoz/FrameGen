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

static const float W = 360.0f;              // largura da janela
static float       H = 700.0f;              // altura (depende da secao da GPU, ver ComputeLayout)
static const float M = 20.0f;                // margem lateral

// Elementos clicaveis
enum Hit { H_NONE, H_CLOSE, H_MIN, H_MAIN, H_SEG2, H_SEG3, H_SEG4, H_DEBUG };

static D2D1_RECT_F R(float x, float y, float w, float h) { return D2D1::RectF(x, y, x + w, y + h); }

static const D2D1_POINT_2F kClosePt = {24.0f, 24.0f};
static const D2D1_POINT_2F kMinPt   = {44.0f, 24.0f};
static const float         kDotR    = 6.0f;
static const float         kLogo      = 64.0f;
static const D2D1_RECT_F   kMainCard  = R(M, 186, W - 2 * M, 64);
static const D2D1_RECT_F   kSeg       = R(M, 286, W - 2 * M, 40);
static const D2D1_RECT_F   kStatBase  = R(M, 362, (W - 2 * M - 12) / 2, 80);
static const D2D1_RECT_F   kStatOut   = R(M + (W - 2 * M - 12) / 2 + 12, 362, (W - 2 * M - 12) / 2, 80);
static const float         kRowH      = 22.0f;  // linhas de detalhe no cartao da GPU
static D2D1_RECT_F         kGpuCard   = {};
static D2D1_RECT_F         kDebugCard = {};
static int                 gGpuRows   = 4;

// A secao da GPU ganha uma linha extra em notebooks hibridos
static void ComputeLayout()
{
    gGpuRows = gSysInfo.otherGpu[0] ? 5 : 4;
    kGpuCard   = R(M, 482, W - 2 * M, 52 + gGpuRows * kRowH + 8);
    kDebugCard = R(M, kGpuCard.bottom + 14, W - 2 * M, 50);
    H = kDebugCard.bottom + 20;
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

static ComPtr<IDWriteTextFormat> fTitle, fStatus, fLabel, fSub, fSection, fSectionR, fSeg, fValue, fUnit, fBody,
                                 fGpu, fPill, fRowValue;
static ComPtr<IDWriteInlineObject> gEllipsis;

static float gDpi = 96.0f;
static int   gHover = H_NONE, gPressed = H_NONE;
static bool  gTracking = false;

// Animacoes (0..1 ou indice continuo)
static float aMain = 0, aDebug = 0, aSeg = 0, aGlow = 0;
static float aHover[8] = {};
static LARGE_INTEGER gLastTick = {};
static bool  gAnimating = false;
enum { TIMER_STATS = 1, TIMER_ANIM = 2 };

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

    fTitle   = MakeFormat(display, 26, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_TEXT_ALIGNMENT_CENTER);
    fStatus  = MakeFormat(text,    13, DWRITE_FONT_WEIGHT_NORMAL,    DWRITE_TEXT_ALIGNMENT_LEADING);
    fLabel   = MakeFormat(text,    15, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_TEXT_ALIGNMENT_LEADING);
    fSub     = MakeFormat(text,    12, DWRITE_FONT_WEIGHT_NORMAL,    DWRITE_TEXT_ALIGNMENT_LEADING);
    fSection = MakeFormat(text,    11, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_TEXT_ALIGNMENT_LEADING);
    fSeg     = MakeFormat(text,    14, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_TEXT_ALIGNMENT_CENTER);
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
            D2D1::RadialGradientBrushProperties(D2D1::Point2F(W / 2, 100), D2D1::Point2F(0, 0), 190, 150),
            sc.Get(), &rg);
        if (rg) gRt->FillRectangle(R(0, 0, W, 300), rg.Get());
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

    // Icone + titulo + status
    if (gLogo) gRt->DrawBitmap(gLogo.Get(), R(W / 2 - kLogo / 2, 44, kLogo, kLogo));
    Text(L"FrameGen", fTitle.Get(), R(0, 112, W, 36), Hex(kText));
    {
        wchar_t s[64];
        if (on) swprintf(s, 64, L"Ativo · %dx", mult);
        else    swprintf(s, 64, L"Desligado");
        float tw = TextWidth(s, fStatus.Get());
        float x = W / 2 - (tw + 14) / 2;
        gRt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(x + 4, 160), 3.5f, 3.5f),
                         B(Mix(Hex(0x55506A), Hex(kAccentHi), aGlow)));
        Text(s, fStatus.Get(), R(x + 14, 150, tw + 4, 20), Hex(kTextDim));
    }

    // Interruptor principal
    Card(kMainCard, 16, aHover[H_MAIN]);
    Text(L"Geração de quadros", fLabel.Get(), R(kMainCard.left + 18, kMainCard.top + 11, 220, 22), Hex(kText));
    Text(L"Ctrl+Alt+F", fSub.Get(), R(kMainCard.left + 18, kMainCard.top + 33, 220, 18), Hex(kTextDim));
    Switch(kMainCard.right - 18 - 51, kMainCard.top + (64 - 31) / 2, 51, 31, aMain);

    // Multiplicador (controle segmentado)
    Text(L"MULTIPLICADOR", fSection.Get(), R(M + 4, 262, 200, 18), Hex(kTextDim));
    Text(L"Ctrl+Alt+2/3/4", fSectionR.Get(), R(W - M - 204, 262, 200, 18), Hex(0x5E5A6E));
    gRt->FillRoundedRectangle(D2D1::RoundedRect(kSeg, 12, 12), B(Hex(kCard)));
    {
        const float pad = 4, sw = (kSeg.right - kSeg.left - 2 * pad) / 3;
        // Indicador deslizante com degrade
        D2D1_RECT_F ind = R(kSeg.left + pad + sw * aSeg, kSeg.top + pad, sw, kSeg.bottom - kSeg.top - 2 * pad);
        D2D1_GRADIENT_STOP stops[2] = {{0.0f, Hex(kAccent)}, {1.0f, Hex(0x7C3AED)}};
        ComPtr<ID2D1GradientStopCollection> sc;
        gRt->CreateGradientStopCollection(stops, 2, &sc);
        ComPtr<ID2D1LinearGradientBrush> lg;
        gRt->CreateLinearGradientBrush(
            D2D1::LinearGradientBrushProperties(D2D1::Point2F(0, ind.top), D2D1::Point2F(0, ind.bottom)),
            sc.Get(), &lg);
        if (lg) gRt->FillRoundedRectangle(D2D1::RoundedRect(ind, 9, 9), lg.Get());

        const wchar_t* labels[3] = {L"2x", L"3x", L"4x"};
        for (int i = 0; i < 3; i++) {
            D2D1_RECT_F cell = R(kSeg.left + pad + sw * i, kSeg.top, sw, kSeg.bottom - kSeg.top);
            float sel = std::max(0.0f, 1.0f - std::fabs(aSeg - i));
            D2D1_COLOR_F c = Mix(Mix(Hex(kTextDim), Hex(kText), aHover[H_SEG2 + i] * 0.7f), Hex(0xFFFFFF), sel);
            Text(labels[i], fSeg.Get(), cell, c);
        }
    }

    // Desempenho
    Text(L"DESEMPENHO", fSection.Get(), R(M + 4, 338, 200, 18), Hex(kTextDim));
    {
        const D2D1_RECT_F cards[2] = {kStatBase, kStatOut};
        const wchar_t* names[2] = {L"Base", L"Saída"};
        const float vals[2] = {fb, fo};
        for (int i = 0; i < 2; i++) {
            const D2D1_RECT_F& c = cards[i];
            Card(c, 16, 0);
            Text(names[i], fSub.Get(), R(c.left + 16, c.top + 12, 120, 18), Hex(kTextDim));
            wchar_t v[16];
            if (on && vals[i] > 0.5f) swprintf(v, 16, L"%.0f", vals[i]);
            else swprintf(v, 16, L"—");
            D2D1_COLOR_F vc = i == 1 ? Mix(Hex(kText), Hex(kAccentHi), aGlow) : Hex(kText);
            Text(v, fValue.Get(), R(c.left + 14, c.top + 28, 130, 44), vc);
            float tw = TextWidth(v, fValue.Get());
            Text(L"FPS", fUnit.Get(), R(c.left + 14 + tw + 4, c.top + 44, 40, 20), Hex(kTextDim));
        }
    }

    // Dica de limite de FPS: taxa do monitor / multiplicador
    {
        wchar_t tip[96];
        unsigned hz = gSysInfo.refreshHz;
        swprintf(tip, 96, L"Dica: limite o jogo a %u FPS  (%u Hz \u00F7 %dx)", hz / (unsigned)mult, hz, mult);
        Text(tip, fSub.Get(), R(M + 4, kStatBase.bottom + 8, W - 2 * M - 8, 18), Hex(0x6E6A80));
    }

    // Placa de video detectada
    Text(L"PLACA DE V\u00CDDEO", fSection.Get(), R(M + 4, kGpuCard.top - 24, 200, 18), Hex(kTextDim));
    Text(L"detectada automaticamente", fSectionR.Get(), R(W - M - 204, kGpuCard.top - 24, 200, 18), Hex(0x5E5A6E));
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

    // Vetores de movimento (debug)
    Card(kDebugCard, 16, aHover[H_DEBUG]);
    Text(L"Mostrar vetores de movimento", fBody.Get(),
         R(kDebugCard.left + 18, kDebugCard.top, 240, kDebugCard.bottom - kDebugCard.top), Hex(kText));
    Switch(kDebugCard.right - 18 - 40, kDebugCard.top + (50 - 24) / 2, 40, 24, aDebug);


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
    step(aSeg,   float(std::clamp(gState.multiplier.load(), 2, 4) - 2));
    for (int i = 0; i < 8; i++) step(aHover[i], (gHover == i && i != H_NONE) ? 1.0f : 0.0f);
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
    if (In(kDebugCard, x, y)) return H_DEBUG;
    if (In(kSeg, x, y)) {
        float sw = (kSeg.right - kSeg.left) / 3;
        int i = std::clamp(int((x - kSeg.left) / sw), 0, 2);
        return H_SEG2 + i;
    }
    return H_NONE;
}

static void Command(int cmd)
{
    if (cmd == CMD_QUIT) gState.running = false;
    PostMessageW(gOverlay, WM_HOTKEY, (WPARAM)cmd, 0);
}

static void Activate(int hit)
{
    switch (hit) {
    case H_CLOSE: Command(CMD_QUIT); DestroyWindow(gUi); break;
    case H_MIN:   ShowWindow(gUi, SW_MINIMIZE); break;
    case H_MAIN:  Command(CMD_TOGGLE); break;
    case H_SEG2:  Command(CMD_X2); break;
    case H_SEG3:  Command(CMD_X3); break;
    case H_SEG4:  Command(CMD_X4); break;
    case H_DEBUG: Command(CMD_DEBUG); break;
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
    int y = mi.rcWork.top + ((mi.rcWork.bottom - mi.rcWork.top) - h) / 2;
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
        return 0;
    }
    case WM_LBUTTONUP: {
        float s = Scale();
        int h = HitTest(GET_X_LPARAM(lp) / s, GET_Y_LPARAM(lp) / s);
        int p = gPressed;
        gPressed = H_NONE;
        if (GetCapture() == hwnd) ReleaseCapture();
        if (h != H_NONE && h == p) Activate(h);
        return 0;
    }
    case WM_TIMER:
        if (wp == TIMER_ANIM) {
            if (!StepAnimations()) { KillTimer(hwnd, TIMER_ANIM); gAnimating = false; }
            InvalidateRect(hwnd, nullptr, FALSE);
        } else if (wp == TIMER_STATS) {
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        return 0;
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
    aSeg = float(std::clamp(gState.multiplier.load(), 2, 4) - 2);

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
