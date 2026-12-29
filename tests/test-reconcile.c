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
                                            MIN_W, MIN_H, changed));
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
                                            MIN_W, MIN_H, changed));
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
                                            MIN_W, MIN_H, changed));
  assert_tiling (rects, 2, &THE_AREA);

  g_assert_cmpint (rects[0].x, ==, AREA_X);
  g_assert_cmpint (rects[0].height, ==, AREA_H);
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
                                            MIN_W, MIN_H, changed));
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
                                            MIN_W, MIN_H, changed));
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
                                            MIN_W, MIN_H, changed));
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
                                            MIN_W, MIN_H, changed));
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
                                            MIN_W, MIN_H, changed));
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
                                              MIN_W, MIN_H, changed));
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
                                              MIN_W, MIN_H, changed));
  g_assert_false (tileflip_reconcile_move (rects, 2, 0, &rects[0], changed));

  g_assert_cmpint (rects[0].x, ==, rects_before[0].x);
  g_assert_cmpint (rects[0].width, ==, rects_before[0].width);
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
  g_test_add_func ("/tileflip/reconcile/resize-corner-drag", test_resize_corner_drag);
  g_test_add_func ("/tileflip/reconcile/resize-line-moves-whole-boundary", test_resize_line_moves_whole_boundary);
  g_test_add_func ("/tileflip/reconcile/resize-grow-left-shrinks-neighbours", test_resize_grow_left_shrinks_neighbours);
  g_test_add_func ("/tileflip/reconcile/resize-grow-up-shrinks-neighbours", test_resize_grow_up_shrinks_neighbours);
  g_test_add_func ("/tileflip/reconcile/resize-edge-shared-by-two", test_resize_edge_shared_by_two_windows);
  g_test_add_func ("/tileflip/reconcile/move-swaps", test_move_swaps_windows);
  g_test_add_func ("/tileflip/reconcile/move-outside-snaps-back", test_move_outside_snaps_back);
  g_test_add_func ("/tileflip/reconcile/no-change-noop", test_no_change_is_noop);

  return g_test_run ();
}
