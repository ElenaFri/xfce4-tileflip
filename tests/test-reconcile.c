/*
 * test-reconcile.c
 *
 * Unit tests for the interactive-tiling geometry reconciliation
 * (tileflip-reconcile.*): resizes redistribute space to the neighbours
 * sharing a moved edge, minimum sizes and the area are respected, moves
 * swap windows or snap back, and the layout stays gapless.
 *
 * Copyright (c) 2026 The TileFlip authors
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <string.h>

#include <glib.h>

#include "tileflip-reconcile.h"

/* A 2x2 grid over a wide area, the classic four-window layout. */
#define AREA_X 0
#define AREA_Y 30
#define AREA_W 1872
#define AREA_H 1170
#define MIN_W 400
#define MIN_H 300

static void
make_grid_2x2 (TileflipRect rects[4])
{
  const TileflipRect area = { .x = AREA_X, .y = AREA_Y,
                              .width = AREA_W, .height = AREA_H };
  TileflipLayoutInfo info;

  g_assert_true (tileflip_layout_compute (&area, 4, MIN_W, MIN_H, rects, &info));
}

/* The tiling must stay gapless: no overlap and full coverage. */
static void
assert_tiling (const TileflipRect *rects,
               guint              n,
               const TileflipRect *area)
{
  guint i, j;

  for (i = 0; i < n; i++)
    {
      g_assert_true (tileflip_rect_contains (area, &rects[i]));
      g_assert_cmpint (rects[i].width, >=, MIN_W);
      g_assert_cmpint (rects[i].height, >=, MIN_H);

      for (j = 0; j < n; j++)
        {
          if (j != i)
            g_assert_false (tileflip_rect_overlaps (&rects[i], &rects[j]));
        }
    }

  /* Full coverage: the sum of the areas equals the workarea. */
  {
    gint total = 0;

    for (i = 0; i < n; i++)
      total += rects[i].width * rects[i].height;

    g_assert_cmpint (total, ==, area->width * area->height);
  }
}

static const TileflipRect THE_AREA = { .x = AREA_X, .y = AREA_Y,
                                       .width = AREA_W, .height = AREA_H };

/* Growing a window to the right shifts and shrinks its right neighbour. */
static void
test_resize_grow_right (void)
{
  TileflipRect rects[4];
  gboolean changed[4] = { FALSE };

  make_grid_2x2 (rects);

  TileflipRect user = rects[0];
  user.width += 100;

  g_assert_true (tileflip_reconcile_resize (rects, 4, 0, &user, &THE_AREA,
                                            MIN_W, MIN_H, 0, changed));
  assert_tiling (rects, 4, &THE_AREA);

  /* The user's window grew by the requested amount... */
  g_assert_cmpint (rects[0].width, ==, 1872 / 2 + 100);
  /* ...the whole column boundary moved: the top-right neighbour shrank
   * and shifted, the bottom-left one grew, the bottom-right one followed
   * the line. */
  g_assert_cmpint (rects[1].x, ==, rects[0].x + rects[0].width);
  g_assert_cmpint (rects[1].width, ==, 1872 / 2 - 100);
  g_assert_cmpint (rects[2].width, ==, 1872 / 2 + 100);
  g_assert_cmpint (rects[3].x, ==, rects[1].x);
  g_assert_cmpint (rects[3].width, ==, rects[1].width);

  g_assert_true (changed[0]);
  g_assert_true (changed[1]);
  g_assert_true (changed[2]);
  g_assert_true (changed[3]);
}

/*
 * Resizing through a spacing: with a gap, the two sides of a shared
 * boundary are `gap` px apart and still count as ONE line. The neighbour
 * follows the dragged edge and the spacing itself is preserved.
 */
static void
test_resize_through_gap (void)
{
  TileflipRect rects[2];
  TileflipRect user;
  gboolean changed[2] = { FALSE };
  const gint gap = 24;

  /* Two gapped windows: each inset gap/2 from its slot and from the area. */
  rects[0] = (TileflipRect) { .x = AREA_X + gap / 2, .y = AREA_Y + gap / 2,
                             .width = AREA_W / 2 - gap,
                             .height = AREA_H - gap };
  rects[1] = (TileflipRect) { .x = AREA_X + AREA_W / 2 + gap / 2,
                             .y = AREA_Y + gap / 2,
                             .width = AREA_W - AREA_W / 2 - gap,
                             .height = AREA_H - gap };

  /* The user drags the left window's right edge 100 px into the gap. */
  user = rects[0];
  user.width += 100;

  g_assert_true (tileflip_reconcile_resize (rects, 2, 0, &user, &THE_AREA,
                                            MIN_W, MIN_H, gap, changed));

  /* The dragged window grew by the requested amount. */
  g_assert_cmpint (rects[0].width, ==, AREA_W / 2 - gap + 100);

  /* The neighbour followed through the gap... */
  g_assert_cmpint (rects[1].x, ==, rects[0].x + rects[0].width + gap);
  g_assert_cmpint (rects[1].width, ==, AREA_W - AREA_W / 2 - gap - 100);

  /* ...the spacing is exactly preserved between the two... */
  g_assert_cmpint (rects[1].x - (rects[0].x + rects[0].width), ==, gap);
  /* ...and with the area edges. */
  g_assert_cmpint (rects[0].x - AREA_X, ==, gap / 2);
  g_assert_cmpint (AREA_X + AREA_W - (rects[1].x + rects[1].width), ==, gap / 2);

  g_assert_false (tileflip_rect_overlaps (&rects[0], &rects[1]));
  g_assert_true (tileflip_rect_contains (&THE_AREA, &rects[0]));
  g_assert_true (tileflip_rect_contains (&THE_AREA, &rects[1]));

  g_assert_true (changed[0]);
  g_assert_true (changed[1]);
}

/*
 * A resize limited by a neighbour's minimum: the edge moves only as far as
 * the neighbour can shrink.
 */
static void
test_resize_clamped_by_neighbour_minimum (void)
{
  TileflipRect rects[2];
  TileflipRect user;
  gboolean changed[2] = { FALSE };

  /* Two windows side by side: 936 and 936 wide. */
  g_assert_true (tileflip_layout_compute (&THE_AREA, 2, MIN_W, MIN_H, rects, NULL));

  /* Ask for +9999: the right window can only give 936 - 400 = 536. */
  user = rects[0];
  user.width += 9999;

  g_assert_true (tileflip_reconcile_resize (rects, 2, 0, &user, &THE_AREA,
                                            MIN_W, MIN_H, 0, changed));
  assert_tiling (rects, 2, &THE_AREA);

  g_assert_cmpint (rects[0].width, ==, 936 + 536);
  g_assert_cmpint (rects[1].width, ==, MIN_W);
  g_assert_cmpint (rects[1].x, ==, rects[0].x + rects[0].width);
}

