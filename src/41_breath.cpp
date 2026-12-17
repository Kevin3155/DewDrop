// =============================================================================
// Dewdrop — breathing face, exercise table and the breathing window
//     src/41_breath.cpp   (own translation unit; interface in src/dewdrop_api.h)
// =============================================================================

#include "dewdrop_api.h"

// ----------------------------------------------------------------------------
// 🙂 Breathing face for the breathing window (always the same size).
//    mode 0 = breathing in (mouth open), 1 = holding (mouth closed, cheeks full),
//    2 = breathing out (lips pursed). (cx, cy) = centre, R = face radius.
// ----------------------------------------------------------------------------
static void DrawBreathFace(ID2D1RenderTarget* rt, ID2D1SolidColorBrush* br, float cx, float cy, float R, int mode) {
    // soft shadow
    for (int k = 3; k >= 1; --k) {
        float o = R * 0.022f * k;
        br->SetColor(D2D1::ColorF(0, 0, 0, 0.08f));
        rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx + o, cy + o * 1.4f), R, R), br);
    }
    // face
    D2D1_GRADIENT_STOP fs[] = { {0.0f, D2D1::ColorF(1.00f, 0.90f, 0.42f, 1)}, {0.7f, D2D1::ColorF(1.00f, 0.80f, 0.25f, 1)},
                                {1.0f, D2D1::ColorF(0.93f, 0.62f, 0.12f, 1)} };
    ID2D1RadialGradientBrush* face = MakeRadial(rt, fs, 3, D2D1::Point2F(cx, cy), D2D1::Point2F(-R * 0.2f, -R * 0.25f), R, R);
    if (face) rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), R, R), face);
    SafeRelease(face);
    br->SetColor(D2D1::ColorF(0.72f, 0.42f, 0.08f, 0.9f));
    rt->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), R, R), br, std::max(1.0f, R * 0.025f));

    auto arc = [&](D2D1_POINT_2F a, D2D1_POINT_2F c, D2D1_POINT_2F e, float w, D2D1_COLOR_F col) {
        ID2D1PathGeometry* g = nullptr;
        ID2D1GeometrySink* sk = nullptr;
        if (SUCCEEDED(g_d2d->CreatePathGeometry(&g)) && SUCCEEDED(g->Open(&sk))) {
            sk->BeginFigure(a, D2D1_FIGURE_BEGIN_HOLLOW);
            sk->AddQuadraticBezier(D2D1::QuadraticBezierSegment(c, e));
            sk->EndFigure(D2D1_FIGURE_END_OPEN);
            sk->Close();
            sk->Release();
            br->SetColor(col);
            rt->DrawGeometry(g, br, w, RoundCap());
        }
        SafeRelease(g);
    };
    const D2D1_COLOR_F dark = D2D1::ColorF(0.36f, 0.20f, 0.06f, 1);

    // calm, closed eyes and soft brows
    for (int s = -1; s <= 1; s += 2) {
        float ex = cx + s * R * 0.36f, ey = cy - R * 0.12f;
        arc(D2D1::Point2F(ex - R * 0.14f, ey), D2D1::Point2F(ex, ey + R * 0.13f), D2D1::Point2F(ex + R * 0.14f, ey), R * 0.055f, dark);
        arc(D2D1::Point2F(ex - R * 0.14f, ey - R * 0.22f), D2D1::Point2F(ex, ey - R * 0.30f), D2D1::Point2F(ex + R * 0.14f, ey - R * 0.22f),
            R * 0.035f, D2D1::ColorF(0.55f, 0.32f, 0.08f, 0.6f));
    }
    // cheeks: fuller and rosier while holding the breath
    float cheek = mode == 1 ? 1.25f : 1.0f;
    br->SetColor(D2D1::ColorF(1.0f, 0.45f, 0.42f, mode == 1 ? 0.45f : 0.30f));
    for (int s = -1; s <= 1; s += 2)
        rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx + s * R * 0.55f, cy + R * 0.20f), R * 0.15f * cheek, R * 0.10f * cheek), br);
    if (mode == 1) {   // a little shine on the puffed cheeks
        br->SetColor(D2D1::ColorF(1, 1, 1, 0.35f));
        for (int s = -1; s <= 1; s += 2)
            rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx + s * R * 0.52f, cy + R * 0.14f), R * 0.05f, R * 0.03f), br);
    }

    // mouth
    D2D1_POINT_2F m = D2D1::Point2F(cx + R * 0.10f, cy + R * 0.45f);
    if (mode == 0) {            // open, drawing air in
        br->SetColor(D2D1::ColorF(0.42f, 0.12f, 0.10f, 1));
        rt->FillEllipse(D2D1::Ellipse(m, R * 0.12f, R * 0.15f), br);
        br->SetColor(D2D1::ColorF(0.90f, 0.40f, 0.42f, 1));               // tongue
        rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(m.x, m.y + R * 0.08f), R * 0.07f, R * 0.045f), br);
        br->SetColor(dark);
        rt->DrawEllipse(D2D1::Ellipse(m, R * 0.12f, R * 0.15f), br, R * 0.03f);
    } else if (mode == 1) {     // closed, holding
        arc(D2D1::Point2F(m.x - R * 0.13f, m.y), D2D1::Point2F(m.x, m.y + R * 0.035f), D2D1::Point2F(m.x + R * 0.13f, m.y), R * 0.05f, dark);
    } else {                    // pursed lips, blowing out
        br->SetColor(D2D1::ColorF(0.42f, 0.12f, 0.10f, 1));
        rt->FillEllipse(D2D1::Ellipse(m, R * 0.06f, R * 0.06f), br);
        br->SetColor(D2D1::ColorF(0.93f, 0.45f, 0.40f, 1));               // lips
        rt->DrawEllipse(D2D1::Ellipse(m, R * 0.085f, R * 0.08f), br, R * 0.055f);
        br->SetColor(dark);
        rt->DrawEllipse(D2D1::Ellipse(m, R * 0.115f, R * 0.11f), br, R * 0.022f);
    }
    // gloss
    br->SetColor(D2D1::ColorF(1, 1, 1, 0.22f));
    rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx - R * 0.42f, cy - R * 0.52f), R * 0.22f, R * 0.12f), br);
}

