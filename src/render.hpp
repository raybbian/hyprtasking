#pragma once

#include <hyprland/src/desktop/DesktopTypes.hpp>
#include <hyprland/src/plugins/PluginAPI.hpp>
#include <hyprland/src/render/Context.hpp>
#include <hyprland/src/helpers/time/Time.hpp>
#include <hyprutils/math/Box.hpp>
#include <cmath>

void render_window_at_box(
    Render::CRenderContext& ctx,
    PHLWINDOW window,
    PHLMONITOR monitor,
    const Time::steady_tp& time,
    CBox box
);

// Render a workspace's contents scaled into `box` (monitor-local, relative to (0,0)).
// Handles the active-workspace swap Hyprland requires to fully render a non-active
// workspace; the caller must restore monitor->m_activeWorkspace afterwards. `workspace`
// may be null, in which case only the layers/wallpaper are drawn.
void render_workspace_at_box(
    Render::CRenderContext& ctx,
    PHLMONITOR monitor,
    PHLWORKSPACE workspace,
    const Time::steady_tp& time,
    CBox box
);

inline constexpr bool
tile_accepts_window(bool rendering_tile, bool pinned, bool special, bool matches_tile) {
    return !rendering_tile || pinned || special || matches_tile;
}

// Apply the same overview transform to texture and border corner radii.
// Keep Hyprland's negative outer-rounding sentinel unchanged.
inline int ht_scaled_radius(int radius, float scale) {
    return std::lround(radius * scale);
}

inline int ht_scaled_outer_radius(int radius, float scale) {
    return radius < 0 ? radius : ht_scaled_radius(radius, scale);
}
