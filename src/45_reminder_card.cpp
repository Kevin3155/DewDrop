// =============================================================================
// Dewdrop — drip reminder card: glass, water, falling drop, placement
//     src/45_reminder_card.cpp   (own translation unit; interface in src/dewdrop_api.h)
// =============================================================================

#include "dewdrop_api.h"

// ----------------------------------------------------------------------------
// 💧 Drip reminder
//    A drop falls into a drinking glass, the water rises a step, and it repeats
//    until the glass is full and starts again from empty. Nothing else is drawn: the window is fully transparent and
//    sits in the same spot as the glass counter card. It keeps dripping until
//    Space is pressed; Space then shows the counter card and adds one glass.
// ----------------------------------------------------------------------------
static const float CARD_W     = 150.0f;   // drawing layout, logical px (multiplied by g_scale)
static const float CARD_H     = 226.0f;
static const float CARD_S     = 0.80f;    // the reminder is drawn at this fraction of CARD_W/H
static const float GAP_SECS   = 0.26f;    // pause between drops
static const float RIPPLE_SECS = 0.62f;   // how long the ripples last
static const int   DROPS_PER_FILL = 8;    // drops it takes to fill the glass

// A tumbler: wider at the rim, tapering to a thick base.
struct GlassGeom {
    float w, h, cx;        // window and its centre
    float rimY, rimHalf;   // the rim (top edge)
    float bottomY, bottomHalf;
    float radius;          // bottom corner radius
    float fullY, emptyY;   // water surface, full and empty
};

static GlassGeom GlassLayout() {
    float sc = g_scale;
    GlassGeom g{};
    g.w = CARD_W * sc;
    g.h = CARD_H * sc;
    g.cx = g.w * 0.5f;
    g.rimY = 104 * sc;           // the glass sits a little lower in the card
    g.rimHalf = 42 * sc;
    g.bottomY = 222 * sc;
    g.bottomHalf = 34 * sc;
    g.radius = 9 * sc;
    g.fullY = 124 * sc;
    g.emptyY = g.bottomY - 8 * sc;
    return g;
}

// Half width of the glass interior at a given height.
static float GlassHalfAt(const GlassGeom& g, float y) {
    float span = g.bottomY - g.rimY;
    float t = span > 1.0f ? (g.bottomY - y) / span : 1.0f;
    if (t < 0.0f) t = 0.0f;
    if (t > 1.0f) t = 1.0f;
    return g.bottomHalf + (g.rimHalf - g.bottomHalf) * t;
}

static float GlassSurface(const GlassGeom& g, float level) {
    return g.emptyY + (g.fullY - g.emptyY) * Clamp01(level);
}

