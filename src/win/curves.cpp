#include "editor_internal.hpp"

namespace magwin {
mag::Curve readCurve() {
    return {mag::Ease::SmoothBezier};
}
mag::Curve graphCurve() {
    try {
        return readCurve();
    } catch (...) {
        if (auto target = selectedTarget()) {
            auto& keys = track(*target);
            auto it = keys.upper_bound(frameIndex);
            if (it != keys.begin()) {
                return keys.curve(std::prev(it)->first);
            }
        }
        return {};
    }
}
GraphMap graphMap(const mag::Curve& curve) {
    GraphMap map;
    map.area = {float(graphView.left + 31), float(graphView.top + 28),
                float(std::max(1L, graphView.right - graphView.left - 45)),
                float(std::max(1L, graphView.bottom - graphView.top - 48))};
    for (int i = 0; i <= 100; ++i) {
        auto y = mag::easeValue(curve, i / 100.0f);
        map.low = std::min(map.low, y - 0.05f);
        map.high = std::max(map.high, y + 0.05f);
    }
    if (curve.ease == mag::Ease::Bezier) {
        map.low = std::min({map.low, curve.y1 - 0.08f, curve.y2 - 0.08f});
        map.high = std::max({map.high, curve.y1 + 0.08f, curve.y2 + 0.08f});
    }
    return map;
}
bool beginCurveDrag(POINT point) {
    auto target = selectedTarget();
    if (!target || !track(*target).contains(frameIndex)) {
        status(L"Select an authored key before dragging curve handles.");
        return false;
    }
    auto c = graphCurve();
    if (c.ease != mag::Ease::Bezier) {
        status(L"Custom Bezier has draggable segment handles. Smooth Bezier calculates tangents "
               L"from neighboring keys.");
        return false;
    }
    auto map = graphMap(c);
    const auto p1 = map.point(c.x1, c.y1), p2 = map.point(c.x2, c.y2);
    const auto d1 = std::hypot(point.x - p1.X, point.y - p1.Y),
               d2 = std::hypot(point.x - p2.X, point.y - p2.Y);
    if (std::min(d1, d2) > 14) {
        return false;
    }
    graphHandle = d1 < d2 ? 1 : 2;
    dragGraph = map;
    graphOriginal = c;
    graphChanged = false;
    SetCapture(mainWindow);
    return true;
}
void moveCurveDrag(POINT point) {
    if (!graphHandle) {
        return;
    }
    auto p = dragGraph.value(point);
    set(graphHandle == 1 ? BezierX1 : BezierX2, decimal(p.X));
    set(graphHandle == 1 ? BezierY1 : BezierY2, decimal(p.Y));
    graphChanged = true;
    repaint();
}

void setCurve() {
    const auto target = selectedTarget();
    if (!target) {
        return;
    }
    auto c = readCurve();
    auto& keys = track(*target);
    auto it = keys.upper_bound(frameIndex);
    if (it == keys.begin()) {
        status(L"Select an authored key or its outgoing segment.");
        return;
    }
    auto first = std::prev(it)->first;
    auto previous = keys.curve(first);
    if (previous.ease == c.ease && previous.direction == c.direction && previous.x1 == c.x1 &&
        previous.x2 == c.x2 && previous.y1 == c.y1 && previous.y2 == c.y2) {
        refreshInspector();
        return;
    }
    remember();
    keys.curves[first] = c;
    mag::bakeTrack(model, *target, keys);
    dirty = true;
    refreshTimeline();
    status(L"Outgoing easing saved on key " + std::to_wstring(first + 1) + L".");
}
void smoothAnimation(bool wholeClip) {
    auto target = selectedTarget();
    if (!wholeClip && !target) {
        return;
    }
    auto smooth = [](mag::KeyTrack& keys) {
        for (auto it = keys.begin(); it != keys.end(); ++it) {
            auto next = std::next(it);
            if (next != keys.end() && it->second && next->second &&
                keys.curve(it->first).ease != mag::Ease::Hold) {
                keys.curves[it->first] = {mag::Ease::SmoothBezier};
            }
        }
    };
    remember();
    if (wholeClip) {
        for (std::uint32_t i = 0; i < boneKeys.size(); ++i) {
            smooth(boneKeys[i]);
            mag::bakeTrack(model, {true, i}, boneKeys[i]);
        }
        for (std::uint32_t i = 0; i < spriteKeys.size(); ++i) {
            smooth(spriteKeys[i]);
            mag::bakeTrack(model, {false, i}, spriteKeys[i]);
        }
        for (auto& [tip, keys] : ikTracks) {
            smooth(keys);
        }
    } else {
        smooth(track(*target));
        mag::bakeTrack(model, *target, track(*target));
    }
    dirty = true;
    refreshTimeline();
    status(wholeClip ? L"Smooth Bezier applied across clip. Hold and visibility changes retained."
                     : L"Smooth Bezier applied across selected track.");
}
void cleanBakedKeys() {
    // Do not destroy the original project or its undo history.
    auto next = savedProject();
    auto removed = repairImportedKeys(next);
    if (!removed) {
        status(L"No safely removable dense baked keys found.");
        return;
    }
    remember();
    project = std::move(next);
    activateClip(project.active, true);
    dirty = true;
    status(L"Removed " + std::to_wstring(removed) +
           L" redundant baked keys across clips. Undo available.");
}
void finishCurveDrag(bool commit) {
    if (!graphHandle) {
        return;
    }
    graphHandle = 0;
    if (commit && graphChanged) {
        setCurve();
    } else {
        set(BezierX1, decimal(graphOriginal.x1));
        set(BezierY1, decimal(graphOriginal.y1));
        set(BezierX2, decimal(graphOriginal.x2));
        set(BezierY2, decimal(graphOriginal.y2));
        repaint();
    }
    graphChanged = false;
}

void drawGraph(Graphics& g) {
    auto c = graphCurve();
    const auto m = graphHandle ? dragGraph : graphMap(c);
    auto saved = g.Save();
    RectF bounds(float(graphView.left), float(graphView.top),
                 float(graphView.right - graphView.left), float(graphView.bottom - graphView.top));
    g.SetClip(bounds);
    g.SetSmoothingMode(SmoothingModeAntiAlias);
    SolidBrush bg(Color(255, 27, 31, 39)), text(Color(255, 205, 214, 227)),
        muted(Color(255, 145, 156, 173)), handle(Color(255, 249, 191, 82));
    Pen border(Color(255, 80, 93, 110)), grid(Color(255, 52, 61, 75)),
        baseline(Color(255, 99, 112, 129)), curve(Color(255, 85, 215, 232), 2.2f),
        tangent(Color(255, 249, 191, 82), 1.4f);
    tangent.SetDashStyle(DashStyleDash);
    g.FillRectangle(&bg, bounds);
    g.DrawRectangle(&border, bounds);
    FontFamily family(L"Segoe UI");
    Font font(&family, 11, FontStyleRegular, UnitPixel);
    if (c.ease == mag::Ease::SmoothBezier) {
        if (auto target = selectedTarget()) {
            auto channel = std::clamp<LRESULT>(
                SendDlgItemMessageW(mainWindow, SmoothChannel, CB_GETCURSEL, 0, 0), 0, 5);
            auto value = [&](const mag::Pose& p) {
                switch (channel) {
                case 0:
                    return p.x;
                case 1:
                    return p.y;
                case 2:
                    return p.rotation * 180 / pi;
                case 3:
                    return p.scaleX;
                case 4:
                    return p.scaleY;
                default:
                    return p.opacity;
                }
            };
            float low = std::numeric_limits<float>::infinity(), high = -low;
            for (std::size_t f = 0; f < model.frames.size(); ++f) {
                if (auto pose = mag::poseAt(model, *target, f)) {
                    auto v = value(*pose);
                    low = std::min(low, v);
                    high = std::max(high, v);
                }
            }
            if (!std::isfinite(low)) {
                low = 0;
                high = 1;
            }
            if (high - low < 0.001f) {
                low -= 0.5f;
                high += 0.5f;
            }
            GraphMap map = m;
            map.low = low;
            map.high = high;
            auto point = [&](std::size_t f, float v) {
                return map.point(float(f) / std::max<std::size_t>(1, model.frames.size() - 1), v);
            };
            g.DrawString(L"SMOOTH BEZIER / WHOLE TRACK", -1, &font,
                         PointF(bounds.X + 9, bounds.Y + 6), &text);
            for (int i = 0; i <= 4; ++i) {
                float y = low + (high - low) * i / 4;
                g.DrawLine(&grid, map.point(0, y), map.point(1, y));
            }
            std::optional<PointF> previous;
            // Sample for display only; authored and baked animation data remain intact.
            auto step = std::max<std::size_t>(1, model.frames.size() / 1000);
            for (std::size_t f = 0;; f = std::min(f + step, model.frames.size() - 1)) {
                if (auto pose = mag::poseAt(model, *target, f)) {
                    auto pt = point(f, value(*pose));
                    if (previous) {
                        g.DrawLine(&curve, *previous, pt);
                    }
                    previous = pt;
                } else {
                    previous.reset();
                }
                if (f == model.frames.size() - 1) {
                    break;
                }
            }
            for (const auto& [f, pose] : track(*target)) {
                if (pose) {
                    auto pt = point(f, value(*pose));
                    g.FillEllipse(&handle, pt.X - 3, pt.Y - 3, 6.0f, 6.0f);
                }
            }
            g.DrawString(L"1", -1, &font, PointF(map.area.X, map.area.GetBottom() + 2), &muted);
            auto end = std::to_wstring(model.frames.size());
            g.DrawString(end.c_str(), -1, &font,
                         PointF(map.area.GetRight() - 29, map.area.GetBottom() + 2), &muted);
            g.Restore(saved);
            return;
        }
    }
    g.DrawString(L"EASING  /  OUTGOING SEGMENT", -1, &font, PointF(bounds.X + 9, bounds.Y + 6),
                 &text);
    for (int i = 0; i <= 4; ++i) {
        auto a = m.point(i / 4.0f, m.low), b = m.point(i / 4.0f, m.high);
        g.DrawLine(&grid, a, b);
    }
    for (float y : {0.0f, 0.5f, 1.0f}) {
        auto a = m.point(0, y), b = m.point(1, y);
        g.DrawLine(y == 0 || y == 1 ? &baseline : &grid, a, b);
        const auto label = decimal(y);
        g.DrawString(label.c_str(), -1, &font, PointF(bounds.X + 4, a.Y - 7), &muted);
    }
    std::vector<PointF> points;
    points.reserve(129);
    for (int i = 0; i <= 128; ++i) {
        float t = i / 128.0f;
        points.push_back(m.point(t, mag::easeValue(c, t)));
    }
    g.DrawLines(&curve, points.data(), static_cast<INT>(points.size()));
    if (c.ease == mag::Ease::Bezier) {
        auto p1 = m.point(c.x1, c.y1), p2 = m.point(c.x2, c.y2);
        g.DrawLine(&tangent, m.point(0, 0), p1);
        g.DrawLine(&tangent, m.point(1, 1), p2);
        for (auto p : {p1, p2}) {
            g.FillEllipse(&handle, p.X - 5, p.Y - 5, 10.0f, 10.0f);
        }
    }
    g.DrawString(L"0%", -1, &font, PointF(m.area.X, m.area.GetBottom() + 2), &muted);
    g.DrawString(L"100%", -1, &font, PointF(m.area.GetRight() - 29, m.area.GetBottom() + 2),
                 &muted);
    g.Restore(saved);
}


} // namespace magwin
