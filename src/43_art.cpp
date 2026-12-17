// =============================================================================
// Dewdrop — cup/mug/glass geometry and the tray icon rect
//     src/43_art.cpp   (own translation unit; interface in src/dewdrop_api.h)
// =============================================================================

#include "dewdrop_api.h"

// ---- the heart stamped on the tray cup (was in 42_count) ----
static void FillHeart(ID2D1RenderTarget* rt, ID2D1SolidColorBrush* br, float cx, float cy, float w) {
    if (w < 2) return;
    float h = w * 0.95f;
    D2D1_POINT_2F bottom{cx, cy + h * 0.56f};
    ID2D1PathGeometry* g = MakePath([&](ID2D1GeometrySink* sk) {
        sk->BeginFigure(bottom, D2D1_FIGURE_BEGIN_FILLED);
        sk->AddBezier(D2D1::BezierSegment(D2D1::Point2F(cx + w * 0.66f, cy + h * 0.06f),
                                          D2D1::Point2F(cx + w * 0.44f, cy - h * 0.56f),
                                          D2D1::Point2F(cx, cy - h * 0.16f)));
        sk->AddBezier(D2D1::BezierSegment(D2D1::Point2F(cx - w * 0.44f, cy - h * 0.56f),
                                          D2D1::Point2F(cx - w * 0.66f, cy + h * 0.06f),
                                          bottom));
        sk->EndFigure(D2D1_FIGURE_END_CLOSED);
    });
    if (!g) return;
    br->SetColor(D2D1::ColorF(0.86f, 0.09f, 0.20f, 1.0f));
    rt->FillGeometry(g, br);
    br->SetColor(D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.45f));
    rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx - w * 0.22f, cy - h * 0.14f), w * 0.09f, h * 0.11f), br);
    SafeRelease(g);
}

// ---- cup geometry shared by the fill and the outline ----
struct CupBox {
    float cx;
    float rimY, baseY, saucerY;
    float tw, bw;          // half width at the rim / at the base
    float srx, sry;        // saucer
    float hx, hy, hrx, hry;  // handle loop
};

static CupBox CupGeometry(float x, float y, float w, float h) {
    CupBox c{};
    c.cx = x + w * 0.50f;
    c.rimY = y + h * 0.34f;
    c.baseY = y + h * 0.76f;
    c.saucerY = y + h * 0.85f;
    c.tw = w * 0.30f;
    c.bw = w * 0.17f;
    c.srx = w * 0.39f;
    c.sry = h * 0.055f;
    c.hx = c.cx + c.tw * 1.04f;
    c.hy = c.rimY + h * 0.13f;
    c.hrx = w * 0.105f;
    c.hry = h * 0.115f;
    return c;
}

// The bowl: rim, two curved sides, rounded bottom.
static ID2D1PathGeometry* CupBowlPath(const CupBox& c, float h) {
    return MakePath([&](ID2D1GeometrySink* sk) {
        sk->BeginFigure(D2D1::Point2F(c.cx - c.tw, c.rimY), D2D1_FIGURE_BEGIN_FILLED);
        sk->AddBezier(D2D1::BezierSegment(D2D1::Point2F(c.cx - c.tw * 0.94f, c.rimY + h * 0.26f),
                                          D2D1::Point2F(c.cx - c.bw * 1.25f, c.baseY - h * 0.09f),
                                          D2D1::Point2F(c.cx - c.bw, c.baseY)));
        sk->AddQuadraticBezier(D2D1::QuadraticBezierSegment(
            D2D1::Point2F(c.cx, c.baseY + h * 0.055f), D2D1::Point2F(c.cx + c.bw, c.baseY)));
        sk->AddBezier(D2D1::BezierSegment(D2D1::Point2F(c.cx + c.bw * 1.25f, c.baseY - h * 0.09f),
                                          D2D1::Point2F(c.cx + c.tw * 0.94f, c.rimY + h * 0.26f),
                                          D2D1::Point2F(c.cx + c.tw, c.rimY)));
        sk->EndFigure(D2D1_FIGURE_END_CLOSED);
    });
}