/* A resize beyond the area is clamped to the area. */
static void
test_resize_clamped_to_area (void)
{
  TileflipRect rects[2];
  TileflipRect user;
  gboolean changed[2] = { FALSE };

  g_assert_true (tileflip_layout_compute (&THE_AREA, 2, MIN_W, MIN_H, rects, NULL));

  user = rects[0];
  user.x -= 500;         /* left edge way out of the area */
  user.width += 500;
  user.height += 500;    /* bottom edge way out of the area */

  g_assert_true (tileflip_reconcile_resize (rects, 2, 0, &user, &THE_AREA,
                                            MIN_W, MIN_H, 0, changed));
  assert_tiling (rects, 2, &THE_AREA);

  g_assert_cmpint (rects[0].x, ==, AREA_X);
  g_assert_cmpint (rects[0].height, ==, AREA_H);
}

/*
 * A window that cannot take its slot (an X11 size hint clamped it: the
 * window manager landed it smaller) keeps its constrained geometry — but
 * the neighbours must absorb the freed space where they can, and never
 * detach from the workarea boundary: the freed strip nobody can take
 * belongs to the constrained window alone, not to the whole row.
 */
static void
test_resize_constrained_keeps_neighbour_attached (void)
{
  TileflipRect rects[2];
  TileflipRect user;
  gboolean changed[2] = { FALSE };

  /* Two windows side by side, both filling the workarea height. */
  g_assert_true (tileflip_layout_compute (&THE_AREA, 2, MIN_W, MIN_H, rects, NULL));

  /* The left window is constrained to 400x300 by its size hints. */
  user = rects[0];
  user.width = 400;
  user.height = 300;

  g_assert_true (tileflip_reconcile_resize (rects, 2, 0, &user, &THE_AREA,
                                            MIN_W, MIN_H, 0, changed));

  /* The constrained window keeps exactly what the window manager gave. */
  g_assert_cmpint (rects[0].width, ==, 400);
  g_assert_cmpint (rects[0].height, ==, 300);
  g_assert_cmpint (rects[0].x, ==, AREA_X);
  g_assert_cmpint (rects[0].y, ==, AREA_Y);

  /* The neighbour took the freed width... */
  g_assert_cmpint (rects[1].x, ==, AREA_X + 400);
  g_assert_cmpint (rects[1].width, ==, AREA_W - 400);
  /* ...and stayed attached to the workarea bottom: the height the
   * constrained window could not take belongs to nobody, the neighbour
   * keeps filling everything it can. */
  g_assert_cmpint (rects[1].y, ==, AREA_Y);
  g_assert_cmpint (rects[1].height, ==, AREA_H);

  g_assert_false (tileflip_rect_overlaps (&rects[0], &rects[1]));
  g_assert_true (tileflip_rect_contains (&THE_AREA, &rects[0]));
  g_assert_true (tileflip_rect_contains (&THE_AREA, &rects[1]));

  g_assert_true (changed[0]);
  g_assert_true (changed[1]);
}

/*
 * A hint-constrained window is adopted: it keeps its real geometry but
 * re-anchors against the area boundary it missed, and the neighbour
 * absorbs the residue (no strip stays along the screen edge).
 */
static void
test_adopt_constrained_reanchors_right (void)
{
  TileflipRect rects[2];
  TileflipRect actual;
  gboolean changed[2] = { FALSE };

  /* Two side-by-side windows: 936 and 936 wide. */
  g_assert_true (tileflip_layout_compute (&THE_AREA, 2, MIN_W, MIN_H, rects, NULL));

  /* The right one lands 9 px short of the right boundary (a character
   * grid refused the width) and 15 px short of the bottom. */
  actual = rects[1];
  actual.width -= 9;
  actual.height -= 15;

  g_assert_true (tileflip_reconcile_adopt (rects, 2, 1, &actual, &THE_AREA, MIN_W, MIN_H, 0,
                                           changed));

  /* The constrained window keeps the size the WM gave it... */
  g_assert_cmpint (rects[1].width, ==, 936 - 9);
  g_assert_cmpint (rects[1].height, ==, 1170 - 15);
  /* ...but is pushed against the right boundary: no right strip. */
  g_assert_cmpint (rects[1].x + rects[1].width, ==, AREA_X + AREA_W);
  /* Its left interior edge follows: the left neighbour absorbed the 9 px. */
  g_assert_cmpint (rects[0].width, ==, 936 + 9);
  g_assert_cmpint (rects[1].x, ==, rects[0].x + rects[0].width);
  /* The bottom strip stays under the constrained window alone: its
   * slot top touches the area top, so nothing can be re-anchored. */
  g_assert_cmpint (rects[0].height, ==, AREA_H);

  g_assert_false (tileflip_rect_overlaps (&rects[0], &rects[1]));

  g_assert_true (changed[0]);
  g_assert_true (changed[1]);
}

/*
 * The same re-anchoring vertically: a stacked window short of the
 * workarea bottom is pushed down, the window above absorbs the residue.
 */
static void
test_adopt_constrained_reanchors_bottom (void)
{
  TileflipRect rects[2];
  TileflipRect actual;
  gboolean changed[2] = { FALSE };

  /* Two full-width stacked windows. */
  rects[0] = (TileflipRect) { .x = AREA_X, .y = AREA_Y,
                             .width = AREA_W, .height = AREA_H / 2 };
  rects[1] = (TileflipRect) { .x = AREA_X, .y = AREA_Y + AREA_H / 2,
                             .width = AREA_W, .height = AREA_H - AREA_H / 2 };

  /* The bottom one lands 15 px short of the workarea bottom. */
  actual = rects[1];
  actual.height -= 15;

  g_assert_true (tileflip_reconcile_adopt (rects, 2, 1, &actual, &THE_AREA, MIN_W, MIN_H, 0,
                                           changed));

  g_assert_cmpint (rects[1].height, ==, actual.height);
  g_assert_cmpint (rects[1].y + rects[1].height, ==, AREA_Y + AREA_H);
  /* The interior boundary followed down: the top window absorbed. */
  g_assert_cmpint (rects[0].height, ==, AREA_H / 2 + 15);
  g_assert_cmpint (rects[1].y, ==, rects[0].y + rects[0].height);

  g_assert_false (tileflip_rect_overlaps (&rects[0], &rects[1]));
}

/*
 * The LEFT window is the constrained one: anchored at the left area edge,
 * its interior right edge falls short. No re-anchoring is needed — the
 * right neighbour simply grows left to absorb the freed space.
 */
static void
test_adopt_left_window_neighbour_grows (void)
{
  TileflipRect rects[2];
  TileflipRect actual;
  gboolean changed[2] = { FALSE };

  g_assert_true (tileflip_layout_compute (&THE_AREA, 2, MIN_W, MIN_H, rects, NULL));

  /* The left window lands 20 px narrower; its left edge stays on the area
   * boundary, its right (interior) edge falls short. */
  actual = rects[0];
  actual.width -= 20;

  g_assert_true (tileflip_reconcile_adopt (rects, 2, 0, &actual, &THE_AREA, MIN_W, MIN_H, 0,
                                           changed));

  /* The constrained window keeps its size, still anchored left. */
  g_assert_cmpint (rects[0].x, ==, AREA_X);
  g_assert_cmpint (rects[0].width, ==, 936 - 20);
  /* The right neighbour grew left to the shared boundary: no gap. */
  g_assert_cmpint (rects[1].x, ==, rects[0].x + rects[0].width);
  g_assert_cmpint (rects[1].x + rects[1].width, ==, AREA_X + AREA_W);
  g_assert_cmpint (rects[1].width, ==, 936 + 20);

  g_assert_false (tileflip_rect_overlaps (&rects[0], &rects[1]));
  g_assert_true (changed[1]);
}

