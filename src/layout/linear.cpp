#include "linear.hpp"

#include <algorithm>
#include <hyprland/src/animation/AnimationManager.hpp>
#include <hyprland/src/Compositor.hpp>
#include <hyprland/src/config/ConfigManager.hpp>
#include <hyprland/src/config/ConfigValue.hpp>
#include <hyprland/src/config/shared/animation/AnimationTree.hpp>
#include <hyprland/src/config/shared/workspace/WorkspaceRuleManager.hpp>
#include <hyprland/src/helpers/MiscFunctions.hpp>
#include <hyprland/src/layout/LayoutManager.hpp>
#include <hyprland/src/managers/input/InputManager.hpp>
#include <hyprland/src/render/pass/BorderPassElement.hpp>
#include <hyprland/src/render/pass/RectPassElement.hpp>
#include <hyprland/src/state/WorkspaceState.hpp>
#include <hyprutils/math/Box.hpp>
#include <hyprutils/utils/ScopeGuard.hpp>
#include <ranges>
#include <utility>
#include <vector>

#include "../config.hpp"
#include "../globals.hpp"
#include "../render.hpp"
#include "layout_base.hpp"

using Hyprutils::Utils::CScopeGuard;

HTLayoutLinear::HTLayoutLinear(VIEWID new_view_id) : HTLayoutBase(new_view_id) {
    auto &anim_tree = Config::animationTree();
    Animation::mgr()->createAnimation(
        0.f,
        scroll_offset,
        anim_tree->getAnimationPropertyConfig("windowsMove"),
        AVARDAMAGE_NONE
    );
    Animation::mgr()->createAnimation(
        0.f,
        view_offset,
        anim_tree->getAnimationPropertyConfig("windowsMove"),
        AVARDAMAGE_NONE
    );
    Animation::mgr()->createAnimation(
        0.f,
        blur_strength,
        anim_tree->getAnimationPropertyConfig("fadeIn"),
        AVARDAMAGE_NONE
    );
    Animation::mgr()->createAnimation(
        0.f,
        dim_opacity,
        anim_tree->getAnimationPropertyConfig("fadeDim"),
        AVARDAMAGE_NONE
    );
    Animation::mgr()->createAnimation(
        Vector2D {0.f, 0.f},
        static_zero_offset,
        anim_tree->getAnimationPropertyConfig("workspaces"),
        AVARDAMAGE_NONE
    );
    Animation::mgr()->createAnimation(
        1.f,
        static_full_alpha,
        anim_tree->getAnimationPropertyConfig("workspaces"),
        AVARDAMAGE_NONE
    );

    init_position();
}

std::string HTLayoutLinear::layout_name() {
    return "linear";
}

void HTLayoutLinear::close_open_lerp(float perc) {
    const PHLMONITOR monitor = get_monitor();
    if (monitor == nullptr)
        return;
    const float HEIGHT = HTConfig::value<Config::FLOAT>("linear:height") * monitor->m_scale;

    view_offset->resetAllCallbacks();
    blur_strength->resetAllCallbacks();
    dim_opacity->resetAllCallbacks();
    view_offset->setValueAndWarp(std::lerp(0.0, HEIGHT, perc));
    blur_strength->setValueAndWarp(std::lerp(0.0, 2.0, perc));
    dim_opacity->setValueAndWarp(std::lerp(0.0, 0.4, perc));
}

void HTLayoutLinear::on_show(CallbackFun on_complete) {
    CScopeGuard x([this, &on_complete] {
        if (on_complete != nullptr)
            view_offset->setCallbackOnEnd(on_complete);
    });

    const PHLMONITOR monitor = get_monitor();
    if (monitor == nullptr)
        return;

    const float HEIGHT = HTConfig::value<Config::FLOAT>("linear:height") * monitor->m_scale;
    *view_offset = HEIGHT;
    *blur_strength = 2.0;
    *dim_opacity = 0.4;
}

void HTLayoutLinear::on_hide(CallbackFun on_complete) {
    CScopeGuard x([this, &on_complete] {
        if (on_complete != nullptr)
            view_offset->setCallbackOnEnd(on_complete);
    });

    const PHLMONITOR monitor = get_monitor();
    if (monitor == nullptr)
        return;

    *view_offset = 0;
    *blur_strength = 0;
    *dim_opacity = 0;
}

