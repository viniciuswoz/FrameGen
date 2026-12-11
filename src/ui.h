// =============================================================================
//  FrameGen - janela de controle (Direct2D + DirectWrite)
//  Roda numa thread propria; conversa com o loop principal pelo estado
//  compartilhado (atomicos) e mandando comandos ao overlay via WM_HOTKEY.
// =============================================================================
#pragma once
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <atomic>

// Comandos (mesmos ids dos atalhos globais registrados no overlay)
enum Cmd { CMD_TOGGLE = 1, CMD_X2, CMD_X3, CMD_X4, CMD_DEBUG, CMD_QUIT,
           CMD_GEN_FAST, CMD_GEN_BALANCED, CMD_GEN_QUALITY, CMD_GEN_NEXT,
           CMD_FPS30, CMD_FPS60, CMD_FPS120, CMD_XAUTO, CMD_FPS_CUSTOM, CMD_OSD };

// Faixa aceita no "FPS do jogo"
constexpr int kMinBaseFps = 20, kMaxBaseFps = 240;

// Geradores de quadros (mesma ordem do gQuality no shader)
enum Generator { GEN_FAST = 0, GEN_BALANCED = 1, GEN_QUALITY = 2 };

struct SharedState {
    std::atomic<bool>  running{true};
    std::atomic<bool>  enabled{false};
    std::atomic<bool>  debugFlow{false};
    std::atomic<bool>  osd{true};          // indicador por cima do jogo
    std::atomic<int>   multiplier{0};      // 0 = Auto (um quadro por refresh do monitor), 2..4 = fixo
    std::atomic<int>   generator{GEN_QUALITY};
    std::atomic<int>   baseFps{60};        // FPS do jogo informado pelo usuario (30/60/120)
    std::atomic<float> fpsBase{0.0f};
    std::atomic<float> fpsOut{0.0f};
    std::atomic<float> gpuMs{0.0f};       // tempo de GPU do FrameGen por quadro exibido (ms)
    std::atomic<float> gpuLoad{0.0f};     // fracao do tempo da GPU usada pelo FrameGen (0..1)
};
extern SharedState gState;

// Preenchido uma vez pelo main.cpp antes de UiStart (so leitura depois)
struct SystemInfo {
    wchar_t  gpu[128]      = L"";
    wchar_t  vendor[16]    = L"";
    wchar_t  driver[64]    = L"";
    wchar_t  memory[64]    = L"";
    wchar_t  api[64]       = L"";
    wchar_t  display[64]   = L"";
    wchar_t  otherGpu[128] = L"";   // GPU mais forte fora do monitor (notebook hibrido)
    unsigned refreshHz     = 60;
};
extern SystemInfo gSysInfo;

// Abre a janela de controle. Os cliques viram WM_HOTKEY postados em `overlay`.
void UiStart(HWND overlay);
// Pede para a janela se redesenhar (chamar apos mudar o estado).
void UiRefresh();