/*
 * The TOP window is the constrained one in a stacked layout: its interior
 * bottom edge falls short and the window below grows up to absorb it.
 */
static void
test_adopt_top_window_neighbour_grows (void)
{
  TileflipRect rects[2];
  TileflipRect actual;
  gboolean changed[2] = { FALSE };

  rects[0] = (TileflipRect) { .x = AREA_X, .y = AREA_Y,
                             .width = AREA_W, .height = AREA_H / 2 };
  rects[1] = (TileflipRect) { .x = AREA_X, .y = AREA_Y + AREA_H / 2,
                             .width = AREA_W, .height = AREA_H - AREA_H / 2 };

  /* The top window lands 18 px shorter; its bottom (interior) edge
   * falls short. */
  actual = rects[0];
  actual.height -= 18;

  g_assert_true (tileflip_reconcile_adopt (rects, 2, 0, &actual, &THE_AREA, MIN_W, MIN_H, 0,
                                           changed));

  g_assert_cmpint (rects[0].y, ==, AREA_Y);
  g_assert_cmpint (rects[0].height, ==, AREA_H / 2 - 18);
  /* The bottom neighbour grew up to the shared boundary: no gap. */
  g_assert_cmpint (rects[1].y, ==, rects[0].y + rects[0].height);
  g_assert_cmpint (rects[1].y + rects[1].height, ==, AREA_Y + AREA_H);

  g_assert_false (tileflip_rect_overlaps (&rects[0], &rects[1]));
  g_assert_true (changed[1]);
}

/*
 * A window spanning the whole area width cannot re-anchor
 * horizontally: reality is adopted as-is, no neighbour is touched.
 */
static void
test_adopt_full_width_keeps_reality (void)
{
  TileflipRect rects[1];
  TileflipRect actual;
  gboolean changed[1] = { FALSE };

  rects[0] = THE_AREA;

  actual = rects[0];
  actual.height -= 15;

  g_assert_true (tileflip_reconcile_adopt (rects, 1, 0, &actual, &THE_AREA, MIN_W, MIN_H, 0,
                                           changed));

  g_assert_cmpint (rects[0].height, ==, AREA_H - 15);
  g_assert_cmpint (rects[0].y, ==, AREA_Y);
  g_assert_true (changed[0]);
}

/* Shrinking a window hands the freed space to its neighbour. */
static void
test_resize_shrink_gives_space_to_neighbour (void)
{
  TileflipRect rects[2];
  TileflipRect user;
  gboolean changed[2] = { FALSE };

  g_assert_true (tileflip_layout_compute (&THE_AREA, 2, MIN_W, MIN_H, rects, NULL));

  user = rects[0];
  user.width -= 200;

  g_assert_true (tileflip_reconcile_resize (rects, 2, 0, &user, &THE_AREA,
                                            MIN_W, MIN_H, 0, changed));
  assert_tiling (rects, 2, &THE_AREA);

  g_assert_cmpint (rects[0].width, ==, 936 - 200);
  g_assert_cmpint (rects[1].x, ==, rects[0].x + rects[0].width);
  g_assert_cmpint (rects[1].width, ==, 936 + 200);
}

/*
 * A corner drag moves two edges at once: both neighbours adjust, and the
 * shared boundaries stay exact.
 */
static void
test_resize_corner_drag (void)
{
  TileflipRect rects[4];
  TileflipRect user;
  gboolean changed[4] = { FALSE };

  make_grid_2x2 (rects);

  /* Grow to the right and to the bottom. */
  user = rects[0];
  user.width += 80;
  user.height += 60;

  g_assert_true (tileflip_reconcile_resize (rects, 4, 0, &user, &THE_AREA,
                                            MIN_W, MIN_H, 0, changed));
  assert_tiling (rects, 4, &THE_AREA);

  g_assert_cmpint (rects[0].width, ==, 1872 / 2 + 80);
  g_assert_cmpint (rects[0].height, ==, 1170 / 2 + 60);

  /* The column line moved for the whole grid... */
  g_assert_cmpint (rects[1].x, ==, rects[0].x + rects[0].width);
  g_assert_cmpint (rects[1].width, ==, 1872 / 2 - 80);
  /* ...and the row line too: the top-right window grew down and the
   * bottom row shifted. */
  g_assert_cmpint (rects[1].height, ==, 1170 / 2 + 60);
  g_assert_cmpint (rects[2].y, ==, rects[0].y + rects[0].height);
  g_assert_cmpint (rects[2].height, ==, 1170 / 2 - 60);
  g_assert_cmpint (rects[2].width, ==, 1872 / 2 + 80);
  g_assert_cmpint (rects[3].x, ==, rects[1].x);
  g_assert_cmpint (rects[3].y, ==, rects[2].y);
  g_assert_cmpint (rects[3].width, ==, rects[1].width);
  g_assert_cmpint (rects[3].height, ==, rects[2].height);

  g_assert_true (changed[0] && changed[1] && changed[2] && changed[3]);
}

/*
 * Moving an interior boundary line moves it for the whole grid: dragging
 * the top-right window's left edge shifts the bottom-right window too.
 */
static void
test_resize_line_moves_whole_boundary (void)
{
  TileflipRect rects[4];
  TileflipRect user;
  gboolean changed[4] = { FALSE };

  make_grid_2x2 (rects);

  /* Shrink the top-right window from the left by 40. */
  user = rects[1];
  user.x += 40;

  g_assert_true (tileflip_reconcile_resize (rects, 4, 1, &user, &THE_AREA,
                                            MIN_W, MIN_H, 0, changed));
  assert_tiling (rects, 4, &THE_AREA);

  /* The whole vertical boundary moved right by 40. */
  g_assert_cmpint (rects[0].width, ==, 1872 / 2 + 40);
  g_assert_cmpint (rects[2].width, ==, 1872 / 2 + 40);
  g_assert_cmpint (rects[1].x, ==, 1872 / 2 + 40);
  g_assert_cmpint (rects[3].x, ==, 1872 / 2 + 40);
  g_assert_cmpint (rects[1].width, ==, 1872 / 2 - 40);
  g_assert_cmpint (rects[3].width, ==, 1872 / 2 - 40);

  g_assert_true (changed[0] && changed[1] && changed[2] && changed[3]);
}