void HTLayoutLinear::on_move(WORKSPACEID old_id, WORKSPACEID new_id, CallbackFun on_complete) {
    CScopeGuard x([this, &on_complete] {
        if (on_complete != nullptr)
            scroll_offset->setCallbackOnEnd(on_complete);
    });

    const PHLMONITOR monitor = get_monitor();
    if (monitor == nullptr)
        return;

    const float GAP_SIZE = HTConfig::value<Config::FLOAT>("gap_size") * monitor->m_scale;

    const PHLWORKSPACE new_ws = find_workspace(new_id);
    if (new_ws == nullptr)
        return;

    build_overview_layout(HT_VIEW_ANIMATING);

    const float cur_screen_min_x = overview_layout[new_id].box.x - GAP_SIZE;
    const float cur_screen_max_x =
        overview_layout[new_id].box.x + overview_layout[new_id].box.w + GAP_SIZE;

    if (cur_screen_min_x < 0) {
        *scroll_offset = scroll_offset->value() - cur_screen_min_x;
    } else if (cur_screen_max_x > monitor->m_transformedSize.x) {
        *scroll_offset = scroll_offset->value() - (cur_screen_max_x - monitor->m_transformedSize.x);
    }
}

bool HTLayoutLinear::on_mouse_axis(double delta) {
    if (!should_manage_mouse())
        return false;

    const PHLMONITOR monitor = get_monitor();
    if (monitor == nullptr)
        return false;

    const float GAP_SIZE = HTConfig::value<Config::FLOAT>("gap_size") * monitor->m_scale;

    const float total_ws_width =
        (overview_layout.size() * (GAP_SIZE + calculate_ws_box(0, 0, HT_VIEW_ANIMATING).w))
        + GAP_SIZE;

    // Stay at 0 if not long enough
    if (total_ws_width < monitor->m_transformedSize.x) {
        *scroll_offset = 0.;
        return true;
    }

    double new_offset = scroll_offset->goal()
        + delta * HTConfig::value<Config::FLOAT>("linear:scroll_speed") * -10.f;

    const float max_x = new_offset
        + (overview_layout.size() * (GAP_SIZE + calculate_ws_box(0, 0, HT_VIEW_ANIMATING).w))
        + GAP_SIZE;

    // Snap to left
    if (new_offset > 0.)
        new_offset = 0.;

    // Snap to right
    if (max_x < monitor->m_transformedSize.x)
        new_offset = new_offset + (monitor->m_transformedSize.x - max_x);

    *scroll_offset = new_offset;
    return true;
}

const float calculate_y(float size_y, float offset_value, float max_offset) {
    const bool top = HTConfig::value<Config::INTEGER>("linear:top");
    if (top)
        return offset_value - max_offset;
    return size_y - offset_value;
}

bool HTLayoutLinear::should_manage_mouse() {
    const PHLMONITOR monitor = get_monitor();
    if (monitor == nullptr)
        return 1;

    const float HEIGHT = HTConfig::value<Config::FLOAT>("linear:height") * monitor->m_scale;

    const Vector2D mouse_coords = g_pInputManager->getMouseCoordsInternal();
    CBox scaled_view_box = {
        Vector2D {0.f, calculate_y(monitor->m_transformedSize.y, view_offset->value(), HEIGHT)},
        {(float)monitor->m_transformedSize.x, (float)HEIGHT}
    };

    return scaled_view_box.scale(1 / monitor->m_scale)
        .translate(monitor->m_position)
        .containsPoint(mouse_coords);
}

bool HTLayoutLinear::should_render_window(PHLWINDOW window) {
    const PHLMONITOR monitor = get_monitor();
    if (window == nullptr || monitor == nullptr)
        return HTLayoutBase::should_render_window(window);

    const SP<Layout::ITarget> target = g_layoutManager->dragController()->target();
    if (target != nullptr && window == target->window())
        return false;

    if (rendering_thumbnail_ws != WORKSPACE_INVALID) {
        if (window->m_workspace == nullptr
            || get_ws_id(window->m_workspace) != rendering_thumbnail_ws)
            return false;
        return HTLayoutBase::should_render_window(window);
    }

    bool ori_result = HTLayoutBase::should_render_window(window);
    if (rendering_standard_ws)
        return ori_result;

    PHLWORKSPACE workspace = window->m_workspace;
    if (workspace == nullptr)
        return false;

    CBox window_box = get_global_window_box(window, get_ws_id(window->m_workspace));
    if (window_box.empty())
        return false;
    if (window_box.intersection(monitor->logicalBox()).empty())
        return false;

    return ori_result;
}

float HTLayoutLinear::drag_window_scale() {
    const PHLMONITOR monitor = get_monitor();
    if (monitor == nullptr)
        return 1;

    if (should_manage_mouse())
        return calculate_ws_box(0, 0, HT_VIEW_OPENED).w / monitor->m_transformedSize.x;

    return 1;
}

void HTLayoutLinear::init_position() {
    build_overview_layout(HT_VIEW_CLOSED);

    scroll_offset->setValueAndWarp(0);
    view_offset->setValueAndWarp(0);
}