// The water: a tapering body with a waving surface, plus ripples after a drop lands.
static void DrawGlassWater(Surface& s, const GlassGeom& g, float surfaceY, float phase,
                           bool rippling, float rippleT) {
    float sc = g_scale;
    float top = surfaceY;
    float bot = g.bottomY - 2.0f * sc;
    float halfTop = GlassHalfAt(g, top) - 2.0f * sc;
    float halfBot = GlassHalfAt(g, bot) - 2.0f * sc;
    float r = g.radius * 0.75f;
    const int N = 18;

    // After a drop lands the whole surface rocks: a damped sway plus a tilt.
    float slosh = 0.0f, tilt = 0.0f;
    if (rippling && rippleT > 0.0f) {
        float env = expf(-4.2f * rippleT);
        slosh = 2.4f * sc * env * sinf(rippleT * 22.0f);
        tilt  = 0.040f * env * sinf(rippleT * 17.0f + 1.2f);
    }

    ID2D1PathGeometry* geo = nullptr;
    ID2D1GeometrySink* sk = nullptr;
    if (FAILED(g_d2d->CreatePathGeometry(&geo)) || FAILED(geo->Open(&sk))) { SafeRelease(geo); return; }

    auto wave = [&](int i) {
        float u = (float)i / N;
        float x = g.cx - halfTop + 2.0f * halfTop * u;
        float y = top + sinf(u * 6.28318f * 1.6f + phase * 5.0f) * 1.3f * sc;
        y += (u - 0.5f) * 2.0f * slosh;                 // the surface rocks side to side
        return D2D1::Point2F(x, y);
    };
    sk->BeginFigure(wave(0), D2D1_FIGURE_BEGIN_FILLED);
    for (int i = 1; i <= N; ++i) sk->AddLine(wave(i));
    sk->AddLine(D2D1::Point2F(g.cx + halfBot, bot - r));
    sk->AddQuadraticBezier(D2D1::QuadraticBezierSegment(D2D1::Point2F(g.cx + halfBot, bot),
                                                        D2D1::Point2F(g.cx + halfBot - r, bot)));
    sk->AddLine(D2D1::Point2F(g.cx - halfBot + r, bot));
    sk->AddQuadraticBezier(D2D1::QuadraticBezierSegment(D2D1::Point2F(g.cx - halfBot, bot),
                                                        D2D1::Point2F(g.cx - halfBot, bot - r)));
    sk->EndFigure(D2D1_FIGURE_END_CLOSED);
    sk->Close();
    SafeRelease(sk);

    D2D1_GRADIENT_STOP gs[] = { {0.0f, D2D1::ColorF(0.60f, 0.84f, 1.00f, 0.55f)},
                                {0.45f, D2D1::ColorF(0.26f, 0.60f, 0.93f, 0.72f)},
                                {1.0f, D2D1::ColorF(0.06f, 0.26f, 0.64f, 0.90f)} };
    ID2D1GradientStopCollection* coll = nullptr;
    ID2D1LinearGradientBrush* fill = nullptr;
    if (SUCCEEDED(s.rt->CreateGradientStopCollection(gs, 3, &coll)) &&
        SUCCEEDED(s.rt->CreateLinearGradientBrush(
            D2D1::LinearGradientBrushProperties(D2D1::Point2F(0, top), D2D1::Point2F(0, bot)),
            coll, &fill))) {
        s.rt->FillGeometry(geo, fill);
    }
    SafeRelease(fill);
    SafeRelease(coll);

    // the surface disc, so the water reads as a body and not a flat silhouette
    D2D1_MATRIX_3X2_F keep;
    s.rt->GetTransform(&keep);
    float tiltDeg = tilt * 57.29578f;
    s.rt->SetTransform(D2D1::Matrix3x2F::Rotation(tiltDeg, D2D1::Point2F(g.cx, top)) * keep);
    s.br->SetColor(D2D1::ColorF(0.78f, 0.92f, 1.0f, 0.55f));
    s.rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(g.cx, top), halfTop, halfTop * 0.13f), s.br);
    s.br->SetColor(D2D1::ColorF(0.92f, 0.98f, 1.0f, 0.85f));
    s.rt->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(g.cx, top), halfTop, halfTop * 0.13f), s.br,
                      std::max(1.0f, 1.2f * sc));

    // ripples where the drop went in
    if (rippling) {
        float t = rippleT / RIPPLE_SECS;
        if (t < 1.0f) {
            for (int k = 0; k < 2; ++k) {
                float p = t - k * 0.22f;
                if (p <= 0.0f || p >= 1.0f) continue;
                float rx = (8.0f + 26.0f * EaseOut(p)) * sc;
                s.br->SetColor(D2D1::ColorF(0.92f, 0.98f, 1.0f, (1.0f - p) * 0.75f));
                s.rt->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(g.cx, top), rx, rx * 0.16f), s.br,
                                  std::max(1.0f, 1.5f * sc * (1.0f - p)));
            }
            float p = Clamp01(rippleT / 0.18f);
            if (p < 1.0f) {
                s.br->SetColor(D2D1::ColorF(0.82f, 0.94f, 1.0f, (1.0f - p) * 0.9f));
                for (int i = -1; i <= 1; ++i) {
                    float dx = i * 8.0f * sc * p;
                    float dy = -10.0f * sc * sinf(p * 3.14159f) - 3.0f * sc;
                    s.rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(g.cx + dx, top + dy),
                                                    2.0f * sc, 2.9f * sc), s.br);
                }
            }
        }
    }
    s.rt->SetTransform(keep);
    SafeRelease(geo);
}