/* Growing a window leftward shrinks the neighbours on its left. */
static void
test_resize_grow_left_shrinks_neighbours (void)
{
  TileflipRect rects[4];
  TileflipRect user;
  gboolean changed[4] = { FALSE };

  make_grid_2x2 (rects);

  /* Grow the top-right window 200 px to the left. */
  user = rects[1];
  user.x -= 200;
  user.width += 200;

  g_assert_true (tileflip_reconcile_resize (rects, 4, 1, &user, &THE_AREA,
                                            MIN_W, MIN_H, 0, changed));
  assert_tiling (rects, 4, &THE_AREA);

  /* The left column shrank, the right one grew. */
  g_assert_cmpint (rects[0].width, ==, 1872 / 2 - 200);
  g_assert_cmpint (rects[2].width, ==, 1872 / 2 - 200);
  g_assert_cmpint (rects[1].x, ==, 1872 / 2 - 200);
  g_assert_cmpint (rects[1].width, ==, 1872 / 2 + 200);
  g_assert_cmpint (rects[3].x, ==, rects[1].x);
  g_assert_cmpint (rects[3].width, ==, rects[1].width);

  g_assert_true (changed[0] && changed[1] && changed[2] && changed[3]);
}

/* Growing a window upward shrinks the neighbours above it. */
static void
test_resize_grow_up_shrinks_neighbours (void)
{
  TileflipRect rects[4];
  TileflipRect user;
  gboolean changed[4] = { FALSE };

  make_grid_2x2 (rects);

  /* Grow the bottom-left window 150 px upward. */
  user = rects[2];
  user.y -= 150;
  user.height += 150;

  g_assert_true (tileflip_reconcile_resize (rects, 4, 2, &user, &THE_AREA,
                                            MIN_W, MIN_H, 0, changed));
  assert_tiling (rects, 4, &THE_AREA);

  /* The top row shrank, the bottom one grew. */
  g_assert_cmpint (rects[0].height, ==, 1170 / 2 - 150);
  g_assert_cmpint (rects[1].height, ==, rects[0].height);
  g_assert_cmpint (rects[2].y, ==, rects[0].y + rects[0].height);
  g_assert_cmpint (rects[2].height, ==, 1170 / 2 + 150);
  g_assert_cmpint (rects[3].y, ==, rects[2].y);
  g_assert_cmpint (rects[3].height, ==, rects[2].height);

  g_assert_true (changed[0] && changed[1] && changed[2] && changed[3]);
}

/*
 * When two windows share the moved edge (the large window of the
 * three-window layout), both follow it.
 */
static void
test_resize_edge_shared_by_two_windows (void)
{
  TileflipRect rects[3];
  TileflipRect user;
  gboolean changed[3] = { FALSE };

  g_assert_true (tileflip_layout_compute (&THE_AREA, 3, MIN_W, MIN_H, rects, NULL));

  /* rects[0] is the large left area; its right edge is shared by the two
   * stacked windows on the right. */
  {
    const gint width_before = rects[1].width;

    user = rects[0];
    user.width += 50;

    g_assert_true (tileflip_reconcile_resize (rects, 3, 0, &user, &THE_AREA,
                                              MIN_W, MIN_H, 0, changed));
    assert_tiling (rects, 3, &THE_AREA);

    g_assert_cmpint (rects[1].x, ==, rects[0].x + rects[0].width);
    g_assert_cmpint (rects[2].x, ==, rects[0].x + rects[0].width);
    g_assert_cmpint (rects[1].width, ==, width_before - 50);
    g_assert_cmpint (rects[1].width, ==, rects[2].width);
  }
}

/* Moving a window onto another swaps them. */
static void
test_move_swaps_windows (void)
{
  TileflipRect rects[2];
  TileflipRect user;
  gboolean changed[2] = { FALSE };
  TileflipRect expected_a, expected_b;

  g_assert_true (tileflip_layout_compute (&THE_AREA, 2, MIN_W, MIN_H, rects, NULL));

  expected_a = rects[1];
  expected_b = rects[0];

  /* The user drags window 0 over window 1 (same size, new position). */
  user = rects[0];
  user.x = rects[1].x + 10;
  user.y = rects[1].y + 10;

  g_assert_true (tileflip_reconcile_move (rects, 2, 0, &user, changed));
  assert_tiling (rects, 2, &THE_AREA);

  g_assert_cmpint (rects[0].x, ==, expected_a.x);
  g_assert_cmpint (rects[0].y, ==, expected_a.y);
  g_assert_cmpint (rects[1].x, ==, expected_b.x);
  g_assert_cmpint (rects[1].y, ==, expected_b.y);

  g_assert_true (changed[0]);
  g_assert_true (changed[1]);
}

/* Dropping a window outside the layout snaps it back. */
static void
test_move_outside_snaps_back (void)
{
  TileflipRect rects[2];
  TileflipRect user;
  gboolean changed[2] = { FALSE };

  g_assert_true (tileflip_layout_compute (&THE_AREA, 2, MIN_W, MIN_H, rects, NULL));

  /* Dropped far beyond the area: no tiled window contains the centre. */
  user = rects[0];
  user.x = AREA_X + AREA_W + 500;
  user.y = AREA_Y + AREA_H + 500;

  g_assert_true (tileflip_reconcile_move (rects, 2, 0, &user, changed));
  assert_tiling (rects, 2, &THE_AREA);

  /* The layout is untouched: the window is snapped back to its model. */
  g_assert_cmpint (rects[0].x, ==, AREA_X);
  g_assert_cmpint (rects[0].y, ==, AREA_Y);
  g_assert_true (changed[0]);
  g_assert_false (changed[1]);
}

/* A no-op change (identical geometry) reports no change. */
static void
test_no_change_is_noop (void)
{
  TileflipRect rects[2];
  gboolean changed[2] = { FALSE };
  TileflipRect rects_before[2];

  g_assert_true (tileflip_layout_compute (&THE_AREA, 2, MIN_W, MIN_H, rects, NULL));
  rects_before[0] = rects[0];
  rects_before[1] = rects[1];

  g_assert_false (tileflip_reconcile_resize (rects, 2, 0, &rects[0], &THE_AREA,
                                              MIN_W, MIN_H, 0, changed));
  g_assert_false (tileflip_reconcile_move (rects, 2, 0, &rects[0], changed));

  g_assert_cmpint (rects[0].x, ==, rects_before[0].x);
  g_assert_cmpint (rects[0].width, ==, rects_before[0].width);
  g_assert_false (changed[0] || changed[1]);
}

/* A new window takes half of the largest rectangle, along its long axis. */
static void
test_add_splits_largest (void)
{
  TileflipRect rects[3];
  TileflipRect new_rect;
  guint        split_index = G_MAXUINT;
  gboolean     changed[3] = { FALSE };
  TileflipRect model[4]; /* the layout after integration */

  /* 3-window layout: 936x1170 large area + two stacked 936x585. */
  g_assert_true (tileflip_layout_compute (&THE_AREA, 3, MIN_W, MIN_H, rects, NULL));

  g_assert_true (tileflip_reconcile_add (rects, 3, MIN_W, MIN_H, 0,
                                          &new_rect, &split_index, changed));

  /* The largest area (index 0, 936x1170) is the one split — along its long
   * axis, the height, so the new place is stacked below it. */
  g_assert_cmpuint (split_index, ==, 0);
  g_assert_true (changed[0]);
  g_assert_false (changed[1] || changed[2]);

  /* The two halves partition the old rectangle exactly. */
  g_assert_cmpint (rects[0].x, ==, AREA_X);
  g_assert_cmpint (rects[0].width, ==, 936);
  g_assert_cmpint (rects[0].height, ==, 1170 / 2);
  g_assert_cmpint (new_rect.x, ==, rects[0].x);
  g_assert_cmpint (new_rect.width, ==, rects[0].width);
  g_assert_cmpint (new_rect.y, ==, AREA_Y + 1170 / 2);
  g_assert_cmpint (new_rect.height, ==, 1170 - 1170 / 2);

  /* The integrated layout is still gapless. */
  model[0] = rects[0];
  model[1] = rects[1];
  model[2] = rects[2];
  model[3] = new_rect;
  assert_tiling (model, 4, &THE_AREA);
}

