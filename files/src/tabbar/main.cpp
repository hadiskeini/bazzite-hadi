#define WLR_USE_UNSTABLE

#include <hyprland/src/plugins/PluginAPI.hpp>
#include <hyprland/src/Compositor.hpp>
#include <hyprland/src/desktop/view/window/Window.hpp>
#include <hyprland/src/desktop/view/window/WindowPresentation.hpp>
#include <hyprland/src/desktop/view/window/WindowGroupMembership.hpp>
#include <hyprland/src/desktop/view/Group.hpp>
#include <hyprland/src/desktop/state/FocusState.hpp>
#include <hyprland/src/desktop/state/WindowState.hpp>
#include <hyprland/src/desktop/state/ViewState.hpp>
#include <hyprland/src/desktop/rule/windowRule/WindowRuleApplicator.hpp>
#include <hyprland/src/config/ConfigValue.hpp>
#include <hyprland/src/config/shared/complex/CornersData.hpp>
#include <hyprland/src/config/values/types/BoolValue.hpp>
#include <hyprland/src/config/values/types/ColorValue.hpp>
#include <hyprland/src/config/values/types/FloatValue.hpp>
#include <hyprland/src/render/Renderer.hpp>
#include <hyprland/src/render/pass/PassElement.hpp>
#include <hyprland/src/render/pass/RectPassElement.hpp>
#include <hyprland/src/render/decorations/IHyprWindowDecoration.hpp>
#include <hyprland/src/render/decorations/DecorationPositioner.hpp>
#include <hyprland/src/render/decorations/AnimatedDecorationGradient.hpp>
#include <hyprland/src/managers/input/InputManager.hpp>
#include <hyprland/src/event/EventBus.hpp>
#include <hyprland/src/managers/eventLoop/EventLoopManager.hpp>
#include <hyprland/src/layout/LayoutManager.hpp>
#include <hyprland/src/layout/supplementary/DragController.hpp>
#include <hyprland/src/layout/target/WindowTarget.hpp>
#include <hyprland/src/layout/target/WindowGroupTarget.hpp>
#include <hyprland/src/state/MonitorState.hpp>
#include <hyprland/src/workspace/HLWorkspace.hpp>
#include <hyprland/src/output/Monitor.hpp>
#include <hyprland/src/managers/fullscreen/FullscreenController.hpp>
#include <hyprland/src/ipc/s1/S1.hpp>
#include <linux/input-event-codes.h>

extern "C" {
#include <lua.h>
#include <lauxlib.h>
}

#include <cmath>
#include <cstdlib>
#include <format>
#include <optional>
#include <sstream>
#include <unordered_map>

using namespace Render;
using Desktop::Types::PRIORITY_SET_PROP;

inline HANDLE PHANDLE = nullptr;

// The drag controller names this class as a friend (a Hyprland test); the plugin uses it to pick a window up at once.
class CMonitorWindowTransactionTest {
  public:
    static void pickUp(Layout::Supplementary::CDragStateController& drag) {
        if (drag.m_dragThresholdReached)
            return;
        drag.m_dragThresholdReached = true;
        drag.updateDragWindow();
    }
};

namespace {
    struct {
        SP<Config::Values::CBoolValue>  enabled;
        SP<Config::Values::CColorValue> accent;
        SP<Config::Values::CFloatValue> tiledShadow, tiledShadowAlpha;
    } g_config;

    CHyprColor color(const SP<Config::Values::CColorValue>& v) {
        return CHyprColor{sc<uint64_t>(v->value())};
    }

    Math::SCornerRadii globalRounding() {
        static auto PROUNDING = CConfigValue<Config::IComplexConfigValue>("decoration:rounding");
        return Math::SCornerRadii{*sc<Config::CCornersData*>(PROUNDING.ptr())};
    }

    void damageAll() {
        for (const auto& m : State::monitorState()->monitors())
            g_pHyprRenderer->damageMonitor(m);
    }

    // The plugin sets this prop itself; its own shadow follows the user's rules only.
    template <typename T>
    Desktop::Types::COverridableVar<T> withoutOwnProp(const Desktop::Types::COverridableVar<T>& var) {
        auto copy = var;
        copy.unset(PRIORITY_SET_PROP);
        return copy;
    }

    class CTabShadow : public IHyprWindowDecoration {
      public:
        explicit CTabShadow(PHLWINDOW window) : IHyprWindowDecoration(window), m_owner(window) {}