// The glass itself: outline, rim ellipse, highlights. Drawn over the water.
static void DrawCupGlass(Surface& s, const GlassGeom& g) {
    float sc = g_scale;
    float ln = std::max(1.0f, 1.5f * sc);
    float r = g.radius;

    ID2D1PathGeometry* geo = nullptr;
    ID2D1GeometrySink* sk = nullptr;
    if (SUCCEEDED(g_d2d->CreatePathGeometry(&geo)) && SUCCEEDED(geo->Open(&sk))) {
        sk->BeginFigure(D2D1::Point2F(g.cx - g.rimHalf, g.rimY), D2D1_FIGURE_BEGIN_HOLLOW);
        sk->AddLine(D2D1::Point2F(g.cx - g.bottomHalf, g.bottomY - r));
        sk->AddQuadraticBezier(D2D1::QuadraticBezierSegment(
            D2D1::Point2F(g.cx - g.bottomHalf, g.bottomY),
            D2D1::Point2F(g.cx - g.bottomHalf + r, g.bottomY)));
        sk->AddLine(D2D1::Point2F(g.cx + g.bottomHalf - r, g.bottomY));
        sk->AddQuadraticBezier(D2D1::QuadraticBezierSegment(
            D2D1::Point2F(g.cx + g.bottomHalf, g.bottomY),
            D2D1::Point2F(g.cx + g.bottomHalf, g.bottomY - r)));
        sk->AddLine(D2D1::Point2F(g.cx + g.rimHalf, g.rimY));
        sk->EndFigure(D2D1_FIGURE_END_OPEN);
        sk->Close();
        SafeRelease(sk);
        s.br->SetColor(D2D1::ColorF(0.82f, 0.93f, 1.0f, 0.85f));
        s.rt->DrawGeometry(geo, s.br, ln);
        s.br->SetColor(D2D1::ColorF(0.72f, 0.88f, 1.0f, 0.06f));
        s.rt->FillGeometry(geo, s.br);
        SafeRelease(geo);
    }

    // rim: an ellipse seen slightly from above
    D2D1_ELLIPSE rim = D2D1::Ellipse(D2D1::Point2F(g.cx, g.rimY), g.rimHalf, g.rimHalf * 0.14f);
    s.br->SetColor(D2D1::ColorF(0.88f, 0.96f, 1.0f, 0.22f));
    s.rt->FillEllipse(rim, s.br);
    s.br->SetColor(D2D1::ColorF(0.92f, 0.98f, 1.0f, 0.90f));
    s.rt->DrawEllipse(rim, s.br, ln);

    // highlights: a soft bright band on the left, a darker edge on the right
    s.br->SetColor(D2D1::ColorF(1, 1, 1, 0.26f));
    s.rt->FillRoundedRectangle(D2D1::RoundedRect(
        D2D1::RectF(g.cx - g.rimHalf * 0.62f, g.rimY + 12 * sc,
                    g.cx - g.rimHalf * 0.62f + 7 * sc, g.bottomY - 22 * sc), 4 * sc, 4 * sc), s.br);
    s.br->SetColor(D2D1::ColorF(1, 1, 1, 0.5f));
    s.rt->FillRoundedRectangle(D2D1::RoundedRect(
        D2D1::RectF(g.cx - g.rimHalf * 0.62f + 9 * sc, g.rimY + 16 * sc,
                    g.cx - g.rimHalf * 0.62f + 12 * sc, g.bottomY - 34 * sc), 2 * sc, 2 * sc), s.br);
    s.br->SetColor(D2D1::ColorF(0.68f, 0.85f, 1.0f, 0.14f));
    s.rt->FillRoundedRectangle(D2D1::RoundedRect(
        D2D1::RectF(g.cx + g.rimHalf * 0.52f, g.rimY + 18 * sc,
                    g.cx + g.rimHalf * 0.52f + 6 * sc, g.bottomY - 26 * sc), 3 * sc, 3 * sc), s.br);

    // graduation marks: one per drop (8 drops fill the glass), longer every second and fourth
    for (int k = 1; k <= DROPS_PER_FILL; ++k) {
        float y = GlassSurface(g, (float)k / (float)DROPS_PER_FILL);
        float outer = g.cx + GlassHalfAt(g, y) - 4 * sc;
        float len = ((k % 4) == 0 ? 11 * sc : ((k % 2) == 0 ? 8.5f * sc : 6 * sc));
        s.br->SetColor(D2D1::ColorF(0.10f, 0.25f, 0.45f, 0.35f));
        s.rt->DrawLine(D2D1::Point2F(outer - len, y), D2D1::Point2F(outer, y), s.br, ln + 1.0f * sc);
        s.br->SetColor(D2D1::ColorF(0.90f, 0.97f, 1.0f, 0.88f));
        s.rt->DrawLine(D2D1::Point2F(outer - len, y), D2D1::Point2F(outer, y), s.br, ln * 0.9f);
    }

    // the thick base
    s.br->SetColor(D2D1::ColorF(0.74f, 0.89f, 1.0f, 0.34f));
    s.rt->DrawLine(D2D1::Point2F(g.cx - g.bottomHalf + 8 * sc, g.bottomY - 8 * sc),
                   D2D1::Point2F(g.cx + g.bottomHalf - 8 * sc, g.bottomY - 8 * sc), s.br, ln);
}