// A soft wisp of breath (three overlapping blobs).
static void DrawWisp(ID2D1RenderTarget* rt, ID2D1SolidColorBrush* br, float x, float y, float r, float alpha) {
    if (alpha <= 0.01f || r < 0.5f) return;
    br->SetColor(D2D1::ColorF(0.94f, 0.96f, 1.0f, alpha));
    rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(x, y), r, r * 0.8f), br);
    rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(x - r * 0.7f, y + r * 0.25f), r * 0.65f, r * 0.55f), br);
    rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(x + r * 0.6f, y + r * 0.30f), r * 0.55f, r * 0.45f), br);
}

// ----------------------------------------------------------------------------
// 🌬 Breathing exercises
// ----------------------------------------------------------------------------

const std::vector<Exercise>& Exercises() {
    static const std::vector<Exercise> ex = {
        { L"Box breathing", L"in 4 \x00B7 hold 4 \x00B7 out 4 \x00B7 hold 4",
          {{L"Breathe in", 4, 0, 1}, {L"Hold", 4, 1, 1}, {L"Breathe out", 4, 1, 0}, {L"Hold", 4, 0, 0}} },
        { L"4-7-8 relaxing breath", L"in 4 \x00B7 hold 7 \x00B7 out 8",
          {{L"Breathe in", 4, 0, 1}, {L"Hold", 7, 1, 1}, {L"Breathe out slowly", 8, 1, 0}} },
        { L"Coherent breathing", L"in 5.5 \x00B7 out 5.5",
          {{L"Breathe in", 5.5f, 0, 1}, {L"Breathe out", 5.5f, 1, 0}} },
        { L"Physiological sigh", L"in 2 \x00B7 sip in 1 \x00B7 long out 6",
          {{L"Breathe in", 2, 0, 0.75f}, {L"Sip in a little more", 1, 0.75f, 1}, {L"Long breath out", 6, 1, 0}} },
        { L"Calming breath", L"in 4 \x00B7 out 6",
          {{L"Breathe in", 4, 0, 1}, {L"Breathe out", 6, 1, 0}} },
        { L"Power breath", L"in 2 \x00B7 hold 0 \x00B7 out 1 \x00B7 hold 0",
          {{L"Breathe in", 2, 0, 1}, {L"Breathe out", 1, 1, 0}} },
    };
    return ex;
}