        SDecorationPositioningInfo getPositioningInfo() override;
        void                       onPositioningReply(const SDecorationPositioningReply&) override {
            updateWindow(m_owner.lock());
        }
        void            draw(CRenderContext& ctx, PHLMONITOR mon, float const& a, const SWindowRenderPresentation& pres) override;
        eDecorationType getDecorationType() override {
            return DECORATION_CUSTOM;
        }
        void             updateWindow(PHLWINDOW) override;
        void             damageEntire() override;
        eDecorationLayer getDecorationLayer() override {
            return DECORATION_LAYER_BOTTOM;
        }
        uint64_t getDecorationFlags() override {
            return DECORATION_NON_SOLID;
        }
        std::string getDisplayName() override {
            return "tabbar shadow";
        }
        void initializeAnimations() override {
            m_gradient.initializeAnimations(m_owner.lock(), self(), "fadeShadow", "shadowangle");
        }
        void updateState() override;
        void onWindowMap() override {
            m_gradient.onWindowMap();
        }
        void onWindowFocus() override {
            m_gradient.onWindowFocus();
        }

        void render(CRenderContext& ctx, PHLMONITOR mon, float a, const SWindowRenderPresentation& pres);

      private:
        bool                        canRender() const;

        PHLWINDOWREF                m_owner;
        CAnimatedDecorationGradient m_gradient;
        SBoxExtents                 m_extents, m_reportedExtents;
        Vector2D                    m_lastPos, m_lastSize;
        CBox                        m_lastBoxWithDecos;
    };

    // Hyprland's shadow element calls back only into its own decoration, so the shadow has its own element.
    class CTabShadowPass : public IPassElement {
      public:
        CTabShadowPass(WP<CTabShadow> deco, float a, const SWindowRenderPresentation& pres) : m_deco(deco), m_a(a), m_pres(pres) {}

        std::vector<UP<IPassElement>> draw(CRenderContext& ctx) override {
            if (const auto deco = m_deco.lock())
                deco->render(ctx, ctx.m_data.pMonitor.lock(), m_a, m_pres);
            return {};
        }
        bool needsLiveBlur(CRenderContext&) override {
            return false;
        }
        bool needsPrecomputeBlur(CRenderContext&) override {
            return false;
        }
        const char* passName() override {
            return "CTabShadowPass";
        }
        ePassElementType type() override {
            return EK_CUSTOM;
        }

      private:
        WP<CTabShadow>            m_deco;
        float                     m_a;
        SWindowRenderPresentation m_pres;
    };

    SDecorationPositioningInfo CTabShadow::getPositioningInfo() {
        SDecorationPositioningInfo info;
        info.policy         = DECORATION_POSITION_ABSOLUTE;
        info.desiredExtents = m_extents;
        info.edges          = DECORATION_EDGE_BOTTOM | DECORATION_EDGE_LEFT | DECORATION_EDGE_RIGHT | DECORATION_EDGE_TOP;
        m_reportedExtents   = m_extents;
        return info;
    }

    void CTabShadow::updateWindow(PHLWINDOW) {
        const auto w = m_owner.lock();
        if (!w)
            return;
        m_lastPos          = w->position(Desktop::View::IGeometric::GEOMETRIC_CURRENT);
        m_lastSize         = w->size(Desktop::View::IGeometric::GEOMETRIC_CURRENT);
        m_lastBoxWithDecos = g_pDecorationPositioner->getBoxWithIncludedDecos(w);
    }

    void CTabShadow::updateState() {
        static auto PSHADOWCOL         = CConfigValue<Config::IComplexConfigValue>("decoration:shadow:color");
        static auto PSHADOWCOLINACTIVE = CConfigValue<Config::IComplexConfigValue>("decoration:shadow:color_inactive");

        const auto  w = m_owner.lock();
        if (!w)
            return;
        const auto traits = w->backend().traits();
        if (traits.overrideRedirect || traits.suggestsNoBorder) {
            m_gradient.setTarget(Config::CGradientValueData{CHyprColor(0, 0, 0, 0)}, false);
            return;
        }
        auto* const active   = sc<Config::CGradientValueData*>(PSHADOWCOL.ptr());
        auto* const inactive = sc<Config::CGradientValueData*>(PSHADOWCOLINACTIVE.ptr());
        if (w == Desktop::focusState()->window())
            m_gradient.setTarget(*active);
        else
            m_gradient.setTarget(PSHADOWCOLINACTIVE.setByUser() ? *inactive : *active);
    }