/* Equal areas: the lowest index is split (deterministic). */
static void
test_add_tie_splits_lowest_index (void)
{
  TileflipRect rects[2];
  TileflipRect new_rect;
  guint        split_index = G_MAXUINT;
  gboolean     changed[2] = { FALSE };

  g_assert_true (tileflip_layout_compute (&THE_AREA, 2, MIN_W, MIN_H, rects, NULL));

  g_assert_true (tileflip_reconcile_add (rects, 2, MIN_W, MIN_H, 0,
                                          &new_rect, &split_index, changed));
  g_assert_cmpuint (split_index, ==, 0);
}

/* Nothing can be split without violating a minimum: the add is refused. */
static void
test_add_infeasible (void)
{
  TileflipRect new_rect;
  guint        split_index = G_MAXUINT;
  gboolean     changed[2] = { FALSE };
  TileflipRect tiny = { .x = 0, .y = 0, .width = 800, .height = 500 };
  TileflipRect halves[2];

  /* A 800x500 area with two 400x500 windows: the layout is feasible, but
   * neither window can be halved without violating the 400x300 minimum. */
  g_assert_true (tileflip_layout_compute (&tiny, 2, 400, 300, halves, NULL));

  g_assert_false (tileflip_reconcile_add (halves, 2, 400, 300, 0,
                                           &new_rect, &split_index, changed));
}

/*
 * A window leaving the layout is swallowed by the neighbour sharing the
 * longest boundary with it — found ACROSS the spacing, and the swallow
 * covers the gap strip too so the spacing with the windows beyond is
 * preserved.
 */
static void
test_remove_through_gap (void)
{
  TileflipRect rects[2];
  gboolean changed[2] = { FALSE };
  const gint gap = 24;

  rects[0] = (TileflipRect) { .x = AREA_X + gap / 2, .y = AREA_Y + gap / 2,
                             .width = AREA_W / 2 - gap,
                             .height = AREA_H - gap };
  rects[1] = (TileflipRect) { .x = AREA_X + AREA_W / 2 + gap / 2,
                             .y = AREA_Y + gap / 2,
                             .width = AREA_W - AREA_W / 2 - gap,
                             .height = AREA_H - gap };

  g_assert_true (tileflip_reconcile_remove (rects, 2, 1, gap, changed));

  /* The left window swallowed the removed one AND the gap strip, ending
   * exactly at the removed window's far edge. */
  g_assert_cmpint (rects[0].width, ==,
                   (AREA_W / 2 - gap) + gap + (AREA_W - AREA_W / 2 - gap));
  g_assert_cmpint (rects[0].x + rects[0].width,
                   ==, AREA_X + AREA_W - gap / 2);
  g_assert_true (changed[0]);
}

/*
 * A newcomer is integrated with the layout spacing kept between it and
 * the window that gives the space.
 */
static void
test_add_keeps_gap_with_donor (void)
{
  TileflipRect rects[1];
  TileflipRect new_rect;
  guint        split_index = G_MAXUINT;
  gboolean     changed[1] = { FALSE };
  const gint   gap = 24;

  rects[0] = (TileflipRect) { .x = AREA_X, .y = AREA_Y,
                             .width = AREA_W, .height = AREA_H / 2 };

  g_assert_true (tileflip_reconcile_add (rects, 1, MIN_W, MIN_H, gap,
                                         &new_rect, &split_index, changed));

  /* A vertical split (the window is wider than tall): the donor keeps the
   * left half minus half the spacing, the newcomer takes the right half
   * minus half the spacing — gap between them. */
  g_assert_cmpint (rects[0].width, ==, AREA_W / 2 - gap / 2);
  g_assert_cmpint (new_rect.x, ==, AREA_X + AREA_W / 2 + gap / 2);
  g_assert_cmpint (new_rect.width, ==, AREA_W - AREA_W / 2 - gap / 2);
  g_assert_cmpint (new_rect.x - (rects[0].x + rects[0].width), ==, gap);

  g_assert_cmpuint (split_index, ==, 0);
  g_assert_true (changed[0]);
}

/*
 * A window leaving the layout is swallowed by the neighbour sharing the
 * longest boundary with it.
 */
static void
test_remove_neighbour_swallows (void)
{
  TileflipRect rects[4];
  gboolean changed[4] = { FALSE };
  TileflipRect model[3];
  TileflipRect before;

  make_grid_2x2 (rects);
  before = rects[0];

  /* Remove the top-left window: its right neighbour shares a 585 px
   * boundary, its bottom neighbour a 936 px one — the bottom one, sharing
   * the longer boundary, swallows the freed space. */
  g_assert_true (tileflip_reconcile_remove (rects, 4, 0, 0, changed));

  g_assert_cmpint (rects[2].y, ==, before.y); /* swallowed, grew up */
  g_assert_cmpint (rects[2].height, ==, AREA_H);
  g_assert_cmpint (rects[2].x, ==, before.x);
  g_assert_cmpint (rects[2].width, ==, 1872 / 2);
  g_assert_true (changed[2]);
  g_assert_false (changed[1] || changed[3]);

  /* Dropping the removed entry keeps the layout gapless. */
  model[0] = rects[1];
  model[1] = rects[2];
  model[2] = rects[3];
  assert_tiling (model, 3, &THE_AREA);
}

/* The neighbour with the longest shared boundary wins. */
static void
test_remove_longest_boundary_wins (void)
{
  TileflipRect rects[3];
  gboolean changed[3] = { FALSE };
  TileflipRect model[2];

  /* 3-window layout: remove the top-right stacked window. Its neighbours:
   * the large area on the left (shares its full height, 585 of overlap) and
   * the bottom-right window (shares the full width, 936). The bottom
   * neighbour shares the longer boundary. */
  g_assert_true (tileflip_layout_compute (&THE_AREA, 3, MIN_W, MIN_H, rects, NULL));

  g_assert_true (tileflip_reconcile_remove (rects, 3, 1, 0, changed));

  /* The bottom-right window swallowed it, growing up. */
  g_assert_cmpint (rects[2].y, ==, AREA_Y);
  g_assert_cmpint (rects[2].height, ==, AREA_H);
  g_assert_true (changed[2]);
  g_assert_false (changed[0]);

  model[0] = rects[0];
  model[1] = rects[2];
  assert_tiling (model, 2, &THE_AREA);
}