HWND      g_breathWnd;
Surface   g_breathSurf;
static int       g_breathEx;
static ULONGLONG g_breathStart;
static float     g_breathFill;   // smoothed fullness used for drawing

// Wisps of breath: drawn into the mouth while inhaling, blown out while exhaling.
struct Puff { float t0, vy, size; bool in; };
static std::vector<Puff> g_puffs;
static float g_lastPuffT = -1;

void StopBreathing() {
    if (!g_breathActive) return;
    g_breathActive = false;
    UpdateKeyHook();
    KillTimer(g_main, TIMER_BREATH);
    ShowWindow(g_breathWnd, SW_HIDE);
    g_breathSurf.release();
}

void StartBreathing(int idx) {
    const auto& ex = Exercises();
    if (idx < 0 || idx >= (int)ex.size()) idx = 0;
    g_breathEx = idx;
    g_breathStart = GetTickCount64();
    g_breathFill = 0;
    g_puffs.clear();
    g_lastPuffT = -1;
    g_breathActive = true;
    g_breathSurf.hwnd = g_breathWnd;
    UpdateKeyHook();                       // Space stops the exercise
    ShowWindow(g_breathWnd, SW_SHOWNOACTIVATE);
    SetTimer(g_main, TIMER_BREATH, 40, nullptr);      // 25 fps is smooth for a slow breath
}

// Clicking the panel does nothing; only Space stops the exercise.
LRESULT CALLBACK BreathProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m == WM_MOUSEACTIVATE) return MA_NOACTIVATE;
    return DefWindowProcW(h, m, w, l);
}