    bool CTabShadow::canRender() const {
        static auto PSHADOWS = CConfigValue<Config::BOOL>("decoration:shadow:enabled");
        const auto  w        = m_owner.lock();
        if (!*PSHADOWS || !g_config.enabled->value() || !validMapped(w))
            return false;

        const auto hasAlpha = [](const Config::CGradientValueData& g) { return std::ranges::any_of(g.m_colors, [](const auto& c) { return c.a > 0.001F; }); };
        const auto gradient = m_gradient.renderState();
        if (!hasAlpha(gradient.current) && !(gradient.transitioning && hasAlpha(gradient.previous)))
            return false;

        return w->m_ruleApplicator->decorate().valueOrDefault() && !withoutOwnProp(w->m_ruleApplicator->noShadow()).valueOr(false);
    }

    void CTabShadow::draw(CRenderContext& ctx, PHLMONITOR, float const& a, const SWindowRenderPresentation& pres) {
        const auto self = dynamicPointerCast<CTabShadow>(this->self());
        if (self)
            g_pHyprRenderer->addPassElement(ctx, makeUnique<CTabShadowPass>(self, a, pres));
    }

    // Hyprland's shadow, but smaller and lighter on tiled windows: they lie closer to the wallpaper than floating ones.
    void CTabShadow::render(CRenderContext& ctx, PHLMONITOR mon, float a, const SWindowRenderPresentation& pres) {
        static auto PRANGE  = CConfigValue<Config::INTEGER>("decoration:shadow:range");
        static auto PSCALE  = CConfigValue<Config::FLOAT>("decoration:shadow:scale");
        static auto POFFSET = CConfigValue<Config::VEC2>("decoration:shadow:offset");
        static auto PSHARP  = CConfigValue<Config::BOOL>("decoration:shadow:sharp");

        const auto  w = m_owner.lock();
        if (!mon || !w || !canRender())
            return;

        const bool  tiled  = !w->isFloating();
        const float factor = tiled ? std::clamp(g_config.tiledShadow->value(), 0.F, 1.F) : 1.F;
        if (tiled)
            a *= std::clamp(g_config.tiledShadowAlpha->value(), 0.F, 1.F);

        const auto border     = w->presentation().borderSize();
        const auto base       = Math::SCornerRadii{w->presentation().rounding()};
        const auto power      = w->presentation().roundingPower();
        const auto correction = border * (M_SQRT2 - 1) * std::max(2.0 - power, 0.0);
        const auto rounding   = base.expanded(border - correction);

        CBox fullBox = m_lastBoxWithDecos;
        fullBox.translate(-mon->m_position + pres.workspaceOffset);
        fullBox.x -= *PRANGE;
        fullBox.y -= *PRANGE;
        fullBox.w += 2 * *PRANGE;
        fullBox.h += 2 * *PRANGE;
        fullBox.scaleFromCenter(std::clamp(*PSCALE, 0.F, 1.F)).translate({(*POFFSET).x, (*POFFSET).y});

        updateWindow(w);
        m_lastPos += pres.workspaceOffset;
        m_extents = {
            .topLeft     = {m_lastPos.x - fullBox.x - mon->m_position.x + 2, m_lastPos.y - fullBox.y - mon->m_position.y + 2},
            .bottomRight = {fullBox.x + fullBox.width + mon->m_position.x - m_lastPos.x - m_lastSize.x + 2,
                            fullBox.y + fullBox.height + mon->m_position.y - m_lastPos.y - m_lastSize.y + 2},
        };

        fullBox.translate(pres.floatingOffset);
        if (fullBox.width < 1 || fullBox.height < 1)
            return;
        fullBox.scale(mon->m_scale).round();

        int range = *PRANGE;
        if (factor < 1.F) {
            const double   shrink = (1.0 - factor) * mon->m_scale;
            const double   inset  = *PRANGE * std::clamp(*PSCALE, 0.F, 1.F) * shrink;
            const Vector2D center = fullBox.middle() - Vector2D{(*POFFSET).x, (*POFFSET).y} * shrink;
            const Vector2D size   = fullBox.size() - Vector2D{inset, inset} * 2;
            if (size.x >= 1 && size.y >= 1) {
                fullBox = CBox{center - size / 2, size}.round();
                range   = std::max(1, (int)std::round(range * factor));
            }
        }

        ctx.m_data.currentWindow = w;
        g_pHyprRenderer->disableScissor();
        g_pHyprRenderer->blend(true);

        const auto gradient = m_gradient.renderState();
        const auto round    = rounding * mon->m_scale;
        if (*PSHARP) {
            const auto& from = gradient.transitioning ? gradient.previous : gradient.current;
            CHyprColor  flat = from.m_colors.empty() ? CHyprColor(0, 0, 0, 0) : from.m_colors[0];
            if (gradient.transitioning && !gradient.current.m_colors.empty()) {
                const auto to = gradient.current.m_colors[0];
                const auto t  = gradient.progress;
                flat          = CHyprColor(flat.r + (to.r - flat.r) * t, flat.g + (to.g - flat.g) * t, flat.b + (to.b - flat.b) * t, flat.a + (to.a - flat.a) * t);
            }
            flat.a *= a;
            g_pHyprRenderer->draw(ctx, CRectPassElement::SRectData{.box = fullBox, .color = flat, .round = round, .roundingPower = power}, fullBox);
        } else if (gradient.transitioning)
            g_pHyprRenderer->drawShadow(ctx, fullBox, round, power, range * mon->m_scale, gradient.previous, gradient.current, gradient.progress, a, pres);
        else
            g_pHyprRenderer->drawShadow(ctx, fullBox, round, power, range * mon->m_scale, gradient.current, a, pres);

        if (m_extents != m_reportedExtents)
            g_pDecorationPositioner->repositionDeco(this);
        ctx.m_data.currentWindow.reset();
    }

