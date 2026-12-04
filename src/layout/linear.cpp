#include "linear.hpp"

#include <algorithm>
#include <cmath>
#include <hyprland/src/Compositor.hpp>
#include <hyprland/src/animation/AnimationManager.hpp>
#include <hyprland/src/animation/WorkspaceAnimationController.hpp>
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

    init_position();
}

std::string HTLayoutLinear::layout_name() {
    return "linear";
}

std::vector<WORKSPACEID> HTLayoutLinear::collect_monitor_workspaces(
    const PHLMONITOR& monitor
) const {
    std::vector<WORKSPACEID> monitor_workspaces;
    if (monitor == nullptr)
        return monitor_workspaces;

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

    return monitor_workspaces;
}

float HTLayoutLinear::effective_height(const PHLMONITOR& monitor, size_t ws_count) const {
    if (monitor == nullptr || monitor->m_transformedSize.x < 1 || monitor->m_transformedSize.y < 1)
        return 0.f;

    const float max_height = HTConfig::value<Config::FLOAT>("linear:height") * monitor->m_scale;
    const float gap = HTConfig::value<Config::FLOAT>("gap_size") * monitor->m_scale;
    if (max_height <= 0.f)
        return 0.f;

    const float clamped_max =
        std::min(max_height, static_cast<float>(monitor->m_transformedSize.y));
    if (ws_count == 0 || gap < 0.f || gap >= clamped_max / 2.f)
        return clamped_max;

    const float mon_w = static_cast<float>(monitor->m_transformedSize.x);
    const float mon_h = static_cast<float>(monitor->m_transformedSize.y);
    const float avail_w = mon_w - static_cast<float>(ws_count + 1) * gap;

    // Keep a minimum thumbnail height so very large workspace counts fall back to scrolling
    const float min_ws_h = 48.f * monitor->m_scale;
    const float min_height = std::min(clamped_max, min_ws_h + 2.f * gap);
    if (avail_w <= 0.f)
        return min_height;

    const float fit_ws_w = avail_w / static_cast<float>(ws_count);
    const float fit_ws_h = fit_ws_w * (mon_h / mon_w);
    const float fit_height = fit_ws_h + 2.f * gap;

    return std::clamp(fit_height, min_height, clamped_max);
}

float HTLayoutLinear::effective_height(const PHLMONITOR& monitor) const {
    return effective_height(monitor, collect_monitor_workspaces(monitor).size());
}

void HTLayoutLinear::close_open_lerp(float perc) {
    const float clamped = std::clamp(perc, 0.f, 1.f);

    view_offset->resetAllCallbacks();
    blur_strength->resetAllCallbacks();
    dim_opacity->resetAllCallbacks();
    view_offset->setValueAndWarp(clamped);
    blur_strength->setValueAndWarp(std::lerp(0.0, 2.0, clamped));
    dim_opacity->setValueAndWarp(std::lerp(0.0, 0.4, clamped));
}

void HTLayoutLinear::on_show(CallbackFun on_complete) {
    CScopeGuard x([this, &on_complete] {
        if (on_complete != nullptr)
            view_offset->setCallbackOnEnd(on_complete);
    });

    const PHLMONITOR monitor = get_monitor();
    if (monitor == nullptr)
        return;

    *view_offset = 1.f;
    *blur_strength = 2.0;
    *dim_opacity = 0.4;
}