// Centre a W x H card just above the notification icon (below it if the taskbar is on top).
void PlaceCardAboveTray(int W, int H, int* outX, int* outY) {
    float sc = g_scale;
    RECT wa = WorkArea();
    RECT icon{};
    int idCx, idTop, idBottom;
    if (TrayIconRect(&icon)) {                         // exact place of the notification icon
        idCx = (icon.left + icon.right) / 2;
        idTop = icon.top;
        idBottom = icon.bottom;
    } else {                                           // fallback: wherever the pointer is
        POINT pt;
        GetCursorPos(&pt);
        idCx = pt.x;
        idTop = pt.y - (int)(10 * sc);
        idBottom = pt.y + (int)(10 * sc);
    }
    int gap = (int)(2 * sc);
    int x = idCx - W / 2;                              // centred on the icon
    int y = idTop - H - gap;                           // just above it
    if (y < wa.top) y = idBottom + gap;                // taskbar on top / no room: show it below
    if (x + W > wa.right) x = wa.right - W;
    if (x < wa.left) x = wa.left;
    if (y + H > wa.bottom) y = wa.bottom - H;
    if (y < wa.top) y = wa.top;
    *outX = x;
    *outY = y;
}

// Show the reminder above the tray icon: a drop falls into the glass and it fills up.
void StartDropCard() {
    if (g_animating) return;
    GlassGeom g = GlassLayout();
    int W = (int)(g.w * CARD_S), H = (int)(g.h * CARD_S);   // smaller card, same layout
    if (!g_countSurf.ensure(W, H)) return;

    float sc = g_scale;
    g_R       = DROP_SIZE_PX * 0.20f * sc;
    g_gravity = 900.0f * sc;
    g_fillLevel = 0.0f;                                // starts empty every time
    g_prevFill = 0.0f;
    g_dropLanded = false;
    g_rippleStart = 0.0f;
    float start = g.rimY - 46.0f * sc;                 // the drop appears above the rim
    g_fallTime = sqrtf(2.0f * std::max(12.0f, GlassSurface(g, 0.0f) - start) / g_gravity);

    g_animating = true;
    g_animStart = GetTickCount64();
    UpdateKeyHook();
    PlaceCardAboveTray(W, H, &g_dropX, &g_dropY);
    SetWindowPos(g_countWnd, HWND_TOPMOST, g_dropX, g_dropY, W, H, SWP_NOACTIVATE);
    ShowWindow(g_countWnd, SW_SHOWNOACTIVATE);
    RenderDropCardFrame();                             // first frame before the window is shown
    SetTimer(g_main, TIMER_ANIM, 16, nullptr);
}

