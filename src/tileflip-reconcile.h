/*
 * tileflip-reconcile.h
 *
 * Pure geometry reconciliation for interactive tiling. Given the current
 * tiled layout (a set of rectangles with shared boundaries) and the new
 * geometry a user gave to one of the windows, compute the adjusted layout:
 *
 *  - a resize is honored as far as constraints allow, and the neighbours
 *    sharing a moved edge follow that edge (redistributing space), keeping
 *    the tiling gapless and non-overlapping;
 *  - a move repositions the window within the layout by swapping it with
 *    the window under its drop point, or snaps it back when dropped
 *    outside the layout.
 *
 * No X, no GTK: unit-testable headlessly.
 *
 * Copyright (c) 2026 The TileFlip authors
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef TILEFLIP_RECONCILE_H
#define TILEFLIP_RECONCILE_H

#include <glib.h>

#include "tileflip-layout.h"

G_BEGIN_DECLS

/* Shared boundaries are matched within this tolerance, so that rounding
 * or WM quirks do not break adjacency detection. */
#define TILEFLIP_RECONCILE_TOLERANCE_PX 4

/*
 * Reconciles the layout after the user resized window @moved.
 *
 * @rects: (in/out) the current model, n rectangles with shared boundaries.
 * @user_rect: the geometry the user gave to @moved (may violate the
 *   constraints; the result is clamped to the area and to the minimum
 *   sizes of the neighbours sharing a moved edge — the user's edge then
 *   moves less than requested, never more).
 * @out_changed: (out, n entries) set to TRUE for every window whose
 *   rectangle changed and that must therefore be re-positioned.
 *
 * Returns: TRUE when the layout changed.
 */
gboolean tileflip_reconcile_resize (TileflipRect        *rects,
                                    guint                n,
                                    guint                moved,
                                    const TileflipRect  *user_rect,
                                    const TileflipRect  *area,
                                    gint                 min_width,
                                    gint                 min_height,
                                    gboolean            *out_changed);

/*
 * Reconciles the layout after the user moved window @moved (size
 * unchanged). The drop point is the centre of @user_rect: when it falls
 * inside another tiled window, the two swap places; otherwise the window
 * snaps back to its model rectangle.
 *
 * Same contract as tileflip_reconcile_resize() for @out_changed.
 *
 * Returns: TRUE when the layout changed.
 */
gboolean tileflip_reconcile_move (TileflipRect        *rects,
                                  guint                n,
                                  guint                moved,
                                  const TileflipRect  *user_rect,
                                  gboolean            *out_changed);

G_END_DECLS

#endif /* TILEFLIP_RECONCILE_H */
