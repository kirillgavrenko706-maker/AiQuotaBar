#pragma once
#ifndef UNICODE
#define UNICODE
#endif
#include "providers.hpp"
#include "config.hpp"
#include <windows.h>
#include <d2d1.h>
#include <dwrite_3.h>
#include <wincodec.h>
#include <cmath>
#include <vector>
#include <string>
#include <algorithm>
#include <filesystem>

namespace uirender {

struct ClickZone {
    RECT rect{};
    int actionType = 0; // 1 = refresh, 2 = run command, 3+ = settings actions
    int param = 0;
    std::wstring command;
};

struct FlyoutRenderResult {
    int widthPx = 0;
    int heightPx = 0;
    std::vector<ClickZone> clickZones;
};

struct D2DContext {
    ID2D1Factory* d2dFactory = nullptr;
    IDWriteFactory3* dwriteFactory = nullptr;
    ID2D1DCRenderTarget* dcTarget = nullptr;
    IDWriteRenderingParams* sharpParams = nullptr;
    IDWriteFontCollection1* customFontColl = nullptr;
    IWICImagingFactory* wicFactory = nullptr;
    std::wstring fontFamilyName = L"Segoe UI Variable Text";

    // Cached custom taskbar icon + official brand icons (WIC Fant-scaled 32bpp premultiplied BGRA)
    std::wstring loadedCustomPath;
    IWICBitmapSource* customIconSrc = nullptr;
    IWICBitmapSource* brandIconSrc[3] = { nullptr, nullptr, nullptr }; // 0=Codex, 1=Claude, 2=Antigravity

    IWICBitmapSource* load_wic_scaled_icon(const std::wstring& path, UINT targetPx = 48) {
        if (!wicFactory || path.empty() || !std::filesystem::exists(path)) return nullptr;
        IWICBitmapDecoder* decoder = nullptr;
        IWICBitmapSource* result = nullptr;
        if (SUCCEEDED(wicFactory->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnLoad, &decoder)) && decoder) {
            IWICBitmapFrameDecode* frame = nullptr;
            if (SUCCEEDED(decoder->GetFrame(0, &frame)) && frame) {
                IWICBitmapScaler* scaler = nullptr;
                if (SUCCEEDED(wicFactory->CreateBitmapScaler(&scaler)) && scaler) {
                    if (SUCCEEDED(scaler->Initialize(frame, targetPx, targetPx, WICBitmapInterpolationModeFant))) {
                        IWICFormatConverter* conv = nullptr;
                        if (SUCCEEDED(wicFactory->CreateFormatConverter(&conv)) && conv) {
                            if (SUCCEEDED(conv->Initialize(scaler, GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, nullptr, 0.0, WICBitmapPaletteTypeCustom))) {
                                result = conv;
                                result->AddRef();
                            }
                            conv->Release();
                        }
                    }
                    scaler->Release();
                }
                frame->Release();
            }
            decoder->Release();
        }
        return result;
    }

    void load_brand_icons() {
        wchar_t exePath[MAX_PATH]{};
        GetModuleFileNameW(nullptr, exePath, MAX_PATH);
        std::filesystem::path iconDir = std::filesystem::path(exePath).parent_path() / L"icons";
        if (!std::filesystem::exists(iconDir)) return;
        static const wchar_t* names[3] = { L"codex.png", L"claude.png", L"antigravity.png" };
        for (int i = 0; i < 3; ++i) {
            brandIconSrc[i] = load_wic_scaled_icon((iconDir / names[i]).wstring(), 48);
        }
    }

    bool init() {
        CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);

        HRESULT hr = D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, &d2dFactory);
        if (FAILED(hr) || !d2dFactory) return false;

        hr = DWriteCreateFactory(
            DWRITE_FACTORY_TYPE_SHARED,
            __uuidof(IDWriteFactory3),
            reinterpret_cast<IUnknown**>(&dwriteFactory));
        if (FAILED(hr) || !dwriteFactory) return false;

        D2D1_RENDER_TARGET_PROPERTIES props = D2D1::RenderTargetProperties(
            D2D1_RENDER_TARGET_TYPE_SOFTWARE,
            D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED),
            96.0f, 96.0f,
            D2D1_RENDER_TARGET_USAGE_NONE,
            D2D1_FEATURE_LEVEL_DEFAULT);

        hr = d2dFactory->CreateDCRenderTarget(&props, &dcTarget);
        if (FAILED(hr) || !dcTarget) return false;

        IDWriteRenderingParams* defaultParams = nullptr;
        if (SUCCEEDED(dwriteFactory->CreateRenderingParams(&defaultParams)) && defaultParams) {
            static_cast<IDWriteFactory*>(dwriteFactory)->CreateCustomRenderingParams(
                defaultParams->GetGamma(),
                0.65f,
                defaultParams->GetClearTypeLevel(),
                defaultParams->GetPixelGeometry(),
                DWRITE_RENDERING_MODE_NATURAL_SYMMETRIC,
                &sharpParams);
            defaultParams->Release();
        }

        CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                         IID_PPV_ARGS(&wicFactory));

        load_bundled_inter_font();
        load_brand_icons();
        return true;
    }

    void load_bundled_inter_font() {
        wchar_t exePath[MAX_PATH]{};
        GetModuleFileNameW(nullptr, exePath, MAX_PATH);
        std::filesystem::path fontPath = std::filesystem::path(exePath).parent_path() / L"fonts" / L"Inter.ttf";
        if (!std::filesystem::exists(fontPath)) return;

        IDWriteFontSetBuilder* baseBuilder = nullptr;
        if (FAILED(dwriteFactory->CreateFontSetBuilder(&baseBuilder)) || !baseBuilder) return;

        IDWriteFontSetBuilder1* builder = nullptr;
        if (FAILED(baseBuilder->QueryInterface(__uuidof(IDWriteFontSetBuilder1), reinterpret_cast<void**>(&builder))) || !builder) {
            baseBuilder->Release();
            return;
        }
        baseBuilder->Release();

        IDWriteFontFile* fontFile = nullptr;
        if (SUCCEEDED(dwriteFactory->CreateFontFileReference(fontPath.c_str(), nullptr, &fontFile)) && fontFile) {
            if (SUCCEEDED(builder->AddFontFile(fontFile))) {
                IDWriteFontSet* fontSet = nullptr;
                if (SUCCEEDED(builder->CreateFontSet(&fontSet)) && fontSet) {
                    if (SUCCEEDED(dwriteFactory->CreateFontCollectionFromFontSet(fontSet, &customFontColl)) && customFontColl) {
                        fontFamilyName = L"Inter";
                    }
                    fontSet->Release();
                }
            }
            fontFile->Release();
        }
        builder->Release();
    }

    ID2D1Bitmap* get_custom_icon_bitmap(ID2D1RenderTarget* rt, const std::wstring& path) {
        if (!wicFactory || path.empty() || !std::filesystem::exists(path)) return nullptr;

        if (loadedCustomPath != path || !customIconSrc) {
            if (customIconSrc) { customIconSrc->Release(); customIconSrc = nullptr; }
            loadedCustomPath = path;
            customIconSrc = load_wic_scaled_icon(path, 48);
        }

        if (!customIconSrc) return nullptr;
        ID2D1Bitmap* bmp = nullptr;
        rt->CreateBitmapFromWicBitmap(customIconSrc, nullptr, &bmp);
        return bmp;
    }

    ID2D1Bitmap* get_brand_icon_bitmap(ID2D1RenderTarget* rt, quota::ProviderId id) {
        int idx = (id == quota::ProviderId::Codex) ? 0 : (id == quota::ProviderId::Claude ? 1 : 2);
        if (!brandIconSrc[idx]) return nullptr;
        ID2D1Bitmap* bmp = nullptr;
        rt->CreateBitmapFromWicBitmap(brandIconSrc[idx], nullptr, &bmp);
        return bmp;
    }

    void shutdown() {
        for (int i = 0; i < 3; ++i) {
            if (brandIconSrc[i]) { brandIconSrc[i]->Release(); brandIconSrc[i] = nullptr; }
        }
        if (customIconSrc) { customIconSrc->Release(); customIconSrc = nullptr; }
        if (wicFactory) { wicFactory->Release(); wicFactory = nullptr; }
        if (customFontColl) { customFontColl->Release(); customFontColl = nullptr; }
        if (sharpParams) { sharpParams->Release(); sharpParams = nullptr; }
        if (dcTarget) { dcTarget->Release(); dcTarget = nullptr; }
        if (dwriteFactory) { dwriteFactory->Release(); dwriteFactory = nullptr; }
        if (d2dFactory) { d2dFactory->Release(); d2dFactory = nullptr; }
        CoUninitialize();
    }
};

