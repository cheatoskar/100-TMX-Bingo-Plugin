// The head line the bingo and 100% TMX widgets share: the module's picture, its name, a short text on the right.
#pragma once

#include <windows.h>

#include <stdio.h>

#include <cmath>
#include <string>
#include <vector>

#include "ckui.h"
#include "imgui.h"
#include "tmx_logic.h"

namespace widgethead {

// How much the player enlarged this widget (layout mode): the host scales the window's font.
inline float widgetScale() {
    const ImFont* f = ImGui::GetFont();
    const float base = ImGui::GetIO().FontGlobalScale * f->FontSize * f->Scale;
    return base > 0.0f ? ImGui::GetFontSize() / base : 1.0f;
}

// While it lives, text grows by less than a third of what the widget grew: a card is enlarged for its pictures.
struct CalmText {
    float was, k;
    CalmText() : was(widgetScale()), k(was <= 1.0f ? was : 1.0f + (was - 1.0f) * 0.3f) { ImGui::SetWindowFontScale(k); }
    ~CalmText() { ImGui::SetWindowFontScale(was); }
    CalmText(const CalmText&) = delete;
    CalmText& operator=(const CalmText&) = delete;
    float ratio() const { return was > 0.0f ? k / was : 1.0f; } // of the host's scale
};

// icon.png next to the module's DLL as a texture, 0 without one. Release it like any other.
inline uint64_t loadIcon(const HorizonHostApi* host, const void* inModule) {
    HMODULE mod = nullptr;
    wchar_t path[1024];
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, static_cast<const wchar_t*>(inModule), &mod)) return 0;
    const DWORD n = GetModuleFileNameW(mod, path, 1024);
    if (!n || n >= 1024) return 0;
    std::wstring file(path, n);
    file = file.substr(0, file.find_last_of(L'\\') + 1) + L"icon.png";
    FILE* f = nullptr;
    if (_wfopen_s(&f, file.c_str(), L"rb") || !f) return 0;
    std::vector<char> data(1u << 20);
    data.resize(fread(data.data(), 1, data.size(), f));
    fclose(f);
    std::vector<uint8_t> px;
    int w = 0, h = 0;
    if (!tmx::decodeThumb(data.data(), data.size(), px, w, h, 64)) return 0;
    return host->create_texture_rgba(host->plugin, static_cast<uint32_t>(w), static_cast<uint32_t>(h), px.data());
}

// Draws it at the cursor and moves below it.
inline void draw(ck::Look L, float ratio, uint64_t icon, const char* name, float w, const std::string& right, ImU32 rightCol, bool strong) {
    L.scale *= ratio;
    const float fs = ImGui::GetFontSize(), size = fs * 1.1f, side = std::floor(fs * 1.35f);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 p = ImGui::GetCursorScreenPos();
    float x = p.x;
    if (icon) {
        dl->AddImageRounded(static_cast<ImTextureID>(icon), p, ImVec2(p.x + side, p.y + side), ImVec2(0, 0), ImVec2(1, 1), IM_COL32_WHITE, 3.0f * L.scale);
        x += side + 7.0f * L.scale;
    }
    const float top = ck::exchange(L) ? 0.0f : std::floor((side - size) * 0.5f);
    const float h = ck::drawWidgetTitle(L, dl, ImVec2(x, p.y + top), p.x + w - x, name, size, ck::col(L.text));
    if (!right.empty()) {
        ImFont* f = ck::font(L, strong ? ck::kFontBold : ck::kFontBody);
        const float rs = strong ? fs : fs * 0.88f;
        const ImVec2 ts = ck::textSize(f, rs, right);
        const float mid = ck::exchange(L) ? std::floor(15.0f * L.scale + 0.5f) : side;
        ck::text(dl, f, rs, ImVec2(p.x + w - ts.x, p.y + std::floor((mid - ts.y) * 0.5f)), rightCol, right);
    }
    ImGui::Dummy(ImVec2(w, std::fmax(top + h, side)));
}

} // namespace widgethead
