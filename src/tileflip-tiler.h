/*
 * tileflip-tiler.h
 *
 * The tiling engine. Consumes the window discovery list, computes a layout
 * with tileflip-layout and applies it through X11/EWMH messages that
 * Xfwm4 honors (libwnck). Saves each window's original geometry and
 * maximized state before modifying anything, and restores it exactly when
 * tiling is disabled.
 *
 * The engine is independent from the XFCE panel plugin; any GLib main
 * loop-driven program can drive it.
 *
 * Copyright (c) 2026 The TileFlip authors
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef TILEFLIP_TILER_H
#define TILEFLIP_TILER_H

#include <glib.h>

#include "tileflip-config.h"
#include "tileflip-layout.h"
#include "tileflip-window-list.h"

G_BEGIN_DECLS

#define TILEFLIP_TILER_ERROR (tileflip_tiler_error_quark ())

/**
 * TileflipTilerError:
 * @TILEFLIP_TILER_ERROR_NO_DISPLAY: no X display/GDK display is available.
 * @TILEFLIP_TILER_ERROR_NO_WORKAREA: the EWMH workarea could not be read.
 * @TILEFLIP_TILER_ERROR_INFEASIBLE: no layout can respect the windows'
 *                                   minimum dimensions; nothing was moved.
 */
typedef enum
{
  TILEFLIP_TILER_ERROR_NO_DISPLAY,
  TILEFLIP_TILER_ERROR_NO_WORKAREA,
  TILEFLIP_TILER_ERROR_INFEASIBLE
} TileflipTilerError;

GQuark tileflip_tiler_error_quark (void);

typedef struct _TileflipTiler TileflipTiler;

TileflipTiler         *tileflip_tiler_new          (TileflipWindowList *list);
void                   tileflip_tiler_free         (TileflipTiler      *tiler);

/*
 * The preferences the engine consults at runtime: window eligibility
 * (exclusions, maximized/minimized policies) and integration of newcomers.
 * @config is copied: the caller keeps ownership of its own structure.
 */
void                   tileflip_tiler_set_config   (TileflipTiler      *tiler,
                                                    const TileflipConfig *config);

gboolean               tileflip_tiler_tile         (TileflipTiler      *tiler,
                                                    GError            **error);
gboolean               tileflip_tiler_restore      (TileflipTiler      *tiler,
                                                    GError            **error);

gboolean               tileflip_tiler_is_tiled     (const TileflipTiler *tiler);

/* The workspace the tiler is currently bound to, or -1 when none yet.
 * Several workspaces can be tiled at once: each keeps its own state. */
gint                   tileflip_tiler_workspace     (const TileflipTiler *tiler);

/* Whether the tiling is active on @workspace, whatever the tiler's
 * current binding is: the button reflects the workspace the user is on. */
gboolean               tileflip_tiler_workspace_tiled (const TileflipTiler *tiler,
                                                     gint                workspace);
guint                  tileflip_tiler_n_saved      (const TileflipTiler *tiler);
const TileflipLayoutInfo *tileflip_tiler_get_layout (const TileflipTiler *tiler);

/* The live layout model: one entry per tiled window, valid while tiled. */
guint                  tileflip_tiler_n_placed     (const TileflipTiler *tiler);

/* Returns: (transfer none) the current model rectangle of the tiled
 * window at @index, and optionally its X window id. %NULL when out of
 * bounds. */
const TileflipRect    *tileflip_tiler_get_placed   (const TileflipTiler *tiler,
                                                   guint                index,
                                                   gulong              *out_xid);

/* The EWMH workarea (panels excluded) used by the last successful tile().
 * Valid after tile(); zeroed before. */
const TileflipRect    *tileflip_tiler_get_workarea (const TileflipTiler *tiler);

/*
 * Returns: (transfer full): a diagnostic dump (workarea, layout, saved
 * originals). Free with g_free().
 */
gchar                 *tileflip_tiler_dump         (const TileflipTiler *tiler)
                          G_GNUC_WARN_UNUSED_RESULT;

G_END_DECLS

#endif /* TILEFLIP_TILER_H */