inline D2DContext g_d2d;

inline D2D1_COLOR_F rgba(BYTE r, BYTE g, BYTE b, float a = 1.0f) {
    return D2D1::ColorF(r / 255.0f, g / 255.0f, b / 255.0f, a);
}

inline D2D1_COLOR_F accent_palette(int idx) {
    switch (idx) {
        case 0: return rgba(0xB2, 0x66, 0xFF); // Purple (matches mouse/headset)
        case 1: return rgba(0x42, 0x85, 0xF4); // Multicolor primary (Google Blue)
        case 2: return rgba(0xEC, 0xEE, 0xF2); // Crisp White
        case 3: return rgba(0x38, 0xBD, 0xF8); // Sky Cyan
        case 4: return rgba(0x34, 0xD3, 0x99); // Emerald
        case 5: return rgba(0xD9, 0x77, 0x57); // Claude Terracotta
        case 6: return rgba(0xF4, 0x72, 0xB6); // Rose Pink
        default: return rgba(0xB2, 0x66, 0xFF);
    }
}

inline D2D1_COLOR_F bar_color(double remainingPct) {
    if (remainingPct <= 5.0)  return rgba(0xE8, 0x58, 0x68);
    if (remainingPct <= 25.0) return rgba(0xE5, 0xA8, 0x2E);
    return rgba(0x36, 0xC9, 0x78);
}

