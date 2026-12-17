// =============================================================================
// Dewdrop — Surface (layered D2D bitmap), text helpers, overlay windows, water brushes
//     src/20_d2d.cpp   (own translation unit; interface in src/dewdrop_api.h)
// =============================================================================

#include "dewdrop_api.h"

int g_surfaceGen;                  // changes identity whenever a Surface is recreated

// ----------------------------------------------------------------------------
// Text helpers
// ----------------------------------------------------------------------------
IDWriteTextFormat* MakeFormat(const wchar_t* family, float size,
                                     DWRITE_FONT_WEIGHT weight, DWRITE_TEXT_ALIGNMENT align) {
    IDWriteTextFormat* f = nullptr;
    g_dw->CreateTextFormat(family, nullptr, weight, DWRITE_FONT_STYLE_NORMAL,
                           DWRITE_FONT_STRETCH_NORMAL, size, L"en-us", &f);
    if (f) {
        f->SetTextAlignment(align);
        f->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        f->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
    }
    return f;
}

// White text with a black outline: stamp the text in black around a circle, then white on top.
void DrawOutlinedText(ID2D1RenderTarget* rt, ID2D1SolidColorBrush* br, IDWriteTextFormat* fmt,
                             const wchar_t* s, D2D1_RECT_F r, float thickness) {
    UINT32 len = (UINT32)wcslen(s);
    br->SetColor(D2D1::ColorF(0, 0, 0, 1));
    const int steps = 12;                          // 2 radii x 12 angles: smooth at 16-32 px
    for (float rad = thickness * 0.5f; rad <= thickness + 0.01f; rad += thickness * 0.5f) {
        for (int i = 0; i < steps; ++i) {
            float a = 6.2831853f * i / steps;
            float dx = cosf(a) * rad, dy = sinf(a) * rad;
            rt->DrawText(s, len, fmt, D2D1::RectF(r.left + dx, r.top + dy, r.right + dx, r.bottom + dy), br);
        }
    }
    br->SetColor(D2D1::ColorF(1, 1, 1, 1));
    rt->DrawText(s, len, fmt, r, br);
}

// ----------------------------------------------------------------------------
// Overlay windows (click-through, never activated)
// ----------------------------------------------------------------------------
LRESULT CALLBACK OverlayProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    switch (m) {
    case WM_NCHITTEST:    return HTTRANSPARENT;
    case WM_MOUSEACTIVATE: return MA_NOACTIVATE;
    }
    return DefWindowProcW(h, m, w, l);
}

HWND MakeOverlay() {
    return CreateWindowExW(WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOPMOST |
                           WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
                           L"DewdropOverlay", L"", WS_POPUP,
                           0, 0, 1, 1, nullptr, nullptr, g_inst, nullptr);
}

RECT WorkArea() {
    RECT wa;
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
    return wa;
}


static ID2D1StrokeStyle* g_roundCap;
ID2D1StrokeStyle* RoundCap() {
    if (!g_roundCap) {
        D2D1_STROKE_STYLE_PROPERTIES p = D2D1::StrokeStyleProperties(
            D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_LINE_JOIN_ROUND);
        g_d2d->CreateStrokeStyle(p, nullptr, 0, &g_roundCap);
    }
    return g_roundCap;
}

ID2D1RadialGradientBrush* MakeRadial(ID2D1RenderTarget* rt, const D2D1_GRADIENT_STOP* stops, UINT n,
                                            D2D1_POINT_2F c, D2D1_POINT_2F off, float rx, float ry) {
    ID2D1GradientStopCollection* coll = nullptr;
    ID2D1RadialGradientBrush* b = nullptr;
#ifdef WINE_PREVIEW   // Wine's Direct2D doesn't premultiply gradient stops; only used for previews.
    std::vector<D2D1_GRADIENT_STOP> pm(stops, stops + n);
    for (auto& s : pm) { s.color.r *= s.color.a; s.color.g *= s.color.a; s.color.b *= s.color.a; }
    stops = pm.data();
#endif
    if (SUCCEEDED(rt->CreateGradientStopCollection(stops, n, &coll)))
        rt->CreateRadialGradientBrush(D2D1::RadialGradientBrushProperties(c, off, rx, ry), coll, &b);
    SafeRelease(coll);
    return b;
}

// Builds a path geometry with the given drawing commands.
ID2D1PathGeometry* MakePath(const std::function<void(ID2D1GeometrySink*)>& build) {
    ID2D1PathGeometry* g = nullptr;
    ID2D1GeometrySink* sk = nullptr;
    if (FAILED(g_d2d->CreatePathGeometry(&g)) || FAILED(g->Open(&sk))) { SafeRelease(g); return nullptr; }
    build(sk);
    sk->Close();
    sk->Release();
    return g;
}


// ----------------------------------------------------------------------------
// 💧 Water drawing helpers
// ----------------------------------------------------------------------------
WaterBrushes g_water;

void ReleaseDrawCaches() {          // called on shutdown: frees the cached brush/style objects
    SafeRelease(g_roundCap);
    g_water.release();
}