void RenderBreathing() {
    DewScope perfScope(L"breath");
    if (!g_breathActive) return;
    const Exercise& ex = Exercises()[g_breathEx];
    float sc = g_scale;
    int W = (int)(440 * sc), H = (int)(470 * sc);
    Surface& s = g_breathSurf;
    if (!s.ensure(W, H)) { StopBreathing(); return; }

    // Where are we in the exercise? (it repeats until Space is pressed)
    static const float PREP_SECS = 3.0f;   // "Get ready" countdown before the first breath
    float cycle = 0;
    for (const auto& p : ex.phases) cycle += p.secs + 1.0f;   // movement + the one-second "0" tick
    float t = (GetTickCount64() - g_breathStart) / 1000.0f;
    // Snappier right after a phase starts (the face changes), calm otherwise.
    {
        static int lastPhase = -1;
        static ULONGLONG fastUntil;
        static UINT ms = 40;
        int phase = (int)floorf(t / 1.0f);                       // 1 Hz bucket for the transition
        if (phase != lastPhase) { lastPhase = phase; fastUntil = GetTickCount64() + 300; }
        UINT want = GetTickCount64() < fastUntil ? 20 : 40;
        if (want != ms) { ms = want; SetTimer(g_main, TIMER_BREATH, want, nullptr); }
    }
    const wchar_t* label = L"";
    float fill = 0;
    int count = 0;                          // seconds shown: phase length ... 0
    bool exhaling = false, inhaling = false;
    if (t < PREP_SECS) {
        label = L"Get ready";
        count = (int)ceilf(PREP_SECS - t);             // 3, 2, 1 - one second each
        if (count < 1) count = 1;
    } else {
        float ct = fmodf(t - PREP_SECS, cycle);
        for (const auto& p : ex.phases) {
            float len = p.secs + 1.0f;                 // the movement, then one second on "0"
            if (ct < len) {
                exhaling = p.to < p.from;
                inhaling = p.to > p.from;
                label = p.label;
                if (ct < p.secs) {
                    float k = ct / p.secs;
                    fill = Mix(p.from, p.to, 0.5f - 0.5f * cosf(3.1415927f * k));   // ease in-out
                    // one number per second: 4, 3, 2, 1 ...
                    count = (int)ceilf(p.secs - ct);
                    if (count < 1) count = 1;
                } else {
                    fill = p.to;                       // movement finished: "0" stays for 1 second
                    count = 0;
                }
                break;
            }
            ct -= len;
        }
    }
    g_breathFill = fill;

    float cx = W / 2.0f, cy = 245 * sc;
    float rMax = 118 * sc;

    // Glow and guide ring (no panel behind them).
    s.begin();

    D2D1_GRADIENT_STOP stops[] = { {0.0f, D2D1::ColorF(1.00f, 0.95f, 0.70f, 0.22f)},
                                   {0.6f, D2D1::ColorF(0.95f, 0.85f, 0.45f, 0.08f)},
                                   {1.0f, D2D1::ColorF(0.95f, 0.85f, 0.45f, 0.0f)} };
    ID2D1GradientStopCollection* coll = nullptr;
    ID2D1RadialGradientBrush* glow = nullptr;
    if (SUCCEEDED(s.rt->CreateGradientStopCollection(stops, 3, &coll)) &&
        SUCCEEDED(s.rt->CreateRadialGradientBrush(
            D2D1::RadialGradientBrushProperties(D2D1::Point2F(cx, cy), D2D1::Point2F(0, 0), rMax * 1.15f, rMax * 1.15f),
            coll, &glow))) {
        glow->SetOpacity(0.55f + 0.45f * g_breathFill);
        s.rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), rMax * 1.15f, rMax * 1.15f), glow);
    }
    SafeRelease(glow);
    SafeRelease(coll);

    // The face stays the same size; its mouth shows what to do, and wisps of breath show the air.
    float R = rMax * 0.78f;
    DrawBreathFace(s.rt, s.br, cx, cy, R, inhaling ? 0 : (exhaling ? 2 : 1));
    float mx = cx + R * 0.10f + R * 0.16f, my = cy + R * 0.45f;   // just right of the mouth

    bool flowing = inhaling || exhaling;
    if (flowing && (g_lastPuffT < 0 || t - g_lastPuffT > 0.12f)) {
        g_puffs.push_back({t, Rand(-0.22f, 0.12f), Rand(0.8f, 1.2f), inhaling});
        g_lastPuffT = t;
    }
    if (!flowing) g_lastPuffT = -1;
    const float puffLife = 1.1f;
    for (const Puff& p : g_puffs) {
        float a = (t - p.t0) / puffLife;
        if (a < 0 || a >= 1) continue;
        // u = 0 at the mouth, 1 far out. Breathing in, wisps travel from far out into the mouth.
        float u = p.in ? 1.0f - a * a : 1.0f - (1.0f - a) * (1.0f - a);
        float px = mx + rMax * 0.95f * u, py = my + rMax * p.vy * u - rMax * 0.10f * u;
        float pr = rMax * 0.07f * p.size * (0.45f + 1.4f * u);
        float alpha = 0.60f * Clamp01(u * 3.0f) * (p.in ? Clamp01(a * 5.0f) : (1.0f - a));
        DrawWisp(s.rt, s.br, px, py, pr, alpha);
    }
    g_puffs.erase(std::remove_if(g_puffs.begin(), g_puffs.end(),
                                 [&](const Puff& p) { return t - p.t0 >= puffLife; }), g_puffs.end());

    IDWriteTextFormat* fPhase = MakeFormat(L"Segoe UI", 30 * sc, DWRITE_FONT_WEIGHT_BOLD, DWRITE_TEXT_ALIGNMENT_CENTER);
    if (fPhase) {
        wchar_t line[64];
        swprintf(line, 64, L"%ls  %d", label, count);
        DrawOutlinedText(s.rt, s.br, fPhase, line, D2D1::RectF(0, 404 * sc, (float)W, 446 * sc), 2.5f * sc);
    }
    SafeRelease(fPhase);
    if (!s.end()) return;

    RECT wa = WorkArea();
    int x = (wa.left + wa.right - W) / 2, y = (wa.top + wa.bottom - H) / 2;
    s.present(x, y);
}