inline HBITMAP create_dib32(int w, int h, void** bitsOut = nullptr) {
    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = w;
    bmi.bmiHeader.biHeight = -h;
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;
    void* bits = nullptr;
    HBITMAP hbm = CreateDIBSection(nullptr, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (bitsOut) *bitsOut = bits;
    return hbm;
}

inline void present_layered(HWND hwnd, HBITMAP hbm, int x, int y, int w, int h, BYTE alpha = 255) {
    HDC screenDC = GetDC(nullptr);
    HDC memDC = CreateCompatibleDC(screenDC);
    HGDIOBJ oldObj = SelectObject(memDC, hbm);

    POINT ptSrc{ 0, 0 };
    POINT ptDst{ x, y };
    SIZE sz{ w, h };
    BLENDFUNCTION bf{};
    bf.BlendOp = AC_SRC_OVER;
    bf.SourceConstantAlpha = alpha;
    bf.AlphaFormat = AC_SRC_ALPHA;

    UpdateLayeredWindow(hwnd, screenDC, &ptDst, &sz, memDC, &ptSrc, 0, &bf, ULW_ALPHA);

    SelectObject(memDC, oldObj);
    DeleteDC(memDC);
    ReleaseDC(nullptr, screenDC);
}

inline IDWriteTextFormat* make_font(float sizePx, DWRITE_FONT_WEIGHT weight,
                                    DWRITE_TEXT_ALIGNMENT hAlign = DWRITE_TEXT_ALIGNMENT_LEADING,
                                    DWRITE_PARAGRAPH_ALIGNMENT vAlign = DWRITE_PARAGRAPH_ALIGNMENT_NEAR) {
    IDWriteTextFormat* fmt = nullptr;
    HRESULT hr = g_d2d.dwriteFactory->CreateTextFormat(
        g_d2d.fontFamilyName.c_str(),
        g_d2d.customFontColl, // uses bundled Inter.ttf if loaded, else system font collection
        weight,
        DWRITE_FONT_STYLE_NORMAL,
        DWRITE_FONT_STRETCH_NORMAL,
        sizePx,
        L"ru-RU",
        &fmt);
    if (FAILED(hr) || !fmt) {
        g_d2d.dwriteFactory->CreateTextFormat(
            L"Segoe UI Variable Text",
            nullptr,
            weight,
            DWRITE_FONT_STYLE_NORMAL,
            DWRITE_FONT_STRETCH_NORMAL,
            sizePx,
            L"ru-RU",
            &fmt);
    }
    if (fmt) {
        fmt->SetTextAlignment(hAlign);
        fmt->SetParagraphAlignment(vAlign);
        fmt->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
        DWRITE_TRIMMING trim{ DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0 };
        IDWriteInlineObject* ellip = nullptr;
        if (SUCCEEDED(g_d2d.dwriteFactory->CreateEllipsisTrimmingSign(fmt, &ellip)) && ellip) {
            fmt->SetTrimming(&trim, ellip);
            ellip->Release();
        }
    }
    return fmt;
}

inline float measure_text_width(const std::wstring& text, IDWriteTextFormat* fmt) {
    if (!fmt || text.empty()) return 0.0f;
    IDWriteTextLayout* layout = nullptr;
    if (FAILED(g_d2d.dwriteFactory->CreateTextLayout(text.c_str(), (UINT32)text.size(), fmt, 1000.0f, 100.0f, &layout)) || !layout)
        return 0.0f;
    DWRITE_TEXT_METRICS m{};
    layout->GetMetrics(&m);
    layout->Release();
    return m.widthIncludingTrailingWhitespace;
}

inline ID2D1StrokeStyle* make_round_stroke() {
    ID2D1StrokeStyle* ss = nullptr;
    D2D1_STROKE_STYLE_PROPERTIES props = D2D1::StrokeStyleProperties(
        D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_LINE_JOIN_ROUND);
    g_d2d.d2dFactory->CreateStrokeStyle(props, nullptr, 0, &ss);
    return ss;
}

// ======================= AUTHENTIC ANTIGRAVITY-STYLE BRAND ICONS =======================

// 1. Official 4-color Google Gemini curved 4-point sparkle (matching user's Antigravity screenshot!)
inline void draw_gemini_sparkle(ID2D1RenderTarget* rt, float cx, float cy, float r, bool multicolor = true, D2D1_COLOR_F monoColor = {}) {
    ID2D1PathGeometry* path = nullptr;
    if (FAILED(g_d2d.d2dFactory->CreatePathGeometry(&path)) || !path) return;

    ID2D1GeometrySink* sink = nullptr;
    if (SUCCEEDED(path->Open(&sink)) && sink) {
        float c = r * 0.18f; // tight smooth Bezier curve control for iconic Gemini sparkle
        sink->BeginFigure(D2D1::Point2F(cx, cy - r), D2D1_FIGURE_BEGIN_FILLED);
        sink->AddBezier(D2D1::BezierSegment(D2D1::Point2F(cx + c, cy - c), D2D1::Point2F(cx + c, cy - c), D2D1::Point2F(cx + r, cy)));
        sink->AddBezier(D2D1::BezierSegment(D2D1::Point2F(cx + c, cy + c), D2D1::Point2F(cx + c, cy + c), D2D1::Point2F(cx, cy + r)));
        sink->AddBezier(D2D1::BezierSegment(D2D1::Point2F(cx - c, cy + c), D2D1::Point2F(cx - c, cy + c), D2D1::Point2F(cx - r, cy)));
        sink->AddBezier(D2D1::BezierSegment(D2D1::Point2F(cx - c, cy - c), D2D1::Point2F(cx - c, cy - c), D2D1::Point2F(cx, cy - r)));
        sink->EndFigure(D2D1_FIGURE_END_CLOSED);
        sink->Close();
        sink->Release();
    }

    if (multicolor) {
        // 4-color diagonal Google gradient: Red -> Yellow -> Green -> Blue (matching Antigravity's icon!)
        D2D1_GRADIENT_STOP stops[4] = {
            { 0.00f, rgba(0xEA, 0x43, 0x35) }, // Google Red (top-left)
            { 0.34f, rgba(0xFB, 0xBC, 0x05) }, // Google Yellow
            { 0.66f, rgba(0x34, 0xA8, 0x53) }, // Google Green
            { 1.00f, rgba(0x42, 0x85, 0xF4) }  // Google Blue (bottom-right)
        };
        ID2D1GradientStopCollection* sc = nullptr;
        if (SUCCEEDED(rt->CreateGradientStopCollection(stops, 4, &sc)) && sc) {
            ID2D1LinearGradientBrush* lg = nullptr;
            auto gp = D2D1::LinearGradientBrushProperties(
                D2D1::Point2F(cx - r * 0.72f, cy - r * 0.72f),
                D2D1::Point2F(cx + r * 0.72f, cy + r * 0.72f));
            if (SUCCEEDED(rt->CreateLinearGradientBrush(gp, sc, &lg)) && lg) {
                rt->FillGeometry(path, lg);
                lg->Release();
            }
            sc->Release();
        }
    } else {
        ID2D1SolidColorBrush* br = nullptr;
        if (SUCCEEDED(rt->CreateSolidColorBrush(monoColor, &br)) && br) {
            rt->FillGeometry(path, br);
            br->Release();
        }
    }
    path->Release();
}

// 2. Official warm terracotta Claude 12-ray starburst (matching `Claude Opus 5.5` in screenshot!)
inline void draw_claude_starburst(ID2D1RenderTarget* rt, ID2D1StrokeStyle* roundStroke, float cx, float cy, float r) {
    ID2D1SolidColorBrush* br = nullptr;
    if (FAILED(rt->CreateSolidColorBrush(rgba(0xDE, 0x7A, 0x56), &br)) || !br) return;

    const int rays = 12;
    for (int i = 0; i < rays; ++i) {
        double ang = (i * (360.0 / rays) - 90.0) * 3.1415926535 / 180.0;
        float inner = r * 0.22f;
        float outer = (i % 2 == 0) ? r : (r * 0.76f);
        float w = (i % 2 == 0) ? (r * 0.21f) : (r * 0.17f);
        rt->DrawLine(
            D2D1::Point2F(cx + (float)(std::cos(ang) * inner), cy + (float)(std::sin(ang) * inner)),
            D2D1::Point2F(cx + (float)(std::cos(ang) * outer), cy + (float)(std::sin(ang) * outer)),
            br, w, roundStroke);
    }
    rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), r * 0.24f, r * 0.24f), br);
    br->Release();
}

// 3. Official clean monochrome white OpenAI / Codex 6-petal blossom knot
inline void draw_openai_knot(ID2D1RenderTarget* rt, ID2D1StrokeStyle* roundStroke, float cx, float cy, float r) {
    ID2D1SolidColorBrush* br = nullptr;
    if (FAILED(rt->CreateSolidColorBrush(rgba(0xEC, 0xEE, 0xF3), &br)) || !br) return;

    float strokeW = std::max(1.25f, r * 0.21f);
    float petalDist = r * 0.44f;
    float petalR = r * 0.46f;

    // 6 clean interlocking arcs around a hexagonal center — crisp at 14-16px!
    for (int i = 0; i < 6; ++i) {
        double ang = (i * 60.0 - 90.0) * 3.1415926535 / 180.0;
        float px = cx + (float)(std::cos(ang) * petalDist);
        float py = cy + (float)(std::sin(ang) * petalDist);

        ID2D1PathGeometry* arc = nullptr;
        if (SUCCEEDED(g_d2d.d2dFactory->CreatePathGeometry(&arc)) && arc) {
            ID2D1GeometrySink* sink = nullptr;
            if (SUCCEEDED(arc->Open(&sink)) && sink) {
                double a1 = ang - 1.35;
                double a2 = ang + 1.55;
                sink->BeginFigure(D2D1::Point2F(px + (float)(std::cos(a1) * petalR), py + (float)(std::sin(a1) * petalR)), D2D1_FIGURE_BEGIN_HOLLOW);
                sink->AddArc(D2D1::ArcSegment(
                    D2D1::Point2F(px + (float)(std::cos(a2) * petalR), py + (float)(std::sin(a2) * petalR)),
                    D2D1::SizeF(petalR, petalR), 0.0f, D2D1_SWEEP_DIRECTION_CLOCKWISE, D2D1_ARC_SIZE_SMALL));
                sink->EndFigure(D2D1_FIGURE_END_OPEN);
                sink->Close();
                sink->Release();
            }
            rt->DrawGeometry(arc, br, strokeW, roundStroke);
            arc->Release();
        }
    }
    br->Release();
}