    void CTabShadow::damageEntire() {
        static auto PSHADOWS = CConfigValue<Config::BOOL>("decoration:shadow:enabled");
        const auto  w        = m_owner.lock();
        if (!*PSHADOWS || !w)
            return;

        const auto pos  = w->position(Desktop::View::IGeometric::GEOMETRIC_CURRENT);
        const auto size = w->size(Desktop::View::IGeometric::GEOMETRIC_CURRENT);
        CBox       box  = {pos.x - m_extents.topLeft.x, pos.y - m_extents.topLeft.y, size.x + m_extents.topLeft.x + m_extents.bottomRight.x,
                           size.y + m_extents.topLeft.y + m_extents.bottomRight.y};

        const auto workspace = w->presentation().workspace();
        if (workspace && workspace->m_renderOffset->isBeingAnimated() && !(w->m_state & Desktop::View::WINDOW_STATE_PINNED))
            box.translate(workspace->m_renderOffset->value());
        box.translate(w->presentation().floatingOffset());

        CRegion region(box);
        for (const auto& m : State::monitorState()->monitors())
            if (!g_pHyprRenderer->shouldRenderWindow(w, m))
                region.subtract(CRegion({m->m_position, m->m_size}));
        g_pHyprRenderer->damageRegion(region);
    }

    std::unordered_map<Desktop::View::CWindow*, WP<CTabShadow>> g_shadows;
    // The windows whose Hyprland shadow the plugin turned off: its own shadow replaces it.
    std::unordered_map<Desktop::View::CWindow*, PHLWINDOWREF> g_applied;

    void attach(const PHLWINDOW& w) {
        if (!validMapped(w) || g_shadows.contains(w.get()))
            return;
        auto shadow        = makeShared<CTabShadow>(w);
        g_shadows[w.get()] = shadow;
        HyprlandAPI::addWindowDecoration(PHANDLE, w, std::move(shadow));
    }

    void setOwnShadow(const PHLWINDOW& w, bool own) {
        if (own)
            w->m_ruleApplicator->noShadow().set(true, PRIORITY_SET_PROP);
        else
            w->m_ruleApplicator->noShadow().unset(PRIORITY_SET_PROP);
    }

    void syncWindows() {
        const bool enabled = g_config.enabled->value();
        std::erase_if(g_applied, [](const auto& entry) { return !entry.second; });
        for (const auto& w : Desktop::windowState()->windows()) {
            if (!w->mapped())
                continue;
            attach(w);
            if (enabled == g_applied.contains(w.get()))
                continue;
            setOwnShadow(w, enabled);
            if (enabled)
                g_applied[w.get()] = w;
            else
                g_applied.erase(w.get());
        }
    }

    void forgetWindow(Desktop::View::CWindow* w) {
        g_applied.erase(w);
        g_shadows.erase(w);
    }

    enum eZone : uint8_t {
        ZONE_NONE,
        ZONE_CENTER,
        ZONE_TOP,
        ZONE_BOTTOM,
        ZONE_LEFT,
        ZONE_RIGHT,
    };

