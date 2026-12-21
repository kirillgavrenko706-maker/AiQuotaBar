#pragma once
#ifndef UNICODE
#define UNICODE
#endif
#include "render.hpp"
#include "config.hpp"
#include <windows.h>
#include <commdlg.h>
#include <vector>
#include <string>

namespace settingsui {

enum SettingsAction {
    ACT_NONE = 0,
    ACT_CLOSE = 1,
    ACT_ICON_STYLE = 2,    // param = 0..3
    ACT_ACCENT = 3,        // param = 0..6
    ACT_ANIM = 4,          // param = 0..3 (Slide, Spring, Fade, None)
    ACT_USED_MODE = 5,     // param = 0 or 1
    ACT_TOGGLE_NOTIFY = 6,
    ACT_TOGGLE_BLINK = 7,
    ACT_TOGGLE_AUTOSTART = 8,
    ACT_TEST_RESET = 9,
    ACT_RESET_POS = 10,
    ACT_TOGGLE_LANG = 11
};

struct SettingsRenderResult {
    int widthPx = 0;
    int heightPx = 0;
    RECT dragBarRect{};
    std::vector<uirender::ClickZone> zones;
};

inline bool pick_custom_icon_file(HWND owner, bool ru, std::wstring& outPath) {
    wchar_t fileBuf[MAX_PATH]{};
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = owner;
    ofn.lpstrFilter = ru
        ? L"Изображения (*.png;*.ico;*.jpg;*.bmp)\0*.png;*.ico;*.jpg;*.jpeg;*.bmp\0Все файлы (*.*)\0*.*\0"
        : L"Images (*.png;*.ico;*.jpg;*.bmp)\0*.png;*.ico;*.jpg;*.jpeg;*.bmp\0All files (*.*)\0*.*\0";
    ofn.lpstrFile = fileBuf;
    ofn.nMaxFile = MAX_PATH;
    ofn.lpstrTitle = ru ? L"Выбери свою иконку для панели задач" : L"Choose a custom taskbar icon";
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    if (GetOpenFileNameW(&ofn)) {
        outPath = fileBuf;
        return true;
    }
    return false;
}

inline HBITMAP render_settings_window(float scale, const appcfg::AppConfig& cfg, bool autoStart,
                                      int hoverZoneIdx, SettingsRenderResult& out) {
    out.zones.clear();

    const float padShadow = 14.0f;
    const float cardW = 352.0f;
    const float cardH = 478.0f;
    const float padX = 18.0f;

    out.widthPx = (int)std::round((cardW + padShadow * 2.0f) * scale);
    out.heightPx = (int)std::round((cardH + padShadow * 2.0f) * scale);

    HBITMAP hbm = uirender::create_dib32(out.widthPx, out.heightPx);
    HDC memDC = CreateCompatibleDC(nullptr);
    HGDIOBJ old = SelectObject(memDC, hbm);

    RECT rc{ 0, 0, out.widthPx, out.heightPx };
    if (uirender::g_d2d.dcTarget && SUCCEEDED(uirender::g_d2d.dcTarget->BindDC(memDC, &rc))) {
        auto* rt = uirender::g_d2d.dcTarget;
        auto* roundStroke = uirender::make_round_stroke();
        auto S = [&](float v) { return v * scale; };
        auto Snap = [&](float v) { return std::round(v * scale); };

        auto is_hovered = [&](int idx) { return hoverZoneIdx == idx; };

        rt->BeginDraw();
        rt->SetAntialiasMode(D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
        rt->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
        if (uirender::g_d2d.sharpParams) rt->SetTextRenderingParams(uirender::g_d2d.sharpParams);
        rt->Clear(D2D1::ColorF(0, 0, 0, 0));

        // Shadow
        for (int i = 5; i >= 1; --i) {
            float exp = i * 2.3f;
            ID2D1SolidColorBrush* sb = nullptr;
            rt->CreateSolidColorBrush(uirender::rgba(0, 0, 0, (24 - i * 3.5f) / 255.0f), &sb);
            if (sb) {
                rt->FillRoundedRectangle(
                    D2D1::RoundedRect(
                        D2D1::RectF(S(padShadow - exp * 0.5f), S(padShadow - exp * 0.2f + i * 1.0f),
                                    S(padShadow + cardW + exp * 0.5f), S(padShadow + cardH + exp * 0.8f + i * 1.0f)),
                        S(13.0f + i * 0.8f), S(13.0f + i * 0.8f)),
                    sb);
                sb->Release();
            }
        }

        ID2D1SolidColorBrush* brBg        = nullptr;
        ID2D1SolidColorBrush* brBorder    = nullptr;
        ID2D1SolidColorBrush* brDiv       = nullptr;
        ID2D1SolidColorBrush* brTile      = nullptr;
        ID2D1SolidColorBrush* brTileHov   = nullptr;
        ID2D1SolidColorBrush* brTileAct   = nullptr;
        ID2D1SolidColorBrush* brTileBd    = nullptr;
        ID2D1SolidColorBrush* brWhite     = nullptr;
        ID2D1SolidColorBrush* brMuted     = nullptr;
        ID2D1SolidColorBrush* brAccent    = nullptr;
        ID2D1SolidColorBrush* brSwitchOff = nullptr;
        ID2D1SolidColorBrush* brRowHov    = nullptr;

        rt->CreateSolidColorBrush(uirender::rgba(0x14, 0x14, 0x17, 1.0f), &brBg);
        rt->CreateSolidColorBrush(uirender::rgba(0x2D, 0x2D, 0x34, 1.0f), &brBorder);
        rt->CreateSolidColorBrush(uirender::rgba(0x22, 0x22, 0x28, 1.0f), &brDiv);
        rt->CreateSolidColorBrush(uirender::rgba(0x1B, 0x1B, 0x20, 1.0f), &brTile);
        rt->CreateSolidColorBrush(uirender::rgba(0x23, 0x23, 0x2A, 1.0f), &brTileHov);
        rt->CreateSolidColorBrush(uirender::rgba(0x28, 0x28, 0x31, 1.0f), &brTileAct);
        rt->CreateSolidColorBrush(uirender::rgba(0x3B, 0x3B, 0x46, 1.0f), &brTileBd);
        rt->CreateSolidColorBrush(uirender::rgba(0xF3, 0xF4, 0xF6, 1.0f), &brWhite);
        rt->CreateSolidColorBrush(uirender::rgba(0x88, 0x8A, 0x94, 1.0f), &brMuted);
        rt->CreateSolidColorBrush(uirender::accent_palette(cfg.accentIndex == 1 ? 0 : cfg.accentIndex), &brAccent);
        rt->CreateSolidColorBrush(uirender::rgba(0x2E, 0x2E, 0x36, 1.0f), &brSwitchOff);
        rt->CreateSolidColorBrush(uirender::rgba(255, 255, 255, 0.045f), &brRowHov);

        auto outerR = D2D1::RectF(Snap(padShadow), Snap(padShadow), Snap(padShadow + cardW), Snap(padShadow + cardH));
        rt->FillRoundedRectangle(D2D1::RoundedRect(outerR, S(13.0f), S(13.0f)), brBg);
        rt->DrawRoundedRectangle(
            D2D1::RoundedRect(D2D1::RectF(outerR.left + 0.5f, outerR.top + 0.5f, outerR.right - 0.5f, outerR.bottom - 0.5f), S(13.0f), S(13.0f)),
            brBorder, 1.0f);

        auto* fTitle  = uirender::make_font(S(14.0f), DWRITE_FONT_WEIGHT_SEMI_BOLD);
        auto* fSec    = uirender::make_font(S(11.0f), DWRITE_FONT_WEIGHT_MEDIUM);
        auto* fItem   = uirender::make_font(S(12.2f), DWRITE_FONT_WEIGHT_REGULAR);
        auto* fSmallC = uirender::make_font(S(10.5f), DWRITE_FONT_WEIGHT_MEDIUM, DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        auto* fBtn    = uirender::make_font(S(11.2f), DWRITE_FONT_WEIGHT_MEDIUM, DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

        float xL = padShadow + padX;
        float xR = padShadow + cardW - padX;
        float innerW = cardW - padX * 2.0f;
        float y = padShadow + 15.0f;

        // Title bar (draggable)
        bool ru = cfg.russian;
        out.dragBarRect = { (LONG)Snap(padShadow), (LONG)Snap(padShadow), (LONG)Snap(xR - 64), (LONG)Snap(y + 24) };
        const wchar_t* ttl = ru ? L"Настройки AiQuotaBar" : L"AiQuotaBar Settings";
        rt->DrawText(ttl, (UINT32)wcslen(ttl), fTitle, D2D1::RectF(Snap(xL), Snap(y), Snap(xR - 66), Snap(y + 20)), brWhite);

        // Compact clickable EN/RU language toggle pill right next to Close ×
        int langIdx = (int)out.zones.size();
        auto langRect = D2D1::RectF(Snap(xR - 58), Snap(y - 1), Snap(xR - 28), Snap(y + 19));
        rt->FillRoundedRectangle(D2D1::RoundedRect(langRect, S(6.0f), S(6.0f)), is_hovered(langIdx) ? brTileAct : brTile);
        rt->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(langRect.left + 0.5f, langRect.top + 0.5f, langRect.right - 0.5f, langRect.bottom - 0.5f), S(6.0f), S(6.0f)), is_hovered(langIdx) ? brTileBd : brDiv, 1.0f);
        const wchar_t* langLbl = ru ? L"RU" : L"EN";
        rt->DrawText(langLbl, 2, fSmallC, langRect, is_hovered(langIdx) ? brWhite : brMuted);
        out.zones.push_back({ { (LONG)langRect.left, (LONG)langRect.top, (LONG)langRect.right, (LONG)langRect.bottom }, ACT_TOGGLE_LANG, 0, L"" });

        // Close button × with hover pill
        int closeIdx = (int)out.zones.size();
        auto closeRect = D2D1::RectF(Snap(xR - 22), Snap(y - 3), Snap(xR + 2), Snap(y + 21));
        if (is_hovered(closeIdx)) {
            rt->FillRoundedRectangle(D2D1::RoundedRect(closeRect, S(6.0f), S(6.0f)), brTileHov);
        }
        float cx = xR - 10.0f, cy = y + 9.0f;
        auto* closePen = is_hovered(closeIdx) ? brWhite : brMuted;
        rt->DrawLine(D2D1::Point2F(S(cx - 4.5f), S(cy - 4.5f)), D2D1::Point2F(S(cx + 4.5f), S(cy + 4.5f)), closePen, S(1.4f), roundStroke);
        rt->DrawLine(D2D1::Point2F(S(cx + 4.5f), S(cy - 4.5f)), D2D1::Point2F(S(cx - 4.5f), S(cy + 4.5f)), closePen, S(1.4f), roundStroke);
        out.zones.push_back({ { (LONG)closeRect.left, (LONG)closeRect.top, (LONG)closeRect.right, (LONG)closeRect.bottom }, ACT_CLOSE, 0, L"" });

        y += 30.0f;
        rt->DrawLine(D2D1::Point2F(Snap(xL), Snap(y) + 0.5f), D2D1::Point2F(Snap(xR), Snap(y) + 0.5f), brDiv, 1.0f);
        y += 12.0f;

        // 1. Icon style picker
        const wchar_t* sIcon = ru ? L"Иконка на панели задач" : L"Taskbar icon";
        rt->DrawText(sIcon, (UINT32)wcslen(sIcon), fSec, D2D1::RectF(Snap(xL), Snap(y), Snap(xR), Snap(y + 15)), brMuted);
        y += 19.0f;

        static const wchar_t* tileNamesRu[4] = { L"Датчик", L"Звезда", L"Полосы", L"Своя…" };
        static const wchar_t* tileNamesEn[4] = { L"Gauge",  L"Spark",  L"Bars",   L"Custom…" };
        const wchar_t** tileNames = ru ? tileNamesRu : tileNamesEn;
        float tileGap = 8.0f;
        float tileW = (innerW - tileGap * 3.0f) / 4.0f;
        float tileH = 52.0f;

        for (int i = 0; i < 4; ++i) {
            int zIdx = (int)out.zones.size();
            float tx = xL + i * (tileW + tileGap);
            bool sel = (cfg.iconStyle == i);
            bool hov = is_hovered(zIdx);
            auto tr = D2D1::RectF(Snap(tx), Snap(y), Snap(tx + tileW), Snap(y + tileH));
            rt->FillRoundedRectangle(D2D1::RoundedRect(tr, S(9.0f), S(9.0f)), sel ? brTileAct : (hov ? brTileHov : brTile));
            rt->DrawRoundedRectangle(
                D2D1::RoundedRect(D2D1::RectF(tr.left + 0.5f, tr.top + 0.5f, tr.right - 0.5f, tr.bottom - 0.5f), S(9.0f), S(9.0f)),
                sel ? brAccent : (hov ? brTileBd : brDiv), sel ? 1.3f : 1.0f);

            if (i < 3 || !cfg.customIconPath.empty()) {
                uirender::draw_taskbar_style_glyph(rt, roundStroke, S(tx + tileW * 0.5f), S(y + 20.0f),
                                                   scale * 0.92f, i, cfg.accentIndex, cfg.customIconPath, 0.0f, hov);
            } else {
                float px = S(tx + tileW * 0.5f), py = S(y + 20.0f), pr = S(5.5f);
                rt->DrawLine(D2D1::Point2F(px - pr, py), D2D1::Point2F(px + pr, py), hov ? brWhite : brMuted, S(1.5f), roundStroke);
                rt->DrawLine(D2D1::Point2F(px, py - pr), D2D1::Point2F(px, py + pr), hov ? brWhite : brMuted, S(1.5f), roundStroke);
            }

            rt->DrawText(tileNames[i], (UINT32)wcslen(tileNames[i]), fSmallC,
                         D2D1::RectF(Snap(tx), Snap(y + 34.0f), Snap(tx + tileW), Snap(y + 49.0f)), (sel || hov) ? brWhite : brMuted);

            out.zones.push_back({ { (LONG)tr.left, (LONG)tr.top, (LONG)tr.right, (LONG)tr.bottom }, ACT_ICON_STYLE, i, L"" });
        }
        y += tileH + 14.0f;

        // 2. Color swatches
        const wchar_t* sCol = ru ? L"Цвет иконки" : L"Icon accent color";
        rt->DrawText(sCol, (UINT32)wcslen(sCol), fSec, D2D1::RectF(Snap(xL), Snap(y), Snap(xR), Snap(y + 15)), brMuted);
        y += 20.0f;

        float swR = 10.5f;
        float swStep = 33.0f;
        for (int i = 0; i < 7; ++i) {
            int zIdx = (int)out.zones.size();
            float scx = xL + swR + 2.0f + i * swStep;
            float scy = y + swR + 2.0f;
            bool sel = (cfg.accentIndex == i);
            bool hov = is_hovered(zIdx);

            if (sel || hov) {
                rt->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(S(scx), S(scy)), S(swR + 3.0f), S(swR + 3.0f)),
                                sel ? brWhite : brMuted, S(sel ? 1.5f : 1.1f));
            }

            float drawR = hov ? (swR + 0.8f) : swR;
            if (i == 1) {
                D2D1_GRADIENT_STOP stops[4] = {
                    { 0.00f, uirender::rgba(0xEA, 0x43, 0x35) },
                    { 0.34f, uirender::rgba(0xFB, 0xBC, 0x05) },
                    { 0.66f, uirender::rgba(0x34, 0xA8, 0x53) },
                    { 1.00f, uirender::rgba(0x42, 0x85, 0xF4) }
                };
                ID2D1GradientStopCollection* sc = nullptr;
                if (SUCCEEDED(rt->CreateGradientStopCollection(stops, 4, &sc)) && sc) {
                    ID2D1LinearGradientBrush* lg = nullptr;
                    auto gp = D2D1::LinearGradientBrushProperties(
                        D2D1::Point2F(S(scx - drawR), S(scy - drawR)), D2D1::Point2F(S(scx + drawR), S(scy + drawR)));
                    if (SUCCEEDED(rt->CreateLinearGradientBrush(gp, sc, &lg)) && lg) {
                        rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(S(scx), S(scy)), S(drawR), S(drawR)), lg);
                        lg->Release();
                    }
                    sc->Release();
                }
            } else {
                ID2D1SolidColorBrush* cb = nullptr;
                if (SUCCEEDED(rt->CreateSolidColorBrush(uirender::accent_palette(i), &cb)) && cb) {
                    rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(S(scx), S(scy)), S(drawR), S(drawR)), cb);
                    cb->Release();
                }
            }

            out.zones.push_back({
                { (LONG)Snap(scx - swR - 4), (LONG)Snap(scy - swR - 4), (LONG)Snap(scx + swR + 4), (LONG)Snap(scy + swR + 4) },
                ACT_ACCENT, i, L""
            });
        }
        y += swR * 2.0f + 18.0f;

        // 3. Animation segmented picker (4 distinct styles!)
        const wchar_t* sAnim = ru ? L"Анимация открытия" : L"Popup animation";
        rt->DrawText(sAnim, (UINT32)wcslen(sAnim), fSec, D2D1::RectF(Snap(xL), Snap(y), Snap(xR), Snap(y + 15)), brMuted);
        y += 19.0f;

        auto draw_segmented = [&](const std::vector<const wchar_t*>& labels, int selectedIdx, int actionId) {
            float segH = 29.0f;
            auto bgR = D2D1::RectF(Snap(xL), Snap(y), Snap(xR), Snap(y + segH));
            rt->FillRoundedRectangle(D2D1::RoundedRect(bgR, S(8.0f), S(8.0f)), brTile);
            rt->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(bgR.left + 0.5f, bgR.top + 0.5f, bgR.right - 0.5f, bgR.bottom - 0.5f), S(8.0f), S(8.0f)), brDiv, 1.0f);

            float sw = (innerW - 4.0f) / (float)labels.size();
            for (int i = 0; i < (int)labels.size(); ++i) {
                int zIdx = (int)out.zones.size();
                float sx = xL + 2.0f + i * sw;
                bool sel = (i == selectedIdx);
                bool hov = is_hovered(zIdx);
                auto sr = D2D1::RectF(Snap(sx), Snap(y + 2.0f), Snap(sx + sw), Snap(y + segH - 2.0f));
                if (sel) {
                    rt->FillRoundedRectangle(D2D1::RoundedRect(sr, S(6.0f), S(6.0f)), brTileAct);
                    rt->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(sr.left + 0.5f, sr.top + 0.5f, sr.right - 0.5f, sr.bottom - 0.5f), S(6.0f), S(6.0f)), brTileBd, 1.0f);
                } else if (hov) {
                    rt->FillRoundedRectangle(D2D1::RoundedRect(sr, S(6.0f), S(6.0f)), brRowHov);
                }
                rt->DrawText(labels[i], (UINT32)wcslen(labels[i]), fBtn, sr, (sel || hov) ? brWhite : brMuted);
                out.zones.push_back({ { (LONG)sr.left, (LONG)sr.top, (LONG)sr.right, (LONG)sr.bottom }, actionId, i, L"" });
            }
            y += segH + 13.0f;
        };

        if (ru) draw_segmented({ L"Слайд", L"Пружина", L"Фейд", L"Нет" }, cfg.animStyle, ACT_ANIM);
        else    draw_segmented({ L"Slide", L"Spring",  L"Fade", L"Off" }, cfg.animStyle, ACT_ANIM);

        // 4. Percent format segmented picker
        const wchar_t* sPct = ru ? L"Отображение процентов" : L"Percentage display";
        rt->DrawText(sPct, (UINT32)wcslen(sPct), fSec, D2D1::RectF(Snap(xL), Snap(y), Snap(xR), Snap(y + 15)), brMuted);
        y += 19.0f;
        if (ru) draw_segmented({ L"Осталось %", L"Занято %" }, cfg.showUsedPercent ? 1 : 0, ACT_USED_MODE);
        else    draw_segmented({ L"Remaining %", L"Used %" },  cfg.showUsedPercent ? 1 : 0, ACT_USED_MODE);

        // 5. Toggle switches with subtle row hover highlight
        rt->DrawLine(D2D1::Point2F(Snap(xL), Snap(y) + 0.5f), D2D1::Point2F(Snap(xR), Snap(y) + 0.5f), brDiv, 1.0f);
        y += 10.0f;

        auto draw_toggle_row = [&](const wchar_t* label, bool on, int actionId) {
            int zIdx = (int)out.zones.size();
            float rh = 30.0f;
            auto rowR = D2D1::RectF(Snap(xL - 6.0f), Snap(y), Snap(xR + 6.0f), Snap(y + rh));
            if (is_hovered(zIdx)) {
                rt->FillRoundedRectangle(D2D1::RoundedRect(rowR, S(7.0f), S(7.0f)), brRowHov);
            }

            rt->DrawText(label, (UINT32)wcslen(label), fItem,
                         D2D1::RectF(Snap(xL), Snap(y + 6.0f), Snap(xR - 44.0f), Snap(y + rh)), brWhite);

            float tw = 34.0f, th = 18.0f;
            float tx = xR - tw, ty = y + (rh - th) * 0.5f;
            auto tr = D2D1::RectF(Snap(tx), Snap(ty), Snap(tx + tw), Snap(ty + th));
            rt->FillRoundedRectangle(D2D1::RoundedRect(tr, S(th * 0.5f), S(th * 0.5f)), on ? brAccent : brSwitchOff);

            float knobR = 6.5f;
            float kx = on ? (tx + tw - knobR - 2.8f) : (tx + knobR + 2.8f);
            float ky = ty + th * 0.5f;
            rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(S(kx), S(ky)), S(knobR), S(knobR)), brWhite);

            out.zones.push_back({ { (LONG)rowR.left, (LONG)rowR.top, (LONG)rowR.right, (LONG)rowR.bottom }, actionId, 0, L"" });
            y += rh + 2.0f;
        };

        draw_toggle_row(ru ? L"Уведомление при сбросе лимита" : L"Notify when quota resets",   cfg.notifyOnReset, ACT_TOGGLE_NOTIFY);
        draw_toggle_row(ru ? L"Мигать иконкой при сбросе"     : L"Pulse icon on quota reset",  cfg.blinkOnReset,  ACT_TOGGLE_BLINK);
        draw_toggle_row(ru ? L"Автозапуск с Windows"          : L"Start with Windows",         autoStart,         ACT_TOGGLE_AUTOSTART);

        y += 10.0f;

        // 6. Bottom action buttons with hover highlight
        float bGap = 8.0f;
        float bW = (innerW - bGap) * 0.5f;
        float bH = 31.0f;

        auto draw_btn = [&](float bx, const wchar_t* text, int actionId) {
            int zIdx = (int)out.zones.size();
            bool hov = is_hovered(zIdx);
            auto br = D2D1::RectF(Snap(bx), Snap(y), Snap(bx + bW), Snap(y + bH));
            rt->FillRoundedRectangle(D2D1::RoundedRect(br, S(8.0f), S(8.0f)), hov ? brTileAct : brTile);
            rt->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(br.left + 0.5f, br.top + 0.5f, br.right - 0.5f, br.bottom - 0.5f), S(8.0f), S(8.0f)), hov ? brAccent : brTileBd, 1.0f);
            rt->DrawText(text, (UINT32)wcslen(text), fBtn, br, brWhite);
            out.zones.push_back({ { (LONG)br.left, (LONG)br.top, (LONG)br.right, (LONG)br.bottom }, actionId, 0, L"" });
        };

        draw_btn(xL,            ru ? L"Тест сброса"      : L"Test reset alert", ACT_TEST_RESET);
        draw_btn(xL + bW + bGap, ru ? L"Сбросить позицию" : L"Reset position",   ACT_RESET_POS);

        rt->EndDraw();

        if (fTitle)  fTitle->Release();
        if (fSec)    fSec->Release();
        if (fItem)   fItem->Release();
        if (fSmallC) fSmallC->Release();
        if (fBtn)    fBtn->Release();

        if (brBg)       brBg->Release();
        if (brBorder)   brBorder->Release();
        if (brDiv)      brDiv->Release();
        if (brTile)     brTile->Release();
        if (brTileHov)  brTileHov->Release();
        if (brTileAct)  brTileAct->Release();
        if (brTileBd)   brTileBd->Release();
        if (brWhite)    brWhite->Release();
        if (brMuted)    brMuted->Release();
        if (brAccent)   brAccent->Release();
        if (brSwitchOff) brSwitchOff->Release();
        if (brRowHov)   brRowHov->Release();
        if (roundStroke) roundStroke->Release();
    }

    SelectObject(memDC, old);
    DeleteDC(memDC);
    return hbm;
}

} // namespace settingsui