// 4. Clean Antigravity "View Usage" speedometer gauge icon (from user's screenshot!)
inline void draw_usage_gauge(ID2D1RenderTarget* rt, ID2D1StrokeStyle* roundStroke,
                             float cx, float cy, float r, D2D1_COLOR_F color, float strokeW) {
    ID2D1SolidColorBrush* br = nullptr;
    if (FAILED(rt->CreateSolidColorBrush(color, &br)) || !br) return;

    // 230-degree open gauge arc
    ID2D1PathGeometry* arc = nullptr;
    if (SUCCEEDED(g_d2d.d2dFactory->CreatePathGeometry(&arc)) && arc) {
        ID2D1GeometrySink* sink = nullptr;
        if (SUCCEEDED(arc->Open(&sink)) && sink) {
            double a1 = 155.0 * 3.1415926535 / 180.0;
            double a2 = 385.0 * 3.1415926535 / 180.0;
            sink->BeginFigure(D2D1::Point2F(cx + (float)(std::cos(a1) * r), cy + (float)(std::sin(a1) * r)), D2D1_FIGURE_BEGIN_HOLLOW);
            sink->AddArc(D2D1::ArcSegment(
                D2D1::Point2F(cx + (float)(std::cos(a2) * r), cy + (float)(std::sin(a2) * r)),
                D2D1::SizeF(r, r), 0.0f, D2D1_SWEEP_DIRECTION_CLOCKWISE, D2D1_ARC_SIZE_LARGE));
            sink->EndFigure(D2D1_FIGURE_END_OPEN);
            sink->Close();
            sink->Release();
        }
        rt->DrawGeometry(arc, br, strokeW, roundStroke);
        arc->Release();
    }

    // Needle pointing up-right cleanly
    rt->DrawLine(D2D1::Point2F(cx, cy + r * 0.12f), D2D1::Point2F(cx + r * 0.44f, cy - r * 0.42f), br, strokeW, roundStroke);
    rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy + r * 0.12f), strokeW * 0.85f, strokeW * 0.85f), br);
    br->Release();
}

inline void draw_agent_brand_icon(ID2D1RenderTarget* rt, ID2D1StrokeStyle* roundStroke,
                                  quota::ProviderId id, float cx, float cy, float size) {
    // Prefer real high-res official PNG brand icon (WIC Fant-scaled!)
    if (ID2D1Bitmap* bmp = g_d2d.get_brand_icon_bitmap(rt, id)) {
        float half = size * 0.54f;
        rt->DrawBitmap(bmp, D2D1::RectF(cx - half, cy - half, cx + half, cy + half),
                       1.0f, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
        bmp->Release();
        return;
    }

    // Fallback procedural vectors if icons/ folder is missing
    float r = size * 0.48f;
    if (id == quota::ProviderId::Antigravity) {
        draw_gemini_sparkle(rt, cx, cy, r, true);
    } else if (id == quota::ProviderId::Claude) {
        draw_claude_starburst(rt, roundStroke, cx, cy, r);
    } else {
        draw_openai_knot(rt, roundStroke, cx, cy, r);
    }
}

// Helper to draw any selected taskbar icon style (used on BOTH taskbar AND settings preview tiles!)
inline void draw_taskbar_style_glyph(ID2D1RenderTarget* rt, ID2D1StrokeStyle* roundStroke,
                                     float cx, float cy, float scale,
                                     int iconStyle, int accentIndex,
                                     const std::wstring& customPath,
                                     float blinkIntensity = 0.0f, bool hovered = false) {
    auto S = [&](float v) { return v * scale; };
    bool isMulti = (accentIndex == 1);
    D2D1_COLOR_F col = accent_palette(accentIndex);

    // During reset-blink, smoothly blend glow toward bright emerald pulse!
    D2D1_COLOR_F glowCol = blinkIntensity > 0.01f
        ? rgba(0x36, 0xD9, 0x86)
        : col;

    // Subtle refined halo matching user's taskbar devices (pulses gently when blinking!)
    float haloBoost = blinkIntensity * 0.18f;
    for (int i = 3; i >= 1; --i) {
        float gr = S(7.5f + i * 2.3f + blinkIntensity * 2.5f);
        float a = (hovered ? (0.09f - i * 0.020f) : (0.065f - i * 0.015f)) + haloBoost * (4 - i) * 0.25f;
        ID2D1SolidColorBrush* gb = nullptr;
        rt->CreateSolidColorBrush(D2D1::ColorF(glowCol.r, glowCol.g, glowCol.b, std::clamp(a, 0.0f, 0.45f)), &gb);
        if (gb) {
            rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), gr, gr), gb);
            gb->Release();
        }
    }

    if (iconStyle == 3 && !customPath.empty()) {
        ID2D1Bitmap* bmp = g_d2d.get_custom_icon_bitmap(rt, customPath);
        if (bmp) {
            float sz = S(18.0f);
            rt->DrawBitmap(bmp, D2D1::RectF(cx - sz * 0.5f, cy - sz * 0.5f, cx + sz * 0.5f, cy + sz * 0.5f),
                           1.0f, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
            bmp->Release();
            return;
        }
    }

    D2D1_COLOR_F activeCol = blinkIntensity > 0.35f ? rgba(0x46, 0xE6, 0x90) : col;

    if (iconStyle == 1) {
        // Gemini 4-point sparkle
        draw_gemini_sparkle(rt, cx, cy, S(8.4f), isMulti && blinkIntensity < 0.35f, activeCol);
    } else if (iconStyle == 2) {
        // 3 clean minimal bars inside rounded frame
        float box = S(15.0f);
        float bx = std::round(cx - box * 0.5f) + 0.5f;
        float by = std::round(cy - box * 0.5f) + 0.5f;
        ID2D1SolidColorBrush* pBr = nullptr;
        if (SUCCEEDED(rt->CreateSolidColorBrush(activeCol, &pBr)) && pBr) {
            rt->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(bx, by, bx + box, by + box), S(4.0f), S(4.0f)), pBr, S(1.4f));
            float ix = bx + S(3.5f), bw = S(8.0f), st = S(1.4f);
            rt->DrawLine(D2D1::Point2F(ix, by + S(4.5f)),  D2D1::Point2F(ix + bw * 0.65f, by + S(4.5f)),  pBr, st, roundStroke);
            rt->DrawLine(D2D1::Point2F(ix, by + S(7.5f)),  D2D1::Point2F(ix + bw,         by + S(7.5f)),  pBr, st, roundStroke);
            rt->DrawLine(D2D1::Point2F(ix, by + S(10.5f)), D2D1::Point2F(ix + bw * 0.80f, by + S(10.5f)), pBr, st, roundStroke);
            pBr->Release();
        }
    } else {
        // Default 0: Antigravity "View Usage" sleek speedometer gauge
        draw_usage_gauge(rt, roundStroke, cx, cy + S(0.5f), S(7.6f), activeCol, S(1.55f));
    }
}