// A white coffee cup on a saucer, with a red heart on the front.
// fill 0..1 = how much water is inside (when showWater is set).
void DrawMugShape(ID2D1RenderTarget* rt, ID2D1SolidColorBrush* br,
                         float x, float y, float w, float h, float fill, bool showWater,
                         bool withSaucer, bool withHeart) {
    if (w < 5 || h < 5) return;
    float lineW = std::max(1.0f, w * 0.045f);
    CupBox c = CupGeometry(x, y, w, h);

    // ---- saucer (optional: without it the cup can be drawn bigger) ----
    if (withSaucer) {
        br->SetColor(D2D1::ColorF(0.97f, 0.97f, 0.99f, 1));
        rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(c.cx, c.saucerY), c.srx, c.sry), br);
        br->SetColor(D2D1::ColorF(0.78f, 0.81f, 0.87f, 1));
        rt->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(c.cx, c.saucerY - c.sry * 0.30f),
                                      c.srx * 0.74f, c.sry * 0.52f), br, lineW * 0.7f);
    }

    // ---- handle loop (behind the bowl) ----
    br->SetColor(D2D1::ColorF(0.30f, 0.34f, 0.40f, 0.95f));          // dark edge of the handle
    rt->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(c.hx, c.hy), c.hrx, c.hry), br, lineW * 3.2f);
    br->SetColor(D2D1::ColorF(0.98f, 0.98f, 0.99f, 1));              // white body of the handle
    rt->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(c.hx, c.hy), c.hrx, c.hry), br, lineW * 2.2f);
    br->SetColor(D2D1::ColorF(0.80f, 0.83f, 0.88f, 1));              // shaded inside
    rt->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(c.hx, c.hy), c.hrx - lineW * 0.9f, c.hry - lineW * 0.9f),
                    br, lineW * 0.6f);

    // ---- the bowl ----
    ID2D1PathGeometry* bowl = CupBowlPath(c, h);
    if (!bowl) return;

    br->SetColor(D2D1::ColorF(0.99f, 0.99f, 1.0f, 1));               // white porcelain
    rt->FillGeometry(bowl, br);

    ID2D1Layer* clip = nullptr;
    if (SUCCEEDED(rt->CreateLayer(&clip))) {
        rt->PushLayer(D2D1::LayerParameters(D2D1::InfiniteRect(), bowl), clip);
        // water
        if (showWater && fill > 0.002f) {
            float wy = c.baseY - (c.baseY - c.rimY) * Clamp01(fill);
            br->SetColor(D2D1::ColorF(0.28f, 0.60f, 0.95f, 0.95f));
            rt->FillRectangle(D2D1::RectF(x - 4, wy, x + w + 4, c.baseY + h * 0.08f), br);
            br->SetColor(D2D1::ColorF(0.86f, 0.95f, 1.0f, 0.95f));
            rt->DrawLine(D2D1::Point2F(c.cx - c.tw, wy), D2D1::Point2F(c.cx + c.tw, wy), br, lineW * 1.1f);
        }
        // shading on the right, reflection on the left
        br->SetColor(D2D1::ColorF(0.80f, 0.83f, 0.89f, 0.45f));
        rt->FillRoundedRectangle(D2D1::RoundedRect(
            D2D1::RectF(c.cx + c.tw * 0.62f, c.rimY, c.cx + c.tw * 1.2f, c.baseY + h * 0.06f),
            w * 0.05f, w * 0.05f), br);
        br->SetColor(D2D1::ColorF(1, 1, 1, 0.9f));
        rt->FillRoundedRectangle(D2D1::RoundedRect(
            D2D1::RectF(c.cx - c.tw * 0.72f, c.rimY + h * 0.05f,
                        c.cx - c.tw * 0.60f, c.baseY - h * 0.10f), w * 0.02f, w * 0.02f), br);
        rt->PopLayer();
    }
    SafeRelease(clip);

    // ---- the red heart printed on the front (not on the tiny tray icon) ----
    if (withHeart) FillHeart(rt, br, c.cx, c.rimY + (c.baseY - c.rimY) * 0.44f, c.tw * 0.80f);

    // ---- rim ----
    br->SetColor(D2D1::ColorF(0.94f, 0.95f, 0.97f, 1));
    rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(c.cx, c.rimY), c.tw, h * 0.055f), br);
    br->SetColor(D2D1::ColorF(1, 1, 1, 0.85f));
    rt->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(c.cx, c.rimY), c.tw, h * 0.055f), br,
                    std::max(1.0f, lineW * 0.8f));

    // ---- soft outer edge ----
    br->SetColor(D2D1::ColorF(0.88f, 0.90f, 0.94f, 0.95f));
    rt->DrawGeometry(bowl, br, lineW);
    SafeRelease(bowl);
}

// A dark outline around the cup and saucer, so the pale shape reads on light backgrounds.
void DrawMugOutline(ID2D1RenderTarget* rt, ID2D1SolidColorBrush* br,
                           float x, float y, float w, float h, D2D1_COLOR_F col, float wmul,
                           bool withSaucer) {
    float lineW = std::max(1.0f, w * 0.030f * wmul);
    CupBox c = CupGeometry(x, y, w, h);
    br->SetColor(col);
    ID2D1PathGeometry* bowl = CupBowlPath(c, h);
    if (bowl) {
        rt->DrawGeometry(bowl, br, lineW);
        SafeRelease(bowl);
    }
    if (withSaucer)
        rt->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(c.cx, c.saucerY), c.srx, c.sry), br, lineW * 0.9f);
}

void DrawGlass(Surface& s, float x, float y, float w, float h, float fill) {
    DrawMugShape(s.rt, s.br, x, y, w, h, fill, true);
}

// Where the taskbar drew our notification icon (Windows 7+). Falls back to the cursor.
bool TrayIconRect(RECT* out) {
    typedef HRESULT(WINAPI * Fn)(const NOTIFYICONIDENTIFIER*, RECT*);
    static Fn fn = []() -> Fn {
        HMODULE h = GetModuleHandleW(L"shell32.dll");
        return h ? (Fn)GetProcAddress(h, "Shell_NotifyIconGetRect") : nullptr;
    }();
    if (!fn) return false;
    NOTIFYICONIDENTIFIER id{};
    id.cbSize = sizeof(id);
    id.hWnd = g_main;
    id.uID = 1;                                   // the guid is left empty: match hWnd + uID
    RECT r{};
    if (FAILED(fn(&id, &r)) || IsRectEmpty(&r)) return false;
    *out = r;
    return true;
}