/* Removing the only window changes nothing. */
static void
test_remove_single_window (void)
{
  TileflipRect rects[1];
  gboolean changed[1] = { FALSE };

  rects[0] = THE_AREA;

  g_assert_false (tileflip_reconcile_remove (rects, 1, 0, 0, changed));
  g_assert_false (changed[0]);
}

/*
 * When several windows share the winning side, each extends over its own
 * stretch of the freed space: removing the large window of the three-window
 * layout lets both stacked windows grow left.
 */
static void
test_remove_multi_neighbour_side (void)
{
  TileflipRect rects[3];
  gboolean changed[3] = { FALSE };
  TileflipRect model[2];

  g_assert_true (tileflip_layout_compute (&THE_AREA, 3, MIN_W, MIN_H, rects, NULL));

  /* Remove the large left area (index 0). */
  g_assert_true (tileflip_reconcile_remove (rects, 3, 0, 0, changed));

  /* Both stacked windows on the right extended to the left edge... */
  g_assert_cmpint (rects[1].x, ==, AREA_X);
  g_assert_cmpint (rects[2].x, ==, AREA_X);
  g_assert_cmpint (rects[1].width, ==, AREA_W);
  g_assert_cmpint (rects[2].width, ==, AREA_W);
  /* ...each over its own stretch: still stacked, no overlap. */
  g_assert_cmpint (rects[2].y, ==, rects[1].y + rects[1].height);
  g_assert_true (changed[1] && changed[2]);

  model[0] = rects[1];
  model[1] = rects[2];
  assert_tiling (model, 2, &THE_AREA);
}

/*
 * A neighbour wider than the removed window must NOT swallow it (its
 * extension would cover other windows). Regression test for the case
 * found on the Xvfb bench: removing a window placed on top of a
 * full-width row.
 */
static void
test_remove_wider_neighbour_does_not_swallow (void)
{
  /* Left half on top, another window on its right, full-width row below:
   *   +--------+--------+
   *   |   B    |   A    |
   *   +--------+--------+
   *   |       C        |
   *   +-----------------+ */
  TileflipRect rects[3];
  gboolean changed[3] = { FALSE };
  TileflipRect model[2];

  rects[0] = (TileflipRect) { .x = AREA_X,     .y = AREA_Y,  .width = 936,  .height = 585 }; /* B */
  rects[1] = (TileflipRect) { .x = AREA_X + 936, .y = AREA_Y, .width = 936, .height = 585 }; /* A */
  rects[2] = (TileflipRect) { .x = AREA_X,     .y = AREA_Y + 585, .width = AREA_W, .height = 585 }; /* C */

  /* Remove A: C shares 936 px below but is wider than A — disqualified;
   * B shares 585 px on the left and swallows. */
  g_assert_true (tileflip_reconcile_remove (rects, 3, 1, 0, changed));

  g_assert_cmpint (rects[0].width, ==, AREA_W);  /* B extended over A */
  g_assert_cmpint (rects[0].height, ==, 585);
  g_assert_cmpint (rects[2].y, ==, AREA_Y + 585); /* C untouched */
  g_assert_cmpint (rects[2].height, ==, 585);

  g_assert_true (changed[0]);
  g_assert_false (changed[2]);

  g_assert_true (changed[0]);
  g_assert_false (changed[2]);

  model[0] = rects[0];
  model[1] = rects[2];
  assert_tiling (model, 2, &THE_AREA);
}

/*
 * A window removed from BELOW another one: the neighbour above swallows
 * its space, extending down.
 */
static void
test_remove_neighbour_above_swallows (void)
{
  TileflipRect rects[2];
  gboolean changed[2] = { FALSE };

  /* Two stacked full-width windows. */
  rects[0] = (TileflipRect) { .x = AREA_X, .y = AREA_Y, .width = AREA_W, .height = 585 };
  rects[1] = (TileflipRect) { .x = AREA_X, .y = AREA_Y + 585, .width = AREA_W, .height = 585 };

  /* Remove the bottom one. */
  g_assert_true (tileflip_reconcile_remove (rects, 2, 1, 0, changed));

  /* The one above extended down over the full column. */
  g_assert_cmpint (rects[0].x, ==, AREA_X);
  g_assert_cmpint (rects[0].y, ==, AREA_Y);
  g_assert_cmpint (rects[0].width, ==, AREA_W);
  g_assert_cmpint (rects[0].height, ==, AREA_H);
  g_assert_true (changed[0]);
}

/*
 * A window wider than tall is split vertically on add: the newcomer gets
 * the right half, side by side.
 */
static void
test_add_splits_wide_window_vertically (void)
{
  TileflipRect rects[1];
  TileflipRect new_rect;
  guint        split_index = G_MAXUINT;
  gboolean     changed[1] = { FALSE };

  /* A single wide window: 1872x585. */
  rects[0] = (TileflipRect) { .x = AREA_X, .y = AREA_Y, .width = AREA_W, .height = 585 };

  g_assert_true (tileflip_reconcile_add (rects, 1, MIN_W, MIN_H, 0,
                                          &new_rect, &split_index, changed));

  g_assert_cmpuint (split_index, ==, 0);
  g_assert_true (changed[0]);

  /* Vertical split: side by side, exact halves partitioning the original. */
  g_assert_cmpint (rects[0].x, ==, AREA_X);
  g_assert_cmpint (rects[0].width, ==, AREA_W / 2);
  g_assert_cmpint (new_rect.x, ==, AREA_X + AREA_W / 2);
  g_assert_cmpint (new_rect.width, ==, AREA_W - AREA_W / 2);
  g_assert_cmpint (new_rect.y, ==, rects[0].y);
  g_assert_cmpint (new_rect.height, ==, rects[0].height);

  /* The halves partition the original rectangle exactly, without overlap. */
  g_assert_false (tileflip_rect_overlaps (&rects[0], &new_rect));
  g_assert_cmpint (rects[0].width + new_rect.width, ==, AREA_W);
  g_assert_cmpint (rects[0].x + rects[0].width, ==, new_rect.x);
}

/*
 * Contract guards: invalid arguments are rejected without touching
 * anything.
 */
