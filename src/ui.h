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
enum Cmd { CMD_TOGGLE = 1, CMD_X2, CMD_X3, CMD_X4, CMD_DEBUG, CMD_QUIT };

struct SharedState {
    std::atomic<bool>  running{true};
    std::atomic<bool>  enabled{false};
    std::atomic<bool>  debugFlow{false};
    std::atomic<int>   multiplier{2};
    std::atomic<float> fpsBase{0.0f};
    std::atomic<float> fpsOut{0.0f};
};
extern SharedState gState;

// Abre a janela de controle. Os cliques viram WM_HOTKEY postados em `overlay`.
void UiStart(HWND overlay);
// Pede para a janela se redesenhar (chamar apos mudar o estado).
void UiRefresh();