// Render single compact taskbar icon (34x36 logical px)
inline HBITMAP render_taskbar_icon(float scale, const appcfg::AppConfig& cfg,
                                   bool hovered, float blinkIntensity, int& outW, int& outH) {
    outW = (int)std::round(34.0f * scale);
    outH = (int)std::round(36.0f * scale);

    HBITMAP hbm = create_dib32(outW, outH);
    HDC memDC = CreateCompatibleDC(nullptr);
    HGDIOBJ old = SelectObject(memDC, hbm);

    RECT rc{ 0, 0, outW, outH };
    if (g_d2d.dcTarget && SUCCEEDED(g_d2d.dcTarget->BindDC(memDC, &rc))) {
        auto* rt = g_d2d.dcTarget;
        auto* roundStroke = make_round_stroke();
        auto S = [&](float v) { return v * scale; };

        rt->BeginDraw();
        rt->SetAntialiasMode(D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
        rt->Clear(D2D1::ColorF(0, 0, 0, 1.0f / 255.0f));

        if (hovered) {
            ID2D1SolidColorBrush* hb = nullptr;
            rt->CreateSolidColorBrush(rgba(255, 255, 255, 0.10f), &hb);
            if (hb) {
                rt->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(S(1), S(1), S(33), S(35)), S(6), S(6)), hb);
                hb->Release();
            }
        }

        draw_taskbar_style_glyph(rt, roundStroke, outW * 0.5f, outH * 0.5f, scale,
                                 cfg.iconStyle, cfg.accentIndex, cfg.customIconPath, blinkIntensity, hovered);

        rt->EndDraw();
        if (roundStroke) roundStroke->Release();
    }

    SelectObject(memDC, old);
    DeleteDC(memDC);
    return hbm;
}