    struct SDrop {
        PHLWINDOW  target;
        eZone      zone = ZONE_NONE;
        PHLMONITOR monitor;
    };

    bool showsTile(const PHLWINDOW& w) {
        return w->mapped() && !w->isHidden() && !w->isFloating() && w->m_workspace && w->m_workspace->visible() &&
            (!w->grouping().group() || w->grouping().group()->current() == w);
    }

    CBox tileBox(const PHLWINDOW& w) {
        return {w->position(Desktop::View::IGeometric::GEOMETRIC_CURRENT), w->size(Desktop::View::IGeometric::GEOMETRIC_CURRENT)};
    }

    bool inLeftHalf(const CBox& box, const PHLMONITOR& mon) {
        return box.x + box.w / 2 < mon->logicalBox().middle().x;
    }

    // The tile below the point: the middle joins it as a tab, the top and bottom quarter split it, and the fifth at
    // the screen edge (left of a left tile, right of a right one) moves the window to that half. On an empty half,
    // the window becomes the tile of that half.
    SDrop dropAt(const Vector2D& pos, const PHLWINDOW& except) {
        for (const auto& w : Desktop::windowState()->windows()) {
            if (w == except || !showsTile(w))
                continue;
            const auto win = tileBox(w);
            const auto mon = w->m_monitor.lock();
            if (!mon)
                continue;
            const bool left = inLeftHalf(win, mon);
            // The gap between a tile and the screen edge is its edge zone: Hyprland's own drop counts it as the tile.
            const auto screen = mon->logicalBox();
            if (pos.y >= win.y && pos.y < win.y + win.h) {
                if (left && pos.x < win.x && pos.x >= screen.x)
                    return {w, ZONE_LEFT, mon};
                if (!left && pos.x >= win.x + win.w && pos.x < screen.x + screen.w)
                    return {w, ZONE_RIGHT, mon};
            }
            if (!win.containsPoint(pos))
                continue;
            if (left && pos.x < win.x + win.w / 5)
                return {w, ZONE_LEFT, mon};
            if (!left && pos.x > win.x + win.w * 4 / 5)
                return {w, ZONE_RIGHT, mon};
            if (pos.y < win.y + win.h / 4)
                return {w, ZONE_TOP, mon};
            if (pos.y > win.y + win.h * 3 / 4)
                return {w, ZONE_BOTTOM, mon};
            return {w, ZONE_CENTER, mon};
        }
        for (const auto& mon : State::monitorState()->monitors()) {
            const auto area = mon->logicalBoxMinusReserved();
            if (!area.containsPoint(pos) || !mon->m_activeWorkspace || mon->m_activeSpecialWorkspace)
                continue;
            const bool left = pos.x < area.middle().x;
            for (const auto& w : Desktop::windowState()->windows())
                if (w != except && showsTile(w) && w->m_workspace == mon->m_activeWorkspace && inLeftHalf(tileBox(w), mon) == left)
                    return {};
            return {nullptr, left ? ZONE_LEFT : ZONE_RIGHT, mon};
        }
        return {};
    }

    // The box of the column in the left or right half: the tiles there, else the other half's column mirrored (the
    // halves are equal), else the half of the work area.
    CBox halfBox(const PHLMONITOR& mon, bool left, const PHLWINDOW& except) {
        const auto area = mon->logicalBoxMinusReserved();
        std::optional<CBox> own, other;
        for (const auto& w : Desktop::windowState()->windows()) {
            if (w == except || !showsTile(w) || w->m_workspace != mon->m_activeWorkspace)
                continue;
            const auto box  = tileBox(w);
            auto&      half = inLeftHalf(box, mon) == left ? own : other;
            if (!half)
                half = box;
            else {
                const double x = std::min(half->x, box.x), y = std::min(half->y, box.y);
                half           = CBox{x, y, std::max(half->x + half->w, box.x + box.w) - x, std::max(half->y + half->h, box.y + box.h) - y};
            }
        }
        if (own)
            return *own;
        if (other)
            return {area.x * 2 + area.w - other->x - other->w, other->y, other->w, other->h};
        return {left ? area.x : area.x + area.w / 2, area.y, area.w / 2, area.h};
    }

    struct SPreview {
        PHLMONITOR monitor;
        CBox       box;
        bool       topRound = true, bottomRound = true;
    };