static void
test_add_contract_guards (void)
{
  TileflipRect rects[2];
  TileflipRect new_rect;
  guint        split_index = 0;
  gboolean     changed[2] = { FALSE };

  rects[0] = THE_AREA;
  rects[1] = THE_AREA;

  /* The guards abort with a critical message on invalid arguments. */
  g_test_expect_message ("TileFlip", G_LOG_LEVEL_CRITICAL, "*tileflip_reconcile_add*assertion 'rects != NULL' failed");
  tileflip_reconcile_add (NULL, 2, MIN_W, MIN_H, 0,
                          &new_rect, &split_index, changed);
  g_test_assert_expected_messages ();

  g_test_expect_message ("TileFlip", G_LOG_LEVEL_CRITICAL, "*tileflip_reconcile_add*assertion 'n == 0 || out_new_rect != NULL' failed");
  tileflip_reconcile_add (rects, 2, MIN_W, MIN_H, 0,
                          NULL, &split_index, changed);
  g_test_assert_expected_messages ();

  g_test_expect_message ("TileFlip", G_LOG_LEVEL_CRITICAL, "*tileflip_reconcile_add*assertion 'n == 0 || out_split_index != NULL' failed");
  tileflip_reconcile_add (rects, 2, MIN_W, MIN_H, 0,
                          &new_rect, NULL, changed);
  g_test_assert_expected_messages ();

  g_test_expect_message ("TileFlip", G_LOG_LEVEL_CRITICAL, "*tileflip_reconcile_add*assertion 'n == 0 || out_changed != NULL' failed");
  tileflip_reconcile_add (rects, 2, MIN_W, MIN_H, 0,
                          &new_rect, &split_index, NULL);
  g_test_assert_expected_messages ();

  /* An empty layout has nothing to split either. */
  g_assert_false (tileflip_reconcile_add (rects, 0, MIN_W, MIN_H, 0,
                                          &new_rect, &split_index, changed));
}

static void
test_remove_contract_guards (void)
{
  TileflipRect rects[2];
  gboolean changed[2] = { FALSE };

  rects[0] = THE_AREA;
  rects[1] = THE_AREA;

  g_test_expect_message ("TileFlip", G_LOG_LEVEL_CRITICAL, "*tileflip_reconcile_remove*assertion 'rects != NULL' failed");
  tileflip_reconcile_remove (NULL, 2, 0, 0, changed);
  g_test_assert_expected_messages ();

  g_test_expect_message ("TileFlip", G_LOG_LEVEL_CRITICAL, "*tileflip_reconcile_remove*assertion 'n == 0 || removed < n' failed");
  tileflip_reconcile_remove (rects, 2, 5, 0, changed);
  g_test_assert_expected_messages ();

  g_test_expect_message ("TileFlip", G_LOG_LEVEL_CRITICAL, "*tileflip_reconcile_remove*assertion 'n == 0 || out_changed != NULL' failed");
  tileflip_reconcile_remove (rects, 2, 0, 0, NULL);
  g_test_assert_expected_messages ();
}

/*
 * A left neighbour that starts higher than the removed window is not
 * contained: it cannot swallow, the other side wins.
 */
static void
test_remove_left_neighbour_not_contained (void)
{
  TileflipRect rects[3];
  gboolean changed[3] = { FALSE };

  rects[0] = (TileflipRect) { .x = 0,   .y = 0,   .width = 960, .height = 1200 };
  rects[1] = (TileflipRect) { .x = 960, .y = 300, .width = 480, .height = 300 }; /* removed */
  rects[2] = (TileflipRect) { .x = 1440, .y = 300, .width = 480, .height = 300 };

  g_assert_true (tileflip_reconcile_remove (rects, 3, 1, 0, changed));

  /* The right neighbour swallowed; the uncontained left one did not. */
  g_assert_cmpint (rects[2].x, ==, 960);
  g_assert_cmpint (rects[2].width, ==, 960);
  g_assert_cmpint (rects[0].width, ==, 960);
  g_assert_true (changed[2]);
  g_assert_false (changed[0]);
}

/*
 * A right neighbour extending beyond the removed window's vertical range
 * (starting above it, or ending below it) is not contained either.
 */
static void
test_remove_right_neighbour_not_contained (void)
{
  /* Starts above the removed window. */
  {
    TileflipRect rects[3];
    gboolean changed[3] = { FALSE };

    rects[0] = (TileflipRect) { .x = 0,   .y = 300, .width = 480, .height = 300 };
    rects[1] = (TileflipRect) { .x = 480, .y = 300, .width = 480, .height = 300 }; /* removed */
    rects[2] = (TileflipRect) { .x = 960, .y = 0,   .width = 480, .height = 1200 };

    g_assert_true (tileflip_reconcile_remove (rects, 3, 1, 0, changed));

    /* The left neighbour swallowed. */
    g_assert_cmpint (rects[0].width, ==, 960);
    g_assert_cmpint (rects[2].width, ==, 480);
    g_assert_true (changed[0]);
    g_assert_false (changed[2]);
  }

  /* Ends below the removed window. */
  {
    TileflipRect rects[3];
    gboolean changed[3] = { FALSE };

    rects[0] = (TileflipRect) { .x = 0,   .y = 300, .width = 480, .height = 300 };
    rects[1] = (TileflipRect) { .x = 480, .y = 300, .width = 480, .height = 300 }; /* removed */
    rects[2] = (TileflipRect) { .x = 960, .y = 0,   .width = 480, .height = 1200 };

    g_assert_true (tileflip_reconcile_remove (rects, 3, 1, 0, changed));
    g_assert_cmpint (rects[0].width, ==, 960);
    g_assert_true (changed[0]);
  }
}

/*
 * An above neighbour wider than the removed window (starting left of it,
 * or overhanging on the right) is not contained.
 */
static void
test_remove_above_neighbour_not_contained (void)
{
  /* Starts left of the removed window. */
  {
    TileflipRect rects[3];
    gboolean changed[3] = { FALSE };

    rects[0] = (TileflipRect) { .x = 0,   .y = 0,   .width = 1920, .height = 600 };
    rects[1] = (TileflipRect) { .x = 300, .y = 600, .width = 600, .height = 300 }; /* removed */
    rects[2] = (TileflipRect) { .x = 300, .y = 900, .width = 600, .height = 300 };

    g_assert_true (tileflip_reconcile_remove (rects, 3, 1, 0, changed));

    /* The neighbour below swallowed; the uncontained above one did not. */
    g_assert_cmpint (rects[2].y, ==, 600);
    g_assert_cmpint (rects[2].height, ==, 600);
    g_assert_cmpint (rects[0].height, ==, 600);
    g_assert_true (changed[2]);
    g_assert_false (changed[0]);
  }

  /* Overhangs on the right. */
  {
    TileflipRect rects[3];
    gboolean changed[3] = { FALSE };

    rects[0] = (TileflipRect) { .x = 400, .y = 0,   .width = 1600, .height = 600 };
    rects[1] = (TileflipRect) { .x = 300, .y = 600, .width = 600, .height = 300 }; /* removed */
    rects[2] = (TileflipRect) { .x = 300, .y = 900, .width = 600, .height = 300 };

    g_assert_true (tileflip_reconcile_remove (rects, 3, 1, 0, changed));
    g_assert_cmpint (rects[2].y, ==, 600);
    g_assert_true (changed[2]);
    g_assert_false (changed[0]);
  }
}

/* A below neighbour that overhangs on the right is not contained. */
static void
test_remove_below_neighbour_overhanging (void)
{
  TileflipRect rects[3];
  gboolean changed[3] = { FALSE };

  rects[0] = (TileflipRect) { .x = 300, .y = 0,   .width = 600, .height = 300 }; /* removed */
  rects[1] = (TileflipRect) { .x = 600, .y = 300, .width = 900, .height = 300 };
  rects[2] = (TileflipRect) { .x = 900, .y = 0,   .width = 300, .height = 300 };

  g_assert_true (tileflip_reconcile_remove (rects, 3, 0, 0, changed));

  /* The right neighbour swallowed; the overhanging below one did not. */
  g_assert_cmpint (rects[2].x, ==, 300);
  g_assert_cmpint (rects[2].width, ==, 900);
  g_assert_cmpint (rects[1].width, ==, 900);
  g_assert_true (changed[2]);
  g_assert_false (changed[1]);
}