// ======================= ULTRA-CLEAN ANTIGRAVITY-STYLE FLYOUT =======================
inline HBITMAP render_flyout_card(
    float scale,
    const std::vector<quota::AgentQuota>& agents,
    bool showUsedPercent,
    bool refreshing,
    bool ru,
    FlyoutRenderResult& outInfo)
{
    outInfo.clickZones.clear();

    const float padShadow = 14.0f;
    const float cardW = 316.0f;
    const float padX = 16.0f;
    const float padTop = 12.0f;
    const float padBot = 12.0f;

    auto calc_row_h = [](const quota::AgentQuota& a) -> float {
        return !a.bars.empty() ? 84.0f : 48.0f;
    };

    float contentH = 26.0f; // clean Antigravity-style top header ("Лимиты" + refresh)
    for (size_t i = 0; i < agents.size(); ++i) {
        contentH += calc_row_h(agents[i]);
        if (i + 1 < agents.size()) contentH += 1.0f; // hairline divider
    }

    float cardH = padTop + contentH + padBot;
    float totalW = cardW + padShadow * 2.0f;
    float totalH = cardH + padShadow * 2.0f;

    outInfo.widthPx = (int)std::round(totalW * scale);
    outInfo.heightPx = (int)std::round(totalH * scale);

    HBITMAP hbm = create_dib32(outInfo.widthPx, outInfo.heightPx);
    HDC memDC = CreateCompatibleDC(nullptr);
    HGDIOBJ old = SelectObject(memDC, hbm);

    RECT rc{ 0, 0, outInfo.widthPx, outInfo.heightPx };
    if (g_d2d.dcTarget && SUCCEEDED(g_d2d.dcTarget->BindDC(memDC, &rc))) {
        auto* rt = g_d2d.dcTarget;
        auto* roundStroke = make_round_stroke();
        auto S = [&](float v) { return v * scale; };
        auto Snap = [&](float v) { return std::round(v * scale); };

        rt->BeginDraw();
        rt->SetAntialiasMode(D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
        rt->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
        if (g_d2d.sharpParams) rt->SetTextRenderingParams(g_d2d.sharpParams);
        rt->Clear(D2D1::ColorF(0, 0, 0, 0));

        // Subtle deep shadow
        for (int i = 5; i >= 1; --i) {
            float exp = i * 2.3f;
            ID2D1SolidColorBrush* sb = nullptr;
            rt->CreateSolidColorBrush(rgba(0, 0, 0, (24 - i * 3.5f) / 255.0f), &sb);
            if (sb) {
                rt->FillRoundedRectangle(
                    D2D1::RoundedRect(
                        D2D1::RectF(S(padShadow - exp * 0.5f), S(padShadow - exp * 0.2f + i * 1.0f),
                                    S(padShadow + cardW + exp * 0.5f), S(padShadow + cardH + exp * 0.8f + i * 1.0f)),
                        S(12.0f + i * 0.8f), S(12.0f + i * 0.8f)),
                    sb);
                sb->Release();
            }
        }

        // Pure flat Antigravity obsidian surface — NO nested inner cards!
        ID2D1SolidColorBrush* brBg      = nullptr;
        ID2D1SolidColorBrush* brBorder  = nullptr;
        ID2D1SolidColorBrush* brDiv     = nullptr;
        ID2D1SolidColorBrush* brWhite   = nullptr;
        ID2D1SolidColorBrush* brSoft    = nullptr;
        ID2D1SolidColorBrush* brMuted   = nullptr;
        ID2D1SolidColorBrush* brDim     = nullptr;
        ID2D1SolidColorBrush* brRedTxt  = nullptr;
        ID2D1SolidColorBrush* brTrack   = nullptr;
        ID2D1SolidColorBrush* brPillBd  = nullptr;

        rt->CreateSolidColorBrush(rgba(0x14, 0x14, 0x17, 1.0f), &brBg);
        rt->CreateSolidColorBrush(rgba(0x2C, 0x2C, 0x32, 1.0f), &brBorder);
        rt->CreateSolidColorBrush(rgba(0x22, 0x22, 0x28, 1.0f), &brDiv);
        rt->CreateSolidColorBrush(rgba(0xF3, 0xF4, 0xF6, 1.0f), &brWhite);
        rt->CreateSolidColorBrush(rgba(0xB4, 0xB6, 0xBE, 1.0f), &brSoft);
        rt->CreateSolidColorBrush(rgba(0x88, 0x8A, 0x94, 1.0f), &brMuted);
        rt->CreateSolidColorBrush(rgba(0x6E, 0x70, 0x7A, 1.0f), &brDim);
        rt->CreateSolidColorBrush(rgba(0xF0, 0x6A, 0x7A, 1.0f), &brRedTxt);
        rt->CreateSolidColorBrush(rgba(0x26, 0x26, 0x2D, 1.0f), &brTrack);
        rt->CreateSolidColorBrush(rgba(0x32, 0x32, 0x3A, 1.0f), &brPillBd);

        auto outerRect = D2D1::RectF(Snap(padShadow), Snap(padShadow), Snap(padShadow + cardW), Snap(padShadow + cardH));
        rt->FillRoundedRectangle(D2D1::RoundedRect(outerRect, S(12.0f), S(12.0f)), brBg);
        rt->DrawRoundedRectangle(
            D2D1::RoundedRect(D2D1::RectF(outerRect.left + 0.5f, outerRect.top + 0.5f, outerRect.right - 0.5f, outerRect.bottom - 0.5f),
                              S(12.0f), S(12.0f)),
            brBorder, 1.0f);

        // Clean Inter TTF hierarchy matching Antigravity's Model dropdown!
        auto* fHdr   = make_font(S(12.0f), DWRITE_FONT_WEIGHT_MEDIUM);
        auto* fAgent = make_font(S(13.5f), DWRITE_FONT_WEIGHT_SEMI_BOLD);
        auto* fBadge = make_font(S(10.5f), DWRITE_FONT_WEIGHT_MEDIUM, DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        auto* fLabel = make_font(S(11.5f), DWRITE_FONT_WEIGHT_REGULAR);
        auto* fPct   = make_font(S(12.0f), DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_TEXT_ALIGNMENT_TRAILING);
        auto* fReset = make_font(S(10.8f), DWRITE_FONT_WEIGHT_REGULAR);
        auto* fFresh = make_font(S(11.0f), DWRITE_FONT_WEIGHT_REGULAR, DWRITE_TEXT_ALIGNMENT_TRAILING);
        auto* fBtn   = make_font(S(11.5f), DWRITE_FONT_WEIGHT_MEDIUM, DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

        float xL = padShadow + padX;
        float xR = padShadow + cardW - padX;
        float innerW = cardW - padX * 2.0f;
        float y = padShadow + padTop;

        // Top Header (muted like Antigravity's "Model" header + subtle refresh)
        const wchar_t* hdr = ru ? L"Лимиты" : L"Limits";
        rt->DrawText(hdr, (UINT32)wcslen(hdr), fHdr,
                     D2D1::RectF(Snap(xL), Snap(y), Snap(xL + 120), Snap(y + 18)), brMuted);

        time_t latestUpd = 0;
        for (const auto& a : agents) latestUpd = std::max(latestUpd, a.updatedAt);
        std::wstring fresh = refreshing ? (ru ? L"обновление…" : L"updating…") : quota::format_freshness(latestUpd, ru);
        rt->DrawText(fresh.c_str(), (UINT32)fresh.size(), fFresh,
                     D2D1::RectF(Snap(xL + 100), Snap(y + 0.5f), Snap(xR - 22), Snap(y + 17)), brDim);

        // Minimal thin refresh icon (matching Antigravity's top-right refresh!)
        float rcx = xR - 7.0f;
        float rcy = y + 7.5f;
        float rr = 4.6f;
        ID2D1PathGeometry* arcPath = nullptr;
        if (SUCCEEDED(g_d2d.d2dFactory->CreatePathGeometry(&arcPath)) && arcPath) {
            ID2D1GeometrySink* sink = nullptr;
            if (SUCCEEDED(arcPath->Open(&sink)) && sink) {
                double a1 = -55.0 * 3.1415926535 / 180.0;
                double a2 = 225.0 * 3.1415926535 / 180.0;
                sink->BeginFigure(D2D1::Point2F(S(rcx + (float)(std::cos(a1) * rr)), S(rcy + (float)(std::sin(a1) * rr))), D2D1_FIGURE_BEGIN_HOLLOW);
                sink->AddArc(D2D1::ArcSegment(
                    D2D1::Point2F(S(rcx + (float)(std::cos(a2) * rr)), S(rcy + (float)(std::sin(a2) * rr))),
                    D2D1::SizeF(S(rr), S(rr)), 0.0f, D2D1_SWEEP_DIRECTION_CLOCKWISE, D2D1_ARC_SIZE_LARGE));
                sink->EndFigure(D2D1_FIGURE_END_OPEN);
                sink->Close();
                sink->Release();
            }
            rt->DrawGeometry(arcPath, brMuted, S(1.3f), roundStroke);
            arcPath->Release();
        }
        ID2D1PathGeometry* ahPath = nullptr;
        if (SUCCEEDED(g_d2d.d2dFactory->CreatePathGeometry(&ahPath)) && ahPath) {
            ID2D1GeometrySink* sink = nullptr;
            if (SUCCEEDED(ahPath->Open(&sink)) && sink) {
                sink->BeginFigure(D2D1::Point2F(S(rcx + rr * 0.55f), S(rcy - rr * 0.92f)), D2D1_FIGURE_BEGIN_FILLED);
                sink->AddLine(D2D1::Point2F(S(rcx + rr * 0.98f), S(rcy - rr * 0.28f)));
                sink->AddLine(D2D1::Point2F(S(rcx + rr * 0.22f), S(rcy - rr * 0.26f)));
                sink->EndFigure(D2D1_FIGURE_END_CLOSED);
                sink->Close();
                sink->Release();
            }
            rt->FillGeometry(ahPath, brMuted);
            ahPath->Release();
        }
        outInfo.clickZones.push_back({
            { (LONG)Snap(xR - 17.0f), (LONG)Snap(y - 2.0f), (LONG)Snap(xR + 2.0f), (LONG)Snap(y + 18.0f) },
            1, 0, L""
        });

        y += 26.0f;

        // Clean flat agent rows with hairline dividers (Antigravity aesthetic!)
        for (size_t i = 0; i < agents.size(); ++i) {
            const auto& a = agents[i];
            float rh = calc_row_h(a);

            if (i > 0) {
                float dy = Snap(y) + 0.5f;
                rt->DrawLine(D2D1::Point2F(Snap(xL), dy), D2D1::Point2F(Snap(xR), dy), brDiv, 1.0f);
                y += 1.0f;
            }

            if (!a.bars.empty()) {
                float hy = y + 10.0f;
                // Authentic brand icon (no neon halo!)
                draw_agent_brand_icon(rt, roundStroke, a.id, S(xL + 8.0f), S(hy + 8.5f), S(15.5f));

                rt->DrawText(a.name.c_str(), (UINT32)a.name.size(), fAgent,
                             D2D1::RectF(Snap(xL + 24.0f), Snap(hy - 0.5f), Snap(xL + 165.0f), Snap(hy + 19.0f)), brWhite);

                float nameW = measure_text_width(a.name, fAgent) / scale;
                float badgeX = xL + 24.0f + nameW + 7.0f;

                // Subtle outline pill badge just like Antigravity's `New` pill!
                if (!a.badge.empty()) {
                    float bw = (measure_text_width(a.badge, fBadge) / scale) + 12.0f;
                    auto br = D2D1::RectF(Snap(badgeX), Snap(hy + 1.0f), Snap(badgeX + bw), Snap(hy + 17.5f));
                    rt->DrawRoundedRectangle(
                        D2D1::RoundedRect(D2D1::RectF(br.left + 0.5f, br.top + 0.5f, br.right - 0.5f, br.bottom - 0.5f), S(8.0f), S(8.0f)),
                        brPillBd, 1.0f);
                    rt->DrawText(a.badge.c_str(), (UINT32)a.badge.size(), fBadge, br, brMuted);
                }

                if (a.status == quota::Status::Limited) {
                    float lw = 50.0f;
                    ID2D1SolidColorBrush* lbg = nullptr;
                    rt->CreateSolidColorBrush(rgba(0xE8, 0x58, 0x68, 0.14f), &lbg);
                    if (lbg) {
                        auto lr = D2D1::RectF(Snap(xR - lw), Snap(hy + 1.0f), Snap(xR), Snap(hy + 17.5f));
                        rt->FillRoundedRectangle(D2D1::RoundedRect(lr, S(8.0f), S(8.0f)), lbg);
                        const wchar_t* limStr = ru ? L"Лимит" : L"Limit";
                        rt->DrawText(limStr, (UINT32)wcslen(limStr), fBadge, lr, brRedTxt);
                        lbg->Release();
                    }
                }

                // Sleek 2-column bars ("5 часов" | "Неделя")
                float by = y + 36.0f;
                int cols = (int)std::min<size_t>(a.bars.size(), 2);
                float colGap = 18.0f;
                float colW = (cols == 2) ? ((innerW - colGap) * 0.5f) : innerW;

                for (int c = 0; c < cols; ++c) {
                    const auto& bar = a.bars[c];
                    float bx = xL + c * (colW + colGap);
                    double dispPct = showUsedPercent
                        ? std::clamp(100.0 - bar.remainingPct, 0.0, 100.0)
                        : bar.remainingPct;

                    wchar_t pctBuf[24]{};
                    swprintf(pctBuf, 24, L"%.0f%%", dispPct);

                    rt->DrawText(bar.label.c_str(), (UINT32)bar.label.size(), fLabel,
                                 D2D1::RectF(Snap(bx), Snap(by), Snap(bx + colW * 0.65f), Snap(by + 16.0f)), brMuted);

                    ID2D1SolidColorBrush* pctBr = (bar.remainingPct <= 5.0) ? brRedTxt : brWhite;
                    rt->DrawText(pctBuf, (UINT32)wcslen(pctBuf), fPct,
                                 D2D1::RectF(Snap(bx + colW * 0.5f), Snap(by - 0.5f), Snap(bx + colW), Snap(by + 16.0f)), pctBr);

                    // Ultra-clean 3.8px hairline progress bar
                    float barY = by + 18.5f;
                    float barH = 3.8f;
                    auto trRect = D2D1::RectF(Snap(bx), Snap(barY), Snap(bx + colW), Snap(barY + barH));
                    rt->FillRoundedRectangle(D2D1::RoundedRect(trRect, S(barH * 0.5f), S(barH * 0.5f)), brTrack);

                    double ratio = std::clamp(dispPct / 100.0, 0.0, 1.0);
                    if (ratio > 0.0) {
                        float fw = std::max(barH, (float)(colW * ratio));
                        ID2D1SolidColorBrush* fBr = nullptr;
                        rt->CreateSolidColorBrush(bar_color(bar.remainingPct), &fBr);
                        if (fBr) {
                            auto fRect = D2D1::RectF(Snap(bx), Snap(barY), Snap(bx + fw), Snap(barY + barH));
                            rt->FillRoundedRectangle(D2D1::RoundedRect(fRect, S(barH * 0.5f), S(barH * 0.5f)), fBr);
                            fBr->Release();
                        }
                    }

                    if (!bar.resetText.empty()) {
                        rt->DrawText(bar.resetText.c_str(), (UINT32)bar.resetText.size(), fReset,
                                     D2D1::RectF(Snap(bx), Snap(barY + 7.5f), Snap(bx + colW), Snap(barY + 23.0f)), brDim);
                    }
                }
            } else {
                // Clean flat setup row
                float cyMid = y + rh * 0.5f;
                draw_agent_brand_icon(rt, roundStroke, a.id, S(xL + 8.0f), S(cyMid), S(15.5f));

                float btnW = 0.0f;
                if (!a.actionLabel.empty() && !a.actionCmd.empty()) {
                    btnW = std::max(70.0f, (measure_text_width(a.actionLabel, fBtn) / scale) + 22.0f);
                    float btnH = 26.0f;
                    float btnX = xR - btnW;
                    float btnY = cyMid - btnH * 0.5f;

                    auto bRect = D2D1::RectF(Snap(btnX), Snap(btnY), Snap(btnX + btnW), Snap(btnY + btnH));
                    rt->DrawRoundedRectangle(
                        D2D1::RoundedRect(D2D1::RectF(bRect.left + 0.5f, bRect.top + 0.5f, bRect.right - 0.5f, bRect.bottom - 0.5f), S(13.0f), S(13.0f)),
                        brPillBd, 1.0f);
                    rt->DrawText(a.actionLabel.c_str(), (UINT32)a.actionLabel.size(), fBtn, bRect, brWhite);

                    outInfo.clickZones.push_back({
                        { (LONG)bRect.left, (LONG)bRect.top, (LONG)bRect.right, (LONG)bRect.bottom },
                        2, 0, a.actionCmd
                    });
                }

                float textW = innerW - 26.0f - (btnW > 0 ? (btnW + 10.0f) : 0.0f);
                rt->DrawText(a.name.c_str(), (UINT32)a.name.size(), fAgent,
                             D2D1::RectF(Snap(xL + 24.0f), Snap(y + 7.0f), Snap(xL + 24.0f + textW), Snap(y + 25.0f)), brWhite);
                if (!a.subtitle.empty()) {
                    rt->DrawText(a.subtitle.c_str(), (UINT32)a.subtitle.size(), fReset,
                                 D2D1::RectF(Snap(xL + 24.0f), Snap(y + 25.0f), Snap(xL + 24.0f + textW), Snap(y + 42.0f)), brMuted);
                }
            }

            y += rh;
        }

        rt->EndDraw();

        if (fHdr)   fHdr->Release();
        if (fAgent) fAgent->Release();
        if (fBadge) fBadge->Release();
        if (fLabel) fLabel->Release();
        if (fPct)   fPct->Release();
        if (fReset) fReset->Release();
        if (fFresh) fFresh->Release();
        if (fBtn)   fBtn->Release();

        if (brBg)     brBg->Release();
        if (brBorder) brBorder->Release();
        if (brDiv)    brDiv->Release();
        if (brWhite)  brWhite->Release();
        if (brSoft)   brSoft->Release();
        if (brMuted)  brMuted->Release();
        if (brDim)    brDim->Release();
        if (brRedTxt) brRedTxt->Release();
        if (brTrack)  brTrack->Release();
        if (brPillBd) brPillBd->Release();
        if (roundStroke) roundStroke->Release();
    }

    SelectObject(memDC, old);
    DeleteDC(memDC);
    return hbm;
}

// ======================= SLEEK RESET NOTIFICATION TOAST =======================
inline HBITMAP render_reset_toast(float scale, quota::ProviderId id, const std::wstring& title,
                                  const std::wstring& body, int& outW, int& outH) {
    const float padShadow = 12.0f;
    const float cardW = 290.0f;
    const float cardH = 56.0f;
    outW = (int)std::round((cardW + padShadow * 2.0f) * scale);
    outH = (int)std::round((cardH + padShadow * 2.0f) * scale);

    HBITMAP hbm = create_dib32(outW, outH);
    HDC memDC = CreateCompatibleDC(nullptr);
    HGDIOBJ old = SelectObject(memDC, hbm);

    RECT rc{ 0, 0, outW, outH };
    if (g_d2d.dcTarget && SUCCEEDED(g_d2d.dcTarget->BindDC(memDC, &rc))) {
        auto* rt = g_d2d.dcTarget;
        auto* roundStroke = make_round_stroke();
        auto S = [&](float v) { return v * scale; };
        auto Snap = [&](float v) { return std::round(v * scale); };

        rt->BeginDraw();
        rt->SetAntialiasMode(D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
        rt->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
        if (g_d2d.sharpParams) rt->SetTextRenderingParams(g_d2d.sharpParams);
        rt->Clear(D2D1::ColorF(0, 0, 0, 0));

        for (int i = 4; i >= 1; --i) {
            float exp = i * 2.0f;
            ID2D1SolidColorBrush* sb = nullptr;
            rt->CreateSolidColorBrush(rgba(0, 0, 0, (22 - i * 4) / 255.0f), &sb);
            if (sb) {
                rt->FillRoundedRectangle(
                    D2D1::RoundedRect(
                        D2D1::RectF(S(padShadow - exp * 0.5f), S(padShadow - exp * 0.2f + i * 0.9f),
                                    S(padShadow + cardW + exp * 0.5f), S(padShadow + cardH + exp * 0.8f + i * 0.9f)),
                        S(12.0f + i * 0.7f), S(12.0f + i * 0.7f)),
                    sb);
                sb->Release();
            }
        }

        ID2D1SolidColorBrush* brBg = nullptr;
        ID2D1SolidColorBrush* brBd = nullptr;
        ID2D1SolidColorBrush* brW  = nullptr;
        ID2D1SolidColorBrush* brM  = nullptr;
        ID2D1SolidColorBrush* brG  = nullptr;
        rt->CreateSolidColorBrush(rgba(0x14, 0x14, 0x17, 1.0f), &brBg);
        rt->CreateSolidColorBrush(rgba(0x36, 0xC9, 0x78, 0.42f), &brBd);
        rt->CreateSolidColorBrush(rgba(0xF3, 0xF4, 0xF6, 1.0f), &brW);
        rt->CreateSolidColorBrush(rgba(0x98, 0x9A, 0xA4, 1.0f), &brM);
        rt->CreateSolidColorBrush(rgba(0x36, 0xC9, 0x78, 1.0f), &brG);

        auto r = D2D1::RectF(Snap(padShadow), Snap(padShadow), Snap(padShadow + cardW), Snap(padShadow + cardH));
        rt->FillRoundedRectangle(D2D1::RoundedRect(r, S(12.0f), S(12.0f)), brBg);
        rt->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(r.left + 0.5f, r.top + 0.5f, r.right - 0.5f, r.bottom - 0.5f), S(12.0f), S(12.0f)), brBd, 1.0f);

        // Left emerald accent bar
        rt->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(Snap(padShadow + 8), Snap(padShadow + 13), Snap(padShadow + 11), Snap(padShadow + cardH - 13)), S(1.5f), S(1.5f)), brG);

        draw_agent_brand_icon(rt, roundStroke, id, S(padShadow + 28.0f), S(padShadow + cardH * 0.5f), S(18.0f));

        auto* fT = make_font(S(12.5f), DWRITE_FONT_WEIGHT_SEMI_BOLD);
        auto* fB = make_font(S(11.0f), DWRITE_FONT_WEIGHT_REGULAR);
        rt->DrawText(title.c_str(), (UINT32)title.size(), fT, D2D1::RectF(Snap(padShadow + 46), Snap(padShadow + 11), Snap(padShadow + cardW - 12), Snap(padShadow + 29)), brW);
        rt->DrawText(body.c_str(), (UINT32)body.size(), fB, D2D1::RectF(Snap(padShadow + 46), Snap(padShadow + 30), Snap(padShadow + cardW - 12), Snap(padShadow + 46)), brM);

        rt->EndDraw();

        if (fT) fT->Release();
        if (fB) fB->Release();
        if (brBg) brBg->Release();
        if (brBd) brBd->Release();
        if (brW)  brW->Release();
        if (brM)  brM->Release();
        if (brG)  brG->Release();
        if (roundStroke) roundStroke->Release();
    }

    SelectObject(memDC, old);
    DeleteDC(memDC);
    return hbm;
}

} // namespace uirender