    SPreview previewOf(const SDrop& drop, const PHLWINDOW& dragged) {
        if (drop.zone == ZONE_NONE || !drop.monitor)
            return {};
        if (drop.zone == ZONE_LEFT || drop.zone == ZONE_RIGHT)
            return {drop.monitor, halfBox(drop.monitor, drop.zone == ZONE_LEFT, dragged)};
        CBox box = tileBox(drop.target);
        if (drop.zone == ZONE_TOP) {
            box.h /= 2;
            return {drop.monitor, box, true, false};
        }
        if (drop.zone == ZONE_BOTTOM) {
            box.y += box.h / 2;
            box.h /= 2;
            return {drop.monitor, box, false, true};
        }
        return {drop.monitor, box};
    }

    SPreview g_frostPreview;

    const char* zoneName(eZone zone) {
        switch (zone) {
            case ZONE_TOP: return "top";
            case ZONE_BOTTOM: return "bottom";
            case ZONE_CENTER: return "center";
            case ZONE_LEFT: return "left";
            case ZONE_RIGHT: return "right";
            default: return "none";
        }
    }

    void drawPreview(CRenderContext& ctx, PHLMONITOR mon, const SPreview& preview) {
        if (!preview.monitor || preview.monitor != mon)
            return;
        const auto         scale = mon->m_scale;
        const auto         R     = globalRounding();
        CBox               box   = preview.box;
        Math::SCornerRadii round{R.topLeft * scale, R.topRight * scale, R.bottomRight * scale, R.bottomLeft * scale};
        if (!preview.topRound)
            round.topLeft = round.topRight = 0;
        if (!preview.bottomRound)
            round.bottomLeft = round.bottomRight = 0;
        CHyprColor tint = color(g_config.accent);
        tint.a          = 0.16F;

        CRectPassElement::SRectData data;
        data.box   = box.translate(-mon->m_position).scale(scale).round();
        data.color = tint;
        data.round = round;
        g_pHyprRenderer->addPassElement(ctx, makeUnique<CRectPassElement>(data));
    }

    PHLWINDOW draggedWindow() {
        const auto& dc = g_layoutManager->dragController();
        if (dc->mode() != MBIND_MOVE || !dc->draggingTiled() || !dc->target())
            return nullptr;
        return dc->target()->window();
    }

    // Hyprland's drag ends after the layout changed, so the drop is the one seen at the last motion.
    struct {
        PHLWINDOWREF window;
        SDrop        drop;
    } g_pendingDrop;

    void trackDrop() {
        const auto window = draggedWindow();
        if (!window || !g_config.enabled->value())
            return;
        g_pendingDrop = {window, dropAt(g_pInputManager->getMouseCoordsInternal(), window)};
    }

    void onDragEnded() {
        const auto window = g_pendingDrop.window.lock();
        const auto drop   = g_pendingDrop.drop;
        g_pendingDrop     = {};
        if (window && drop.zone != ZONE_NONE) {
            const auto target = drop.target ? drop.target : window;
            const auto call   = std::format("tabs_drop(\"{}\", \"{:x}\", \"{:x}\")", zoneName(drop.zone), rc<uintptr_t>(window.get()), rc<uintptr_t>(target.get()));
            g_pEventLoopManager->doLater([call] { HyprlandAPI::invokeHyprctlCommand("eval", call); });
        }
        // Hyprland's own drop can join a tab group, and no event tells of that.
        g_pEventLoopManager->doLater([] { HyprlandAPI::invokeHyprctlCommand("eval", "tabs_drag_ended()"); });
        damageAll();
    }

    void onMouseMove() {
        if (g_config.enabled->value() && draggedWindow()) {
            trackDrop();
            damageAll();
        }
    }

    // Super + left drag on a tab group drags its shown tab only, as a drag on a tab in Frost's bar does: the tab leaves
    // the group and is picked up at once, so the group shows no split. A release without a move puts it back.
    struct {
        PHLWINDOWREF window, partner;
        size_t       index = 0;
        Vector2D     from;
    } g_tabDrag;