void EnsureWater(Surface& s) {
    if (g_water.gen == s.gen && g_water.bead) return;
    g_water.release();
    D2D1_GRADIENT_STOP st[] = { {0.00f, D2D1::ColorF(0.54f, 0.78f, 0.98f, 0.34f)},
                                {0.55f, D2D1::ColorF(0.24f, 0.52f, 0.90f, 0.50f)},
                                {0.86f, D2D1::ColorF(0.08f, 0.27f, 0.68f, 0.90f)},
                                {1.00f, D2D1::ColorF(0.03f, 0.13f, 0.45f, 0.98f)} };
    g_water.bead = MakeRadial(s.rt, st, 4, D2D1::Point2F(0, 0), D2D1::Point2F(0, 0), 1, 1);
    g_water.gen = s.gen;
}


// 2x3 matrix product (a then b). mingw's Matrix3x2F is not a D2D1_MATRIX_3X2_F subtype,
// so compose the raw matrix ourselves.
D2D1_MATRIX_3X2_F MulM(const D2D1_MATRIX_3X2_F& a, const D2D1_MATRIX_3X2_F& b) {
    D2D1_MATRIX_3X2_F r{};
    r._11 = a._11 * b._11 + a._12 * b._21;
    r._12 = a._11 * b._12 + a._12 * b._22;
    r._21 = a._21 * b._11 + a._22 * b._21;
    r._22 = a._21 * b._12 + a._22 * b._22;
    r._31 = a._31 * b._11 + a._32 * b._21 + b._31;
    r._32 = a._31 * b._12 + a._32 * b._22 + b._32;
    return r;
}

// The falling drop: a clear teardrop with a dark rim, highlights and a caustic glow.
// (cx, bottom) = lowest point of the drop, R = radius of its round part.
void DrawFallingDrop(Surface& s, float cx, float bottom, float R, float stretch, float alpha) {
    ID2D1PathGeometry* g = nullptr;
    ID2D1GeometrySink* sk = nullptr;
    if (FAILED(g_d2d->CreatePathGeometry(&g)) || FAILED(g->Open(&sk))) { SafeRelease(g); return; }
    const float k = 0.552f * R;
    sk->BeginFigure(D2D1::Point2F(0, -2.75f * R), D2D1_FIGURE_BEGIN_FILLED);                       // tip
    sk->AddBezier(D2D1::BezierSegment(D2D1::Point2F(R * 0.22f, -2.25f * R), D2D1::Point2F(R, -1.70f * R), D2D1::Point2F(R, -R)));
    sk->AddBezier(D2D1::BezierSegment(D2D1::Point2F(R, -R + k), D2D1::Point2F(k, 0), D2D1::Point2F(0, 0)));
    sk->AddBezier(D2D1::BezierSegment(D2D1::Point2F(-k, 0), D2D1::Point2F(-R, -R + k), D2D1::Point2F(-R, -R)));
    sk->AddBezier(D2D1::BezierSegment(D2D1::Point2F(-R, -1.70f * R), D2D1::Point2F(-R * 0.22f, -2.25f * R), D2D1::Point2F(0, -2.75f * R)));
    sk->EndFigure(D2D1_FIGURE_END_CLOSED);
    sk->Close();
    SafeRelease(sk);

    D2D1_MATRIX_3X2_F keep{};                    // the caller may have scaled the card: keep it
    s.rt->GetTransform(&keep);
    D2D1_MATRIX_3X2_F m = D2D1::Matrix3x2F::Scale(1.0f / sqrtf(stretch), stretch) * D2D1::Matrix3x2F::Translation(cx, bottom);
    s.rt->SetTransform(MulM(m, keep));
    g_water.bead->SetCenter(D2D1::Point2F(0, -R * 1.05f));
    g_water.bead->SetGradientOriginOffset(D2D1::Point2F(-R * 0.15f, -R * 0.1f));
    g_water.bead->SetRadiusX(R * 1.12f);
    g_water.bead->SetRadiusY(R * 1.85f);
    g_water.bead->SetOpacity(alpha);
    s.rt->FillGeometry(g, g_water.bead);
    s.br->SetColor(D2D1::ColorF(0.05f, 0.17f, 0.46f, 0.85f * alpha));
    s.rt->DrawGeometry(g, s.br, std::max(1.0f, R * 0.07f));
    // caustic: light focused through the drop onto its lower inside
    s.br->SetColor(D2D1::ColorF(0.92f, 0.98f, 1.0f, 0.40f * alpha));
    s.rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(R * 0.16f, -R * 0.30f), R * 0.46f, R * 0.17f), s.br);
    // reflections of the light source
    s.rt->SetTransform(MulM(MulM(D2D1::Matrix3x2F::Rotation(-22, D2D1::Point2F(-R * 0.40f, -R * 1.25f)), m), keep));
    s.br->SetColor(D2D1::ColorF(1, 1, 1, 0.95f * alpha));
    s.rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(-R * 0.40f, -R * 1.25f), R * 0.15f, R * 0.36f), s.br);
    s.rt->SetTransform(MulM(m, keep));
    s.br->SetColor(D2D1::ColorF(1, 1, 1, 0.75f * alpha));
    s.rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(-R * 0.58f, -R * 0.60f), R * 0.08f, R * 0.08f), s.br);
    s.rt->SetTransform(keep);
    SafeRelease(g);
}
