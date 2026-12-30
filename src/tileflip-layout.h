/*
 * tileflip-layout.h
 *
 * Pure tiling layout computation. Given an available screen area and a
 * number of windows, produces a list of non-overlapping rectangles covering
 * the area. No X, no GTK — only arithmetic — so layouts can be unit-tested
 * headlessly.
 *
 * Layout rules:
 *   1 window : the whole area.
 *   2 windows: side by side (stacked if too narrow).
 *   3 windows: one large area plus two stacked smaller areas.
 *   4 windows: balanced 2x2 grid.
 *   5+       : adaptive grid that maximizes usable space (minimizes empty
 *              cells) while respecting minimum window dimensions.
 *
 * Copyright (c) 2026 The TileFlip authors
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef TILEFLIP_LAYOUT_H
#define TILEFLIP_LAYOUT_H

#include <glib.h>

#include "tileflip-config.h"

G_BEGIN_DECLS

/**
 * TileflipRect:
 *
 * A rectangle in screen coordinates, outer geometry.
 */
typedef struct _TileflipRect TileflipRect;

struct _TileflipRect
{
  gint x;
  gint y;
  gint width;
  gint height;
};

/**
 * TileflipLayoutInfo:
 *
 * Details about the computed layout, for diagnostics.
 */
typedef struct _TileflipLayoutInfo TileflipLayoutInfo;

struct _TileflipLayoutInfo
{
  guint rows;    /* grid rows used (1 for the n<=3 special layouts) */
  guint cols;    /* grid columns used */
  guint placed;  /* number of rectangles written */
};

/*
 * Computes the default (adaptive) layout: gap and margin of zero,
 * strategy %TILEFLIP_LAYOUT_ADAPTIVE. Kept for the historical callers;
 * everything configurable goes through tileflip_layout_compute_full().
 */
gboolean tileflip_layout_compute (const TileflipRect   *area,
                                  guint                 n_windows,
                                  gint                  min_width,
                                  gint                  min_height,
                                  TileflipRect         *out_rects,
                                  TileflipLayoutInfo   *info);

/*
 * Computes the layout with all the configurable preferences.
 *
 * @strategy: the arrangement type (see #TileflipLayoutStrategy).
 * @orientation: the direction, an independent axis (see
 *   #TileflipOrientation). It steers the %TILEFLIP_LAYOUT_SPLIT direction
 *   and the %TILEFLIP_LAYOUT_MASTER_STACK master side; the grid and the
 *   adaptive baseline ignore it.
 * @gap: pixels of free space between the tiled windows (and between the
 *   windows and the margin boundary), 0 for the compact historical look.
 * @margin: pixels of free space kept around the workarea before layout.
 *
 * The gap insets each rectangle on every side; the margin shrinks the
 * area first. Both are integer amounts, the odd pixel going to the
 * right/bottom.
 *
 * Returns: %TRUE and fills @out_rects on success. %FALSE when the
 * requested strategy cannot respect the minimum dimensions (nothing is
 * written).
 */
gboolean tileflip_layout_compute_full (const TileflipRect      *area,
                                       guint                    n_windows,
                                       TileflipLayoutStrategy   strategy,
                                       TileflipOrientation      orientation,
                                       gint                     gap,
                                       gint                     margin,
                                       gint                     min_width,
                                       gint                     min_height,
                                       TileflipRect            *out_rects,
                                       TileflipLayoutInfo      *info);

/* Rectangle helpers, also used by callers to verify layouts. */
gboolean tileflip_rect_overlaps  (const TileflipRect *a,
                                  const TileflipRect *b);
gboolean tileflip_rect_contains  (const TileflipRect *outer,
                                  const TileflipRect *inner);
gchar   *tileflip_rect_to_string (const TileflipRect *rect)
          G_GNUC_WARN_UNUSED_RESULT;

G_END_DECLS

#endif /* TILEFLIP_LAYOUT_H */