    void onButton(const IPointer::SButtonEvent& e, Event::SCallbackInfo& info) {
        if (e.button != BTN_LEFT)
            return;
        const auto& drag = g_layoutManager->dragController();
        if (e.state == WL_POINTER_BUTTON_STATE_RELEASED) {
            const auto window = g_tabDrag.window.lock();
            if (!window || drag->target() != window->layoutTarget())
                return;
            static auto PTHRESHOLD = CConfigValue<Config::INTEGER>("binds:drag_threshold");
            const bool  moved      = g_pInputManager->getMouseCoordsInternal().distance(g_tabDrag.from) > std::max<Config::INTEGER>(*PTHRESHOLD, 1);
            const auto  partner    = g_tabDrag.partner.lock();
            const auto  index      = g_tabDrag.index;
            g_tabDrag              = {};
            info.cancelled         = true;
            g_layoutManager->endDragTarget();
            if (!moved && partner) {
                const auto call = std::format("tabs_put_back(\"{:x}\", \"{:x}\", {})", rc<uintptr_t>(window.get()), rc<uintptr_t>(partner.get()), index + 1);
                g_pEventLoopManager->doLater([call] { HyprlandAPI::invokeHyprctlCommand("eval", call); });
            }
            return;
        }
        if (!g_config.enabled->value() || drag->target() || !(g_pInputManager->getModsFromAllKBs() & Input::HL_MODIFIER_META))
            return;
        const auto pos    = g_pInputManager->getMouseCoordsInternal();
        const auto window = Desktop::viewState()->hitTest().windowAt(pos, Desktop::View::RESERVED_EXTENTS | Desktop::View::INPUT_EXTENTS | Desktop::View::ALLOW_FLOATING);
        if (!window || window->isFloating() || Fullscreen::controller()->isFullscreen(window))
            return;
        const auto group = window->grouping().group();
        if (!group || group->size() < 2)
            return;
        const auto shown = group->current();
        const auto index = group->getCurrentIdx();
        const auto box   = group->target()->position();
        g_tabDrag        = {shown, group->fromIndex(index == 0 ? 1 : 0), index, pos};
        info.cancelled   = true;
        group->remove(shown);
        shown->layoutTarget()->setPositionGlobal(box);
        g_layoutManager->beginDragTarget(shown->layoutTarget(), MBIND_MOVE);
        if (drag->target() == shown->layoutTarget())
            CMonitorWindowTransactionTest::pickUp(*drag);
        Desktop::focusState()->rawWindowFocus(shown, Desktop::FOCUS_REASON_CLICK);
    }

    // True once the window's app has committed a frame at the size that Hyprland last configured: a window that
    // shows before that shows its previous frame. tabs.lua waits for it before an app takes a new tab's place.
    int luaReady(lua_State* L) {
        const auto address = std::strtoull(luaL_checkstring(L, 1), nullptr, 16);
        for (const auto& w : Desktop::windowState()->windows()) {
            if (rc<uintptr_t>(w.get()) != address)
                continue;
            const auto& backend = w->backend();
            const auto  drawn   = backend.geometry().box.size();
            const auto  asked   = backend.reportedSize();
            lua_pushboolean(L, w->mapped() && asked.x > 0 && std::abs(drawn.x - asked.x) < 1 && std::abs(drawn.y - asked.y) < 1);
            return 1;
        }
        lua_pushboolean(L, false);
        return 1;
    }

    // `hyprctl tabbarpreview tile <address>`, `half left|right [<output>]` or `none`.
    IPC::Socket1::SResponse frostPreview(const IPC::Socket1::SRequest& request) {
        std::istringstream words(request.command);
        std::string        command, kind, arg, output;
        words >> command >> kind >> arg >> output;
        SPreview preview;
        if (kind == "tile") {
            const auto address = std::strtoull(arg.c_str(), nullptr, 16);
            for (const auto& w : Desktop::windowState()->windows())
                if (rc<uintptr_t>(w.get()) == address && showsTile(w))
                    preview = previewOf({w, ZONE_CENTER, w->m_monitor.lock()}, nullptr);
        } else if (kind == "half") {
            for (const auto& mon : State::monitorState()->monitors())
                if (output.empty() ? mon == Desktop::focusState()->monitor() : mon->m_name == output)
                    preview = {mon, halfBox(mon, arg == "left", nullptr)};
        }
        g_frostPreview = preview;
        damageAll();
        return std::string{"ok"};
    }

    // `hyprctl tabbarmods`: the held Ctrl and Shift. Frost's bar has no keyboard focus, so Wayland does not tell it.
    IPC::Socket1::SResponse heldMods(const IPC::Socket1::SRequest&) {
        const auto  mods = g_pInputManager->getModsFromAllKBs();
        std::string held;
        if (mods & Input::HL_MODIFIER_CTRL)
            held += "ctrl ";
        if (mods & Input::HL_MODIFIER_SHIFT)
            held += "shift ";
        return held.empty() ? std::string{"none"} : held.substr(0, held.size() - 1);
    }