CBox HTLayoutLinear::calculate_ws_box(int x, int y, HTViewStage stage) {
    const PHLMONITOR monitor = get_monitor();
    if (monitor == nullptr)
        return {};

    // Monitor may not have its final size yet during connect/reconnect
    if (monitor->m_transformedSize.x < 1 || monitor->m_transformedSize.y < 1)
        return {};

    const float HEIGHT = HTConfig::value<Config::FLOAT>("linear:height") * monitor->m_scale;
    const float GAP_SIZE = HTConfig::value<Config::FLOAT>("gap_size") * monitor->m_scale;

    if (HEIGHT < 0 || HEIGHT > monitor->m_transformedSize.y)
        return {};

    if (GAP_SIZE < 0 || GAP_SIZE > HEIGHT / 2.f)
        return {};

    float use_view_offset = view_offset->value();
    if (stage == HT_VIEW_CLOSED)
        use_view_offset = 0;
    else if (stage == HT_VIEW_OPENED)
        use_view_offset = HEIGHT;

    const float ws_height = HEIGHT - 2 * GAP_SIZE;
    const float ws_width = ws_height * monitor->m_transformedSize.x / monitor->m_transformedSize.y;

    const float ws_x = scroll_offset->value() + (x * (GAP_SIZE + ws_width) + GAP_SIZE);
    const float ws_y = calculate_y(monitor->m_transformedSize.y, use_view_offset, HEIGHT) + GAP_SIZE;
    return CBox {ws_x, ws_y, ws_width, ws_height};
}

void HTLayoutLinear::build_overview_layout(HTViewStage stage) {
    const PHLMONITOR monitor = get_monitor();
    if (monitor == nullptr)
        return;

    overview_layout.clear();

    std::vector<WORKSPACEID> monitor_workspaces;
    for (PHLWORKSPACE workspace : State::workspaceState()->workspacesCopy()) {
        if (workspace == nullptr)
            continue;
        if (workspace->m_monitor != monitor)
            continue;
        if (get_ws_id(workspace) == WORKSPACE_INVALID)
            continue;
        monitor_workspaces.push_back(get_ws_id(workspace));
    }
    std::sort(monitor_workspaces.begin(), monitor_workspaces.end());

    WORKSPACEID big_id = monitor_workspaces.empty() ? 1 : monitor_workspaces.back();
    while (find_workspace(big_id) != nullptr)
        big_id++;
    monitor_workspaces.push_back(big_id);

    for (const auto& [x, ws_id] : monitor_workspaces | std::views::enumerate) {
        CBox ws_box = calculate_ws_box(x, 0, stage);
        overview_layout[ws_id] = {x, 0, ws_box};
    }
}