void HTLayoutLinear::on_hide(CallbackFun on_complete) {
    const PHLMONITOR monitor = get_monitor();
    if (monitor == nullptr)
        return;

    if (view_offset->value() <= 0.001f) {
        view_offset->resetAllCallbacks();
        view_offset->setValueAndWarp(0.f);
        blur_strength->setValueAndWarp(0.f);
        dim_opacity->setValueAndWarp(0.f);
        if (on_complete != nullptr)
            on_complete(view_offset);
        return;
    }

    CScopeGuard x([this, &on_complete] {
        if (on_complete != nullptr)
            view_offset->setCallbackOnEnd(on_complete);
    });

    *view_offset = 0.f;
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

    if (cur_screen_min_x < -0.5f) {
        *scroll_offset = scroll_offset->value() - cur_screen_min_x;
    } else if (cur_screen_max_x > monitor->m_transformedSize.x + 0.5f) {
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
    const float HEIGHT = effective_height(monitor, overview_layout.size());
    const float tile_w = calculate_ws_box_for_height(0, 0, HT_VIEW_ANIMATING, HEIGHT).w;

    const float total_ws_width = (overview_layout.size() * (GAP_SIZE + tile_w)) + GAP_SIZE;

    // Stay at 0 if not long enough
    if (total_ws_width <= monitor->m_transformedSize.x + 0.5f) {
        *scroll_offset = 0.;
        return true;
    }

    double new_offset = scroll_offset->goal()
        + delta * HTConfig::value<Config::FLOAT>("linear:scroll_speed") * -10.f;

    const float max_x = new_offset + (overview_layout.size() * (GAP_SIZE + tile_w)) + GAP_SIZE;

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

    const float HEIGHT = effective_height(monitor);

    const Vector2D mouse_coords = g_pInputManager->getMouseCoordsInternal();
    CBox scaled_view_box = {
        Vector2D {
            0.f,
            calculate_y(monitor->m_transformedSize.y, view_offset->value() * HEIGHT, HEIGHT)
        },
        {(float)monitor->m_transformedSize.x, (float)HEIGHT}
    };

    return scaled_view_box.scale(1 / monitor->m_scale)
        .translate(monitor->m_position)
        .containsPoint(mouse_coords);
}

bool HTLayoutLinear::should_render_window(PHLWINDOW window) {
    bool ori_result = HTLayoutBase::should_render_window(window);

    const PHLMONITOR monitor = get_monitor();
    if (window == nullptr || monitor == nullptr)
        return ori_result;

    const SP<Layout::ITarget> target = g_layoutManager->dragController()->target();
    if (target != nullptr && window == target->window())
        return false;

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

CBox HTLayoutLinear::calculate_ws_box_for_height(
    int x,
    int y,
    HTViewStage stage,
    float HEIGHT
) {
    const PHLMONITOR monitor = get_monitor();
    if (monitor == nullptr)
        return {};

    // Monitor may not have its final size yet during connect/reconnect
    if (monitor->m_transformedSize.x < 1 || monitor->m_transformedSize.y < 1)
        return {};

    const float GAP_SIZE = HTConfig::value<Config::FLOAT>("gap_size") * monitor->m_scale;

    if (HEIGHT <= 0.f || HEIGHT > monitor->m_transformedSize.y)
        return {};

    if (GAP_SIZE < 0 || GAP_SIZE > HEIGHT / 2.f)
        return {};

    float use_progress = view_offset->value();
    if (stage == HT_VIEW_CLOSED)
        use_progress = 0.f;
    else if (stage == HT_VIEW_OPENED)
        use_progress = 1.f;

    const float ws_height = HEIGHT - 2.f * GAP_SIZE;
    const float ws_width = ws_height * monitor->m_transformedSize.x / monitor->m_transformedSize.y;

    const float ws_x = scroll_offset->value() + (x * (GAP_SIZE + ws_width) + GAP_SIZE);
    const float ws_y =
        calculate_y(monitor->m_transformedSize.y, use_progress * HEIGHT, HEIGHT) + GAP_SIZE;
    return CBox {ws_x, ws_y, ws_width, ws_height};
}

CBox HTLayoutLinear::calculate_ws_box(int x, int y, HTViewStage stage) {
    const PHLMONITOR monitor = get_monitor();
    if (monitor == nullptr)
        return {};

    return calculate_ws_box_for_height(x, y, stage, effective_height(monitor));
}

void HTLayoutLinear::build_overview_layout(HTViewStage stage) {
    const PHLMONITOR monitor = get_monitor();
    if (monitor == nullptr)
        return;

    overview_layout.clear();

    const std::vector<WORKSPACEID> monitor_workspaces = collect_monitor_workspaces(monitor);
    const float HEIGHT = effective_height(monitor, monitor_workspaces.size());
    const float GAP_SIZE = HTConfig::value<Config::FLOAT>("gap_size") * monitor->m_scale;
    const float ws_w = calculate_ws_box_for_height(0, 0, stage, HEIGHT).w;
    const float total_width =
        (static_cast<float>(monitor_workspaces.size()) * (ws_w + GAP_SIZE)) + GAP_SIZE;
    if (total_width <= monitor->m_transformedSize.x + 0.5f && scroll_offset->goal() != 0.f)
        *scroll_offset = 0.f;

    for (const auto& [x, ws_id] : monitor_workspaces | std::views::enumerate) {
        CBox ws_box = calculate_ws_box_for_height(x, 0, stage, HEIGHT);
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
    const float HEIGHT = effective_height(monitor);

    const auto time = Time::steadyNow();


    g_pHyprRenderer->damageMonitor(monitor);
    ctx.m_data.pMonitor->m_blurFBShouldRender = true;

    // Do a dance with active workspaces: Hyprland will only properly render the
    // current active one so make the workspace active before rendering it, etc
    const PHLWORKSPACE start_workspace = monitor->m_activeWorkspace;
    Animation::Workspace::startAnimation(
        start_workspace,
        Animation::Workspace::ANIMATION_TYPE_OUT,
        false,
        true
    );
    start_workspace->setVisible(false);

    const PHLWORKSPACE big_ws = monitor->m_activeWorkspace;

    rendering_standard_ws = true;
    monitor->m_activeWorkspace = big_ws;
    Animation::Workspace::startAnimation(
        start_workspace,
        Animation::Workspace::ANIMATION_TYPE_IN,
        false,
        true
    );
    big_ws->setVisible(true);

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
    blur_data.blur = (bool)HTConfig::value<Config::INTEGER>("linear:blur");
    blur_data.blurA = blur_strength->value();
    IHyprRenderer::addPassElement(ctx, makeUnique<CRectPassElement>(blur_data));

    Animation::Workspace::startAnimation(
        start_workspace,
        Animation::Workspace::ANIMATION_TYPE_OUT,
        false,
        true
    );
    big_ws->setVisible(false);
    rendering_standard_ws = false;

    CBox view_box = {
        {0.f, calculate_y(monitor->m_transformedSize.y, view_offset->value() * HEIGHT, HEIGHT)},
        {(float)monitor->m_transformedSize.x, (float)HEIGHT}
    };

    CRectPassElement::SRectData data;
    data.color = CHyprColor {HTConfig::value<Config::INTEGER>("bg_color")}.stripA();
    data.box = view_box;
    IHyprRenderer::addPassElement(ctx, makeUnique<CRectPassElement>(data));

    build_overview_layout(HT_VIEW_ANIMATING);

    CBox global_mon_box = {monitor->m_position, monitor->m_transformedSize};
    for (const auto& [ws_id, ws_layout] : overview_layout) {
        // Could be nullptr, in which we render only layers
        const PHLWORKSPACE workspace = find_workspace(ws_id);

        CBox global_box = {ws_layout.box.pos() + monitor->m_position, ws_layout.box.size()};
        if (global_box.intersection(global_mon_box).empty())
            continue;

        const Config::CGradientValueData border_col = workspace == big_ws ? *ACTIVECOL : *INACTIVECOL;
        CBox border_box = ws_layout.box;

        CBorderPassElement::SBorderData data;
        data.box = border_box;
        data.grad1 = border_col;
        data.borderSize = BORDERSIZE;
        IHyprRenderer::addPassElement(ctx, makeUnique<CBorderPassElement>(data));

        render_workspace_at_box(ctx, monitor, workspace, time, ws_layout.box);
    }

    monitor->m_activeWorkspace = start_workspace;
    Animation::Workspace::startAnimation(
        start_workspace,
        Animation::Workspace::ANIMATION_TYPE_IN,
        false,
        true
    );
    start_workspace->setVisible(true);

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