    CHyprSignalListener g_dragMotion, g_dragEnded;
}

APICALL EXPORT std::string PLUGIN_API_VERSION() {
    return HYPRLAND_API_VERSION;
}

APICALL EXPORT PLUGIN_DESCRIPTION_INFO PLUGIN_INIT(HANDLE handle) {
    PHANDLE = handle;

    if (std::string{__hyprland_api_get_hash()} != __hyprland_api_get_client_hash()) {
        HyprlandAPI::addNotification(PHANDLE, "[tabbar] Not loaded: built for a different Hyprland", CHyprColor{1.0, 0.2, 0.2, 1.0}, 8000);
        throw std::runtime_error("[tabbar] version mismatch");
    }

    using namespace Config::Values;
    g_config.enabled          = makeShared<CBoolValue>("plugin:tabbar:enabled", "Draw the window shadows (smaller on tiled windows) and the drop zones of a tiled window drag", true);
    g_config.accent           = makeShared<CColorValue>("plugin:tabbar:col.accent", "Colour of a drop zone", 0xffe49b5d);
    g_config.tiledShadow      = makeShared<CFloatValue>("plugin:tabbar:tiled_shadow", "Shadow of tiled windows relative to floating ones (range and offset), 1 = the same", 0.35);
    g_config.tiledShadowAlpha = makeShared<CFloatValue>("plugin:tabbar:tiled_shadow_alpha", "Opacity of the shadow of tiled windows relative to floating ones", 0.7);
    for (const auto& v : std::initializer_list<SP<IValue>>{g_config.enabled, g_config.accent, g_config.tiledShadow, g_config.tiledShadowAlpha})
        HyprlandAPI::addConfigValueV2(PHANDLE, v);

    static auto P0 = Event::bus()->m_events.window.open.listen([](PHLWINDOW w) { attach(w); });
    static auto P2 = Event::bus()->m_events.render.pre.listen([](PHLMONITOR) { syncWindows(); });
    static auto P3 = Event::bus()->m_events.window.destroy.listen([](PHLWINDOWREF w) { forgetWindow(w.get()); });
    static auto P4 = Event::bus()->m_events.input.mouse.move.listen([](Vector2D, Event::SCallbackInfo&) { onMouseMove(); });
    static auto P5 = Event::bus()->m_events.input.mouse.button.listen([](const IPointer::SButtonEvent& e, Event::SCallbackInfo& info) { onButton(e, info); });
    static auto P1 = Event::bus()->m_events.render.stage.listen([](Event::SRenderStageEvent e) {
        if (e.stage != RENDER_POST_WINDOWS || !e.context)
            return;
        if (const auto window = draggedWindow(); window && g_config.enabled->value())
            drawPreview(e.context->get(), e.monitor, previewOf(dropAt(g_pInputManager->getMouseCoordsInternal(), window), window));
        else if (g_config.enabled->value())
            drawPreview(e.context->get(), e.monitor, g_frostPreview);
    });

    g_dragMotion = g_layoutManager->dragController()->m_events.motion.listen([] { trackDrop(); });
    g_dragEnded  = g_layoutManager->dragController()->m_events.ended.listen([] { onDragEnded(); });

    HyprlandAPI::addLuaFunction(PHANDLE, "tabbar", "ready", luaReady);
    HyprlandAPI::registerHyprCtlCommand(PHANDLE, IPC::Socket1::SCommand{.name = "tabbarmods", .handler = heldMods});
    HyprlandAPI::registerHyprCtlCommand(PHANDLE, IPC::Socket1::SCommand{.name = "tabbarpreview", .match = IPC::Socket1::COMMAND_MATCH_PREFIX, .handler = frostPreview});

    for (const auto& w : Desktop::windowState()->windows())
        attach(w);

    HyprlandAPI::reloadConfig();

    return {"tabbar", "Window shadows (smaller on tiled windows), drop zones for tiled window drags, and the Lua helper ready",
            "hadi", "0.3"};
}

APICALL EXPORT void PLUGIN_EXIT() {
    g_dragMotion.reset();
    g_dragEnded.reset();
    for (auto& [ptr, window] : g_applied)
        if (const auto w = window.lock())
            setOwnShadow(w, false);
    g_applied.clear();
    g_shadows.clear();
}