void HTLayoutLinear::render(CRenderContext& ctx) {
    HTLayoutBase::render(ctx);
    CScopeGuard x([this, &ctx] { post_render(ctx); });

    const PHTVIEW par_view = ht_manager->get_view_from_id(view_id);
    if (par_view == nullptr)
        return;
    const PHLMONITOR monitor = par_view->get_monitor();
    if (monitor == nullptr)
        return;

    static auto PACTIVECOL = CConfigValue<Config::IComplexConfigValue>("general:col.active_border");
    static auto PINACTIVECOL = CConfigValue<Config::IComplexConfigValue>("general:col.inactive_border");

    auto* const ACTIVECOL = (Config::CGradientValueData*)(PACTIVECOL.ptr());
    auto* const INACTIVECOL = (Config::CGradientValueData*)(PINACTIVECOL.ptr());

    const float BORDERSIZE = HTConfig::value<Config::FLOAT>("border_size");
    const float HEIGHT = HTConfig::value<Config::FLOAT>("linear:height") * monitor->m_scale;

    const auto time = Time::steadyNow();


    g_pHyprRenderer->damageMonitor(monitor);
    ctx.m_data.pMonitor->m_blurFBShouldRender = true;

    const PHLWORKSPACE start_workspace = monitor->m_activeWorkspace;
    const PHLWORKSPACE big_ws = start_workspace;
    const bool linear_blur = (bool)HTConfig::value<Config::INTEGER>("linear:blur");

    // Render the active workspace with its live render offset, alpha, and visibility
    // untouched so ongoing workspace slide/swipe animations continue smoothly.
    rendering_standard_ws = true;
    rendering_thumbnail_ws = WORKSPACE_INVALID;

    // use pixel size for geometry
    CBox mon_box = {{0, 0}, monitor->m_pixelSize};
    // Render the current workspace on the screen
    ((render_workspace_t)(render_workspace_hook->m_original))(
        g_pHyprRenderer.get(),
        ctx,
        monitor,
        big_ws,
        time,
        mon_box
    );

    // add blur/dim over the original workspace
    CRectPassElement::SRectData blur_data;
    blur_data.color = CHyprColor(0, 0, 0, dim_opacity->value());
    blur_data.box = mon_box;
    blur_data.blur = linear_blur;
    blur_data.blurA = blur_strength->value();
    IHyprRenderer::addPassElement(ctx, makeUnique<CRectPassElement>(blur_data));

    rendering_standard_ws = false;

    CBox view_box = {
        {0.f, calculate_y(monitor->m_transformedSize.y, view_offset->value(), HEIGHT)},
        {(float)monitor->m_transformedSize.x, (float)HEIGHT}
    };

    CRectPassElement::SRectData data;
    data.color = CHyprColor {HTConfig::value<Config::INTEGER>("bg_color")};
    data.box = view_box;
    if (linear_blur && data.color.a < 1.f) {
        data.blur = true;
        data.blurA = blur_strength->value();
    }
    IHyprRenderer::addPassElement(ctx, makeUnique<CRectPassElement>(data));

    build_overview_layout(HT_VIEW_ANIMATING);

    // Snapshot workspace visibility/force-rendering flags and render each thumbnail
    // using static zero offset and full alpha rather than calling startAnimation(),
    // preserving live workspace animations and preventing window bleed across tiles.
    if (monitor->m_transformedSize.x > 0) {
        struct SavedWSFlags {
            PHLWORKSPACE ws;
            bool visible;
            bool force_rendering;
        };
        std::vector<SavedWSFlags> saved_ws_flags;
        for (PHLWORKSPACE ws : State::workspaceState()->workspacesCopy()) {
            if (ws == nullptr || ws->m_monitor != monitor
                || ws->type() == Workspace::eWorkspaceType::SPECIAL)
                continue;
            saved_ws_flags.push_back({ws, ws->visible(), ws->m_forceRendering});
            ws->setVisible(false);
            ws->m_forceRendering = false;
        }

        CScopeGuard restore_ws_guard([&] {
            rendering_thumbnail_ws = WORKSPACE_INVALID;
            for (const auto& entry : saved_ws_flags) {
                if (entry.ws == nullptr)
                    continue;
                entry.ws->setVisible(entry.visible);
                entry.ws->m_forceRendering = entry.force_rendering;
            }
            monitor->m_activeWorkspace = start_workspace;
        });

        CBox global_mon_box = {monitor->m_position, monitor->m_transformedSize};
        for (const auto& [ws_id, ws_layout] : overview_layout) {
            // Could be nullptr, in which we render only layers
            const PHLWORKSPACE workspace = find_workspace(ws_id);

            CBox global_box = {ws_layout.box.pos() + monitor->m_position, ws_layout.box.size()};
            if (global_box.intersection(global_mon_box).empty())
                continue;

            const float ws_scale = ws_layout.box.w / monitor->m_transformedSize.x;
            if (ws_scale <= 0.f)
                continue;

            const Config::CGradientValueData border_col =
                workspace == big_ws ? *ACTIVECOL : *INACTIVECOL;
            CBox border_box = ws_layout.box;

            CBorderPassElement::SBorderData bdata;
            bdata.box = border_box;
            bdata.grad1 = border_col;
            bdata.borderSize = BORDERSIZE;
            IHyprRenderer::addPassElement(ctx, makeUnique<CBorderPassElement>(bdata));

            CBox render_box = {ws_layout.box.pos() / ws_scale, ws_layout.box.size()};

            rendering_thumbnail_ws = ws_id;
            if (workspace != nullptr) {
                std::swap(workspace->m_renderOffset, static_zero_offset);
                std::swap(workspace->m_alpha, static_full_alpha);
                workspace->setVisible(true);
                monitor->m_activeWorkspace = workspace;
            }

            ((render_workspace_t)(render_workspace_hook->m_original))(
                g_pHyprRenderer.get(),
                ctx,
                monitor,
                workspace,
                time,
                render_box
            );

            if (workspace != nullptr) {
                workspace->setVisible(false);
                std::swap(workspace->m_renderOffset, static_zero_offset);
                std::swap(workspace->m_alpha, static_full_alpha);
            }
        }
    }

    // Render dragged window at mouse cursor
    const PHTVIEW cursor_view = ht_manager->get_view_from_cursor();
    if (cursor_view == nullptr)
        return;

    const SP<Layout::ITarget> target = g_layoutManager->dragController()->target();
    if (target == nullptr)
        return;

    const PHLWINDOW dragged_window = target->window();
    if (dragged_window == nullptr)
        return;
    const Vector2D mouse_coords = g_pInputManager->getMouseCoordsInternal();
    const CBox window_box = dragged_window->getWindowMainSurfaceBox()
                                .translate(-mouse_coords)
                                .scale(cursor_view->layout->drag_window_scale())
                                .translate(mouse_coords);
    if (!window_box.intersection(monitor->logicalBox()).empty())
        render_window_at_box(ctx, dragged_window, monitor, time, window_box);
}