void StopDropCard() {
    if (!g_animating) return;
    g_animating = false;
    UpdateKeyHook();
    KillTimer(g_main, TIMER_ANIM);
    if (!g_countVisible) ShowWindow(g_countWnd, SW_HIDE);
}

// One frame: the drop falls, the water rises a step, ripples spread, then the next drop.
void RenderDropCardFrame() {
    DewScope perfScope(L"reminder");
    Surface& s = g_countSurf;
    if (!s.rt) { StopDropCard(); return; }
    EnsureWater(s);
    if (!g_water.bead) { StopDropCard(); return; }

    float sc = g_scale;
    GlassGeom g = GlassLayout();
    float R = g_R;
    float start = g.rimY - 46.0f * sc;

    float t = (GetTickCount64() - g_animStart) / 1000.0f;

    // the drop lands: the water rises one step, ripples start
    if (!g_dropLanded && t >= g_fallTime) {
        g_dropLanded = true;
        g_rippleStart = t;
        g_prevFill = g_fillLevel;
        g_fillLevel += 1.0f / (float)DROPS_PER_FILL;
        if (g_fillLevel > 1.0f) g_fillLevel = 1.0f;
    }
    // The fourth drop has landed: once its ripples fade, close the card and count the glass.
    if (g_dropLanded && g_fillLevel >= 0.999f && t - g_rippleStart >= RIPPLE_SECS) {
        StopDropCard();
        AddGlass();
        g_deadline = GetTickCount64() + IntervalMs();
        UpdateCounter(true);
        return;
    }
    // next drop (and an empty glass again once it is full)
    if (t >= g_fallTime + RIPPLE_SECS + GAP_SECS) {
        if (g_fillLevel >= 0.999f) { g_fillLevel = 0.0f; g_prevFill = 0.0f; }
        g_dropLanded = false;
        g_animStart = GetTickCount64();
        t = 0.0f;
        g_fallTime = sqrtf(2.0f * std::max(12.0f, GlassSurface(g, g_fillLevel) - start) / g_gravity);
    }

    // the level ramps up to its new height, with a small spring as it settles
    float shownLevel = g_fillLevel;
    if (g_dropLanded) {
        float rt = t - g_rippleStart;
        shownLevel = Mix(g_prevFill, g_fillLevel, EaseOut(Clamp01(rt / 0.22f)));
        shownLevel += 0.030f * expf(-7.0f * rt) * sinf(26.0f * rt);
    }
    // The card stays up until it is answered, so only the busy part runs at screen rate.
    {
        static UINT animMs = 16;
        float rippleAge = g_dropLanded ? (t - g_rippleStart) : 0.0f;
        bool busy = (!g_dropLanded && t < g_fallTime) || (g_dropLanded && rippleAge < RIPPLE_SECS + 0.05f);
        UINT want = busy ? 16 : 33;
        if (want != animMs) { animMs = want; SetTimer(g_main, TIMER_ANIM, want, nullptr); }
    }

    float surface = GlassSurface(g, shownLevel);

    s.begin();
    s.rt->SetTransform(D2D1::Matrix3x2F::Scale(CARD_S, CARD_S));   // draw the 150x226 layout into a smaller window

    // ---- water (behind the glass) ----
    DrawGlassWater(s, g, surface, t, g_dropLanded, t - g_rippleStart);

    // ---- the falling drop ----
    if (!g_dropLanded) {
        float y = start + 0.5f * g_gravity * t * t;
        float v = g_gravity * t;
        float stretch = 1.0f + std::min(0.22f, v / (g_gravity * 4.5f));
        for (int k = 3; k >= 1; --k)                   // faint trail above it
            DrawFallingDrop(s, g.cx, y - v * 0.010f * k, R * (1.0f - 0.07f * k), stretch * 1.04f, 0.10f / k);
        DrawFallingDrop(s, g.cx, y, R, stretch, 1.0f);
    }

    // ---- the glass, over everything ----
    DrawCupGlass(s, g);

    if (s.end()) s.present(g_dropX, g_dropY);
}
