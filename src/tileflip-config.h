/*
 * tileflip-config.h
 *
 * Pure configuration model for TileFlip: general preferences, per-workspace
 * preferences and their defaults. GLib only — no GTK, no xfconf, no X —
 * so everything here is unit-testable headlessly. The panel plugin layer
 * owns the actual persistence (xfconf) and feeds these structures.
 *
 * Three levels of state, kept strictly separate:
 *  - general preferences (persisted, shared across workspaces),
 *  - per-workspace preferences (persisted, keyed by workspace number),
 *  - runtime state (geometries, live layout models) — never here, it
 *    lives in the tiling engine's memory.
 *
 * Copyright (c) 2026 The TileFlip authors
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef TILEFLIP_CONFIG_H
#define TILEFLIP_CONFIG_H

#include <glib.h>

G_BEGIN_DECLS

/**
 * TileflipLayoutStrategy:
 * @TILEFLIP_LAYOUT_ADAPTIVE: internal baseline (2 side by side, 3 as one
 *   large area plus two stacked, 4 as a 2x2 grid, more as an adaptive
 *   grid). Not offered in the dialog; kept as the engine's neutral
 *   default and as the "follow the general preference" sentinel for the
 *   per-workspace override. Ignores the orientation.
 * @TILEFLIP_LAYOUT_MASTER_STACK: one large "master" area plus the other
 *   windows stacked next to it. The orientation decides the master side
 *   (left for horizontal, top for vertical).
 * @TILEFLIP_LAYOUT_GRID: a balanced grid for every window count. Ignores
 *   the orientation.
 * @TILEFLIP_LAYOUT_SPLIT: every window gets an equal share along one
 *   axis — side by side when the orientation is horizontal, stacked when
 *   it is vertical.
 *
 * The @strategy (WHAT the arrangement is) and the orientation (WHICH way
 * it runs) are two independent settings; see #TileflipOrientation.
 */
typedef enum
{
  TILEFLIP_LAYOUT_ADAPTIVE = 0,
  TILEFLIP_LAYOUT_MASTER_STACK,
  TILEFLIP_LAYOUT_GRID,
  TILEFLIP_LAYOUT_SPLIT
} TileflipLayoutStrategy;

/**
 * TileflipOrientation:
 * @TILEFLIP_ORIENTATION_HORIZONTAL: windows run left to right (columns,
 *   side by side); master-stack puts the master on the left. Default.
 * @TILEFLIP_ORIENTATION_VERTICAL: windows run top to bottom (rows,
 *   stacked); master-stack puts the master on top.
 *
 * A separate axis from #TileflipLayoutStrategy: it only sets the
 *   direction, never the arrangement type.
 */
typedef enum
{
  TILEFLIP_ORIENTATION_HORIZONTAL = 0,
  TILEFLIP_ORIENTATION_VERTICAL
} TileflipOrientation;

/**
 * TileflipMaximizedPolicy:
 * @TILEFLIP_MAXIMIZED_RELEASE: maximized windows leave the layout (their
 *   space is given to a neighbour) and are re-integrated when the user
 *   unmaximizes them. Default.
 * @TILEFLIP_MAXIMIZED_TILE: maximized windows are unmaximized and tiled
 *   like any other window when tiling activates.
 *
 * Fullscreen windows are always released from the layout: tiling over a
 * window the user explicitly fullscreened would fight the user.
 */
typedef enum
{
  TILEFLIP_MAXIMIZED_RELEASE = 0,
  TILEFLIP_MAXIMIZED_TILE
} TileflipMaximizedPolicy;

/**
 * TileflipMinimizedPolicy:
 * @TILEFLIP_MINIMIZED_RELEASE: minimized windows leave the layout and
 *   their space is swallowed by a neighbour (M5 behaviour). Default.
 * @TILEFLIP_MINIMIZED_KEEP: minimized windows keep their rectangle in
 *   the layout model — their space stays reserved until they come back.
 */
typedef enum
{
  TILEFLIP_MINIMIZED_RELEASE = 0,
  TILEFLIP_MINIMIZED_KEEP
} TileflipMinimizedPolicy;

/**
 * TileflipConfig:
 *
 * General preferences, shared across workspaces. Plain data: copy it
 * with tileflip_config_copy(), compare fields directly.
 */
typedef struct _TileflipConfig TileflipConfig;

struct _TileflipConfig
{
  TileflipLayoutStrategy   strategy;        /* arrangement type (what) */
  TileflipOrientation      orientation;     /* direction (which way), independent */
  gint                     gap;             /* px between tiled windows, >= 0 */
  gint                     margin;          /* px around the workarea, >= 0 */
  gint                     min_width;       /* floor, WM hints can raise it */
  gint                     min_height;
  gboolean                 auto_integrate;  /* tile windows opened while tiling */
  gboolean                 exclude_dialogs; /* skip dialogs and transients */
  TileflipMaximizedPolicy  maximized_policy;
  TileflipMinimizedPolicy  minimized_policy;
  gchar                   *shortcut;        /* accel, e.g. "<Control><Alt>t",
                                              NULL = none */
  GPtrArray               *excluded_classes; /* WM_CLASS strings, never NULL */
};

/**
 * TileflipWorkspaceConfig:
 *
 * Per-workspace preferences. Each workspace keeps its own arrangement
 * (type and direction) so it can tile independently of the others.
 */
typedef struct _TileflipWorkspaceConfig TileflipWorkspaceConfig;

struct _TileflipWorkspaceConfig
{
  gboolean               enabled;     /* tiling on/off for this workspace */
  TileflipLayoutStrategy strategy;    /* arrangement type for this workspace */
  TileflipOrientation    orientation; /* direction for this workspace */
};

/* Lifecycle. */
TileflipConfig         *tileflip_config_new            (void);
TileflipConfig         *tileflip_config_copy           (const TileflipConfig    *config);
void                    tileflip_config_free           (TileflipConfig           *config);

/* Validation: clamps gap/margin/minimums to sane ranges in place. */
void                    tileflip_config_sanitize        (TileflipConfig           *config);

/* WM_CLASS exclusions. */
gboolean                tileflip_config_excludes_class  (const TileflipConfig     *config,
                                                         const gchar              *wm_class);
void                    tileflip_config_add_excluded    (TileflipConfig           *config,
                                                         const gchar              *wm_class);

/*
 * The arrangement a workspace tiles with: the per-workspace setting when a
 * workspace config is given, the general preference otherwise. Type and
 * direction are independent and resolve through separate helpers.
 */
TileflipLayoutStrategy  tileflip_workspace_strategy      (const TileflipConfig      *config,
                                                          const TileflipWorkspaceConfig *workspace);
TileflipOrientation     tileflip_workspace_orientation   (const TileflipConfig      *config,
                                                          const TileflipWorkspaceConfig *workspace);

/* The workspace preferences for @number, or the defaults when unknown.
 * Returns: (transfer full): a new #TileflipWorkspaceConfig. */
TileflipWorkspaceConfig *tileflip_workspace_config_new  (void);
void                    tileflip_workspace_config_free (TileflipWorkspaceConfig *workspace);

/* Property names used by the xfconf persistence layer, exposed so that
 * the plugin and the verification tools agree on them. */
const gchar            *tileflip_config_prop_name       (const gchar *leaf);
const gchar            *tileflip_workspace_prop_name    (gint         number,
                                                        const gchar *leaf);

G_END_DECLS

#endif /* TILEFLIP_CONFIG_H */