/*
 * A window wider than tall but too narrow to halve vertically falls back
 * to a horizontal split.
 */
static void
test_add_horizontal_fallback (void)
{
  TileflipRect rects[1];
  TileflipRect new_rect;
  guint        split_index = G_MAXUINT;
  gboolean     changed[1] = { FALSE };

  /* 700x600: wide (700 >= 600) but too narrow to halve at a 400 minimum
   * (700 < 800) — the horizontal split applies (600 >= 600). */
  rects[0] = (TileflipRect) { .x = 0, .y = 0, .width = 700, .height = 600 };

  g_assert_true (tileflip_reconcile_add (rects, 1, 400, 300, 0,
                                          &new_rect, &split_index, changed));

  /* Stacked halves. */
  g_assert_cmpint (rects[0].height, ==, 300);
  g_assert_cmpint (new_rect.y, ==, 300);
  g_assert_cmpint (new_rect.height, ==, 300);
  g_assert_cmpint (new_rect.width, ==, 700);
  g_assert_false (tileflip_rect_overlaps (&rects[0], &new_rect));
}

/*
 * A removed window with no qualifying neighbour changes nothing.
 */
static void
test_remove_without_neighbour (void)
{
  TileflipRect rects[2];
  gboolean changed[2] = { FALSE };

  /* Disjoint windows: no shared boundary at all. */
  rects[0] = (TileflipRect) { .x = 0,    .y = 0, .width = 500, .height = 300 };
  rects[1] = (TileflipRect) { .x = 1000, .y = 0, .width = 500, .height = 300 };

  g_assert_false (tileflip_reconcile_remove (rects, 2, 0, 0, changed));

  /* Nothing changed. */
  g_assert_cmpint (rects[0].width, ==, 500);
  g_assert_cmpint (rects[1].x, ==, 1000);
  g_assert_false (changed[0] || changed[1]);
}

int
main (int argc, char *argv[])
{
  g_test_init (&argc, &argv, NULL);

  g_test_add_func ("/tileflip/reconcile/resize-grow-right", test_resize_grow_right);
  g_test_add_func ("/tileflip/reconcile/resize-clamped-by-neighbour-minimum", test_resize_clamped_by_neighbour_minimum);
  g_test_add_func ("/tileflip/reconcile/resize-clamped-to-area", test_resize_clamped_to_area);
  g_test_add_func ("/tileflip/reconcile/resize-shrink-gives-space", test_resize_shrink_gives_space_to_neighbour);
  g_test_add_func ("/tileflip/reconcile/resize-constrained-keeps-neighbour-attached", test_resize_constrained_keeps_neighbour_attached);
  g_test_add_func ("/tileflip/reconcile/resize-through-gap", test_resize_through_gap);
  g_test_add_func ("/tileflip/reconcile/adopt-reanchors-right", test_adopt_constrained_reanchors_right);
  g_test_add_func ("/tileflip/reconcile/adopt-reanchors-bottom", test_adopt_constrained_reanchors_bottom);
  g_test_add_func ("/tileflip/reconcile/adopt-left-window-neighbour-grows", test_adopt_left_window_neighbour_grows);
  g_test_add_func ("/tileflip/reconcile/adopt-top-window-neighbour-grows", test_adopt_top_window_neighbour_grows);
  g_test_add_func ("/tileflip/reconcile/adopt-full-width-keeps-reality", test_adopt_full_width_keeps_reality);
  g_test_add_func ("/tileflip/reconcile/resize-corner-drag", test_resize_corner_drag);
  g_test_add_func ("/tileflip/reconcile/resize-line-moves-whole-boundary", test_resize_line_moves_whole_boundary);
  g_test_add_func ("/tileflip/reconcile/resize-grow-left-shrinks-neighbours", test_resize_grow_left_shrinks_neighbours);
  g_test_add_func ("/tileflip/reconcile/resize-grow-up-shrinks-neighbours", test_resize_grow_up_shrinks_neighbours);
  g_test_add_func ("/tileflip/reconcile/resize-edge-shared-by-two", test_resize_edge_shared_by_two_windows);
  g_test_add_func ("/tileflip/reconcile/move-swaps", test_move_swaps_windows);
  g_test_add_func ("/tileflip/reconcile/move-outside-snaps-back", test_move_outside_snaps_back);
  g_test_add_func ("/tileflip/reconcile/no-change-noop", test_no_change_is_noop);
  g_test_add_func ("/tileflip/reconcile/add-splits-largest", test_add_splits_largest);
  g_test_add_func ("/tileflip/reconcile/add-tie-lowest-index", test_add_tie_splits_lowest_index);
  g_test_add_func ("/tileflip/reconcile/add-infeasible", test_add_infeasible);
  g_test_add_func ("/tileflip/reconcile/remove-neighbour-swallows", test_remove_neighbour_swallows);
  g_test_add_func ("/tileflip/reconcile/remove-through-gap", test_remove_through_gap);
  g_test_add_func ("/tileflip/reconcile/add-keeps-gap-with-donor", test_add_keeps_gap_with_donor);
  g_test_add_func ("/tileflip/reconcile/remove-longest-boundary-wins", test_remove_longest_boundary_wins);
  g_test_add_func ("/tileflip/reconcile/remove-single-window", test_remove_single_window);
  g_test_add_func ("/tileflip/reconcile/remove-multi-neighbour-side", test_remove_multi_neighbour_side);
  g_test_add_func ("/tileflip/reconcile/remove-wider-neighbour", test_remove_wider_neighbour_does_not_swallow);
  g_test_add_func ("/tileflip/reconcile/remove-neighbour-above", test_remove_neighbour_above_swallows);
  g_test_add_func ("/tileflip/reconcile/add-splits-wide-vertically", test_add_splits_wide_window_vertically);
  g_test_add_func ("/tileflip/reconcile/add-contract-guards", test_add_contract_guards);
  g_test_add_func ("/tileflip/reconcile/remove-contract-guards", test_remove_contract_guards);
  g_test_add_func ("/tileflip/reconcile/remove-left-not-contained", test_remove_left_neighbour_not_contained);
  g_test_add_func ("/tileflip/reconcile/remove-right-not-contained", test_remove_right_neighbour_not_contained);
  g_test_add_func ("/tileflip/reconcile/remove-above-not-contained", test_remove_above_neighbour_not_contained);
  g_test_add_func ("/tileflip/reconcile/remove-below-overhanging", test_remove_below_neighbour_overhanging);
  g_test_add_func ("/tileflip/reconcile/add-horizontal-fallback", test_add_horizontal_fallback);
  g_test_add_func ("/tileflip/reconcile/remove-without-neighbour", test_remove_without_neighbour);

  return g_test_run ();
}
