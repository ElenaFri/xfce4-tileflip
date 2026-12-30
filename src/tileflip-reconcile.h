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

/* Shared boundaries are matched within this tolerance, widened by the
 * layout spacing: with a gap, the two sides of a boundary are `gap` px
 * apart and still count as one shared line. */
#define TILEFLIP_RECONCILE_TOLERANCE_PX 4

/*
 * Adopts the real geometry of a window the window manager persistently
 * refused to size as its slot asked (its size hints clamped the request:
 * a maximum size, an aspect ratio, resize increments). The window keeps
 * exactly the geometry the WM gave it — the WM is the authority for its
 * size — but it re-anchors against the workarea boundary it could not
 * reach, so the residue moves to the interior where the neighbours
 * absorb it. Without the re-anchoring, a hint-constrained window left
 * permanent strips along the screen edges.
 *
 * The re-anchor only ever moves interior boundary lines in the direction
 * that makes their neighbours GAIN space: no minimum can be violated,
 * so there is no slack to consult.
 *
 * Same contract as tileflip_reconcile_resize() for @out_changed.
 *
 * Returns: TRUE when the model changed (the window and/or a neighbour
 *   ended up somewhere else than before).
 */
gboolean tileflip_reconcile_adopt (TileflipRect       *rects,
                                   guint               n,
                                   guint               adopted,
                                   const TileflipRect *actual,
                                   const TileflipRect *area,
                                   gint                min_width,
                                   gint                min_height,
                                   gint                gap,
                                   gboolean           *out_changed);

/*
 * Reconciles the layout after the user resized window @moved.
 *
 * @rects: (in/out) the current model, n rectangles with shared boundaries.
 * @user_rect: the geometry the user gave to @moved (may violate the
 *   constraints; the result is clamped to the area and to the minimum
 *   sizes of the neighbours sharing a moved edge — the user's edge then
 *   moves less than requested, never more).
 * @gap: the layout spacing: neighbouring edges are `gap` px apart and
 *   still follow each other; the spacing itself is preserved.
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
                                    gint                 gap,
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

/*
 * Integrates a new window into the layout: the largest rectangle is
 * split in half along its long axis; one half becomes the new window's
 * place, the other half stays with its window.
 *
 * @out_new_rect: (out) the place for the new window.
 * @out_split_index: (out) index of the window that gives the space.
 * @out_changed: (out, n entries) set for the split window.
 *
 * @gap keeps the layout spacing between the donor and the newcomer.
 *
 * Returns: %FALSE when no rectangle can be halved without violating the
 *   minimums — the caller then leaves the new window floating.
 */
gboolean tileflip_reconcile_add (TileflipRect       *rects,
                                 guint               n,
                                 gint                min_width,
                                 gint                min_height,
                                 gint                gap,
                                 TileflipRect       *out_new_rect,
                                 guint              *out_split_index,
                                 gboolean           *out_changed);

/*
 * Releases the place of a window that left the layout (closed, minimized,
 * fullscreen, moved away): the neighbour sharing the longest boundary with
 * it swallows its rectangle. Ties go to the left neighbour first, then the
 * one above, then right, then below — deterministic.
 *
 * @out_changed: (out, n entries) set for the swallowing neighbour, indexed
 *   in the array INCLUDING the removed entry (drop it afterwards).
 *
 * @gap: the layout spacing — the neighbour is found across the gap and the
 *   swallow covers the gap strip too, keeping the spacing with the
 *   windows beyond the removed one.
 *
 * Returns: %FALSE when there is no neighbour to swallow (nothing was
 *   changed) — the caller still drops the entry if it wants to.
 */
gboolean tileflip_reconcile_remove (TileflipRect        *rects,
                                    guint                n,
                                    guint                removed,
                                    gint                 gap,
                                    gboolean            *out_changed);

G_END_DECLS

#endif /* TILEFLIP_RECONCILE_H */
