/*
 * test-layout.c
 *
 * Unit tests for the pure tiling layout computation (tileflip-layout.*).
 * Verifies the required arrangements for 2, 3, 4, 5 and 8 windows, plus the
 * invariants that matter to the milestone: no overlap, nothing beyond the
 * available area, minimum dimensions respected, deterministic output.
 *
 * Copyright (c) 2026 The TileFlip authors
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <string.h>

#include <glib.h>

#include "tileflip-layout.h"

/* Default test area: a wide screen minus the panel, like a real workarea. */
static const TileflipRect AREA = { .x = 0, .y = 30, .width = 1872, .height = 1170 };
#define AREA_X (AREA.x)
#define AREA_Y (AREA.y)
#define AREA_W (AREA.width)
#define AREA_H (AREA.height)
#define THE_AREA AREA
#define MIN_W 400
#define MIN_H 300

/* Every pair of rects must not overlap, and each must fit in the area. */
static void
assert_layout_invariants (const TileflipRect *area,
                          const TileflipRect *rects,
                          guint              n)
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
}

/* One window gets the whole area. */
static void
test_one_window (void)
{
  TileflipRect rects[1];
  TileflipLayoutInfo info;

  g_assert_true (tileflip_layout_compute (&AREA, 1, MIN_W, MIN_H, rects, &info));
  g_assert_cmpint (rects[0].x, ==, AREA.x);
  g_assert_cmpint (rects[0].y, ==, AREA.y);
  g_assert_cmpint (rects[0].width, ==, AREA.width);
  g_assert_cmpint (rects[0].height, ==, AREA.height);

  g_assert_cmpuint (info.rows, ==, 1);
  g_assert_cmpuint (info.cols, ==, 1);
  g_assert_cmpuint (info.placed, ==, 1);
}

/* One window gets the whole area with a margin kept around it and a gap
 * insetting it — the single-window layout honours the preferences too. */
static void
test_one_window_gap_margin (void)
{
  TileflipRect rects[1];
  TileflipLayoutInfo info;

  g_assert_true (tileflip_layout_compute_full (
      &AREA, 1, TILEFLIP_LAYOUT_ADAPTIVE, TILEFLIP_ORIENTATION_HORIZONTAL,
      6, 10, MIN_W, MIN_H, rects, &info));

  g_assert_cmpint (rects[0].x, ==, AREA.x + 10 + 6 / 2);
  g_assert_cmpint (rects[0].y, ==, AREA.y + 10 + 6 / 2);
  g_assert_cmpint (rects[0].width, ==, AREA.width - 2 * 10 - 6);
  g_assert_cmpint (rects[0].height, ==, AREA.height - 2 * 10 - 6);

  g_assert_cmpuint (info.rows, ==, 1);
  g_assert_cmpuint (info.cols, ==, 1);
  g_assert_cmpuint (info.placed, ==, 1);
}

/* Two windows: side by side, equal halves. */
static void
test_two_windows (void)
{
  TileflipRect rects[2];
  TileflipLayoutInfo info;

  g_assert_true (tileflip_layout_compute (&AREA, 2, MIN_W, MIN_H, rects, &info));
  assert_layout_invariants (&AREA, rects, 2);

  g_assert_cmpuint (info.placed, ==, 2);

  /* Left half then right half. */
  g_assert_cmpint (rects[0].x, ==, AREA.x);
  g_assert_cmpint (rects[0].width, ==, AREA.width / 2);
  g_assert_cmpint (rects[1].x, ==, AREA.x + AREA.width / 2);
  g_assert_cmpint (rects[1].width, ==, AREA.width - AREA.width / 2);

  /* Same vertical extent. */
  g_assert_cmpint (rects[0].height, ==, AREA.height);
  g_assert_cmpint (rects[1].height, ==, AREA.height);
}

/* Two windows on a narrow area: fall back to stacked. */
static void
test_two_windows_stacked_fallback (void)
{
  TileflipRect narrow = { .x = 0, .y = 0, .width = 600, .height = 1000 };
  TileflipRect rects[2];
  TileflipLayoutInfo info;

  /* 600 / 2 = 300 < 400 minimum width: side by side is impossible. */
  g_assert_true (tileflip_layout_compute (&narrow, 2, MIN_W, MIN_H, rects, &info));
  assert_layout_invariants (&narrow, rects, 2);

  /* Stacked: same column, two rows. */
  g_assert_cmpint (rects[0].y, ==, narrow.y);
  g_assert_cmpint (rects[1].y, ==, narrow.y + 500);

  g_assert_cmpuint (info.rows, ==, 2);
  g_assert_cmpuint (info.cols, ==, 1);
  g_assert_cmpuint (info.placed, ==, 2);
}

/* Three windows: one large area plus two stacked smaller areas. */
static void
test_three_windows (void)
{
  TileflipRect rects[3];
  TileflipLayoutInfo info;

  g_assert_true (tileflip_layout_compute (&AREA, 3, MIN_W, MIN_H, rects, &info));
  assert_layout_invariants (&AREA, rects, 3);

  g_assert_cmpuint (info.rows, ==, 2);
  g_assert_cmpuint (info.cols, ==, 2);
  g_assert_cmpuint (info.placed, ==, 3);

  /* Large area: left half, full height. */
  g_assert_cmpint (rects[0].x, ==, AREA.x);
  g_assert_cmpint (rects[0].width, ==, AREA.width / 2);
  g_assert_cmpint (rects[0].height, ==, AREA.height);

  /* Two smaller areas stacked in the right half. */
  g_assert_cmpint (rects[1].x, ==, AREA.x + AREA.width / 2);
  g_assert_cmpint (rects[2].x, ==, AREA.x + AREA.width / 2);
  g_assert_cmpint (rects[1].y, ==, AREA.y);
  g_assert_cmpint (rects[2].y, ==, AREA.y + AREA.height / 2);
  g_assert_cmpint (rects[1].height, ==, AREA.height / 2);
  g_assert_cmpint (rects[2].height, ==, AREA.height - AREA.height / 2);
}

/* Four windows: balanced 2x2 grid. */
static void
test_four_windows (void)
{
  TileflipRect rects[4];
  TileflipLayoutInfo info;

  g_assert_true (tileflip_layout_compute (&AREA, 4, MIN_W, MIN_H, rects, &info));
  assert_layout_invariants (&AREA, rects, 4);

  g_assert_cmpuint (info.rows, ==, 2);
  g_assert_cmpuint (info.cols, ==, 2);

  /* Quadrants, row-major. */
  g_assert_cmpint (rects[0].x, ==, AREA.x);
  g_assert_cmpint (rects[0].y, ==, AREA.y);
  g_assert_cmpint (rects[1].x, ==, rects[0].x + rects[0].width);
  g_assert_cmpint (rects[2].y, ==, rects[0].y + rects[0].height);
  /* Bottom-right shares the column of the top-right and the row of the bottom-left. */
  g_assert_cmpint (rects[3].x, ==, rects[1].x);
  g_assert_cmpint (rects[3].y, ==, rects[2].y);
}

/*
 * Five windows on a wide area: adaptive grid. With the default minimums a
 * 1x5 column (384 px wide < 400) is infeasible, so the 2x3 grid with one
 * empty cell is chosen over 3x2 (same waste, but fewer rows on a wide
 * screen means cells closer to the area aspect).
 */
static void
test_five_windows (void)
{
  TileflipRect rects[5];
  TileflipLayoutInfo info;

  g_assert_true (tileflip_layout_compute (&AREA, 5, MIN_W, MIN_H, rects, &info));
  assert_layout_invariants (&AREA, rects, 5);

  g_assert_cmpuint (info.placed, ==, 5);
  g_assert_cmpuint (info.rows, ==, 2);
  g_assert_cmpuint (info.cols, ==, 3);
}

/* Eight windows: a 2x4 grid (no empty cell, every window usable). */
static void
test_eight_windows (void)
{
  TileflipRect rects[8];
  TileflipLayoutInfo info;

  g_assert_true (tileflip_layout_compute (&AREA, 8, MIN_W, MIN_H, rects, &info));
  assert_layout_invariants (&AREA, rects, 8);

  g_assert_cmpuint (info.rows, ==, 2);
  g_assert_cmpuint (info.cols, ==, 4);
}

/*
 * The adaptive choice must respect minimum dimensions: with a wider
 * minimum the 2x4 grid (480 px cells) becomes infeasible and a 3x3 grid
 * with one empty cell (640 px cells) is chosen instead.
 */
static void
test_minimum_dimensions_force_bigger_cells (void)
{
  TileflipRect rects[8];
  TileflipLayoutInfo info;

  g_assert_true (tileflip_layout_compute (&AREA, 8, 600, MIN_H, rects, &info));
  g_assert_cmpuint (info.rows, ==, 3);
  g_assert_cmpuint (info.cols, ==, 3);

  /* Bounds and minimums hold with the wider minimum. */
  for (guint i = 0; i < 8; i++)
    {
      g_assert_true (tileflip_rect_contains (&AREA, &rects[i]));
      g_assert_cmpint (rects[i].width, >=, 600);
    }
  for (guint i = 0; i < 8; i++)
    for (guint j = 0; j < 8; j++)
      if (i != j)
        g_assert_false (tileflip_rect_overlaps (&rects[i], &rects[j]));
}

/* Too many windows for the area: the computation fails cleanly. */
static void
test_infeasible_returns_false (void)
{
  TileflipRect rects[64];

  /* 1872/400 = 4 columns max, 1170/300 = 3 rows max: 12 windows max. */
  g_assert_false (tileflip_layout_compute (&AREA, 20, MIN_W, MIN_H, rects, NULL));
}

/* Same input, same output: repeated toggling must not accumulate drift. */
static void
test_deterministic (void)
{
  TileflipRect rects_a[8];
  TileflipRect rects_b[8];
  guint        i;

  g_assert_true (tileflip_layout_compute (&AREA, 8, MIN_W, MIN_H, rects_a, NULL));
  g_assert_true (tileflip_layout_compute (&AREA, 8, MIN_W, MIN_H, rects_b, NULL));

  for (i = 0; i < 8; i++)
    {
      g_assert_cmpint (rects_a[i].x, ==, rects_b[i].x);
      g_assert_cmpint (rects_a[i].y, ==, rects_b[i].y);
      g_assert_cmpint (rects_a[i].width, ==, rects_b[i].width);
      g_assert_cmpint (rects_a[i].height, ==, rects_b[i].height);
    }
}

/* Three windows on a portrait area: large on top, two side by side below. */
static void
test_three_windows_portrait (void)
{
  TileflipRect portrait = { .x = 0, .y = 0, .width = 1000, .height = 1600 };
  TileflipRect rects[3];
  TileflipLayoutInfo info;

  g_assert_true (tileflip_layout_compute (&portrait, 3, MIN_W, MIN_H, rects, &info));
  assert_layout_invariants (&portrait, rects, 3);

  /* Large area on top, full width. */
  g_assert_cmpint (rects[0].y, ==, portrait.y);
  g_assert_cmpint (rects[0].width, ==, portrait.width);
  g_assert_cmpint (rects[0].height, ==, portrait.height / 2);

  /* Two side by side below. */
  g_assert_cmpint (rects[1].y, ==, portrait.y + portrait.height / 2);
  g_assert_cmpint (rects[2].y, ==, rects[1].y);
  g_assert_cmpint (rects[2].x, ==, rects[1].x + rects[1].width);

  g_assert_cmpuint (info.rows, ==, 2);
  g_assert_cmpuint (info.cols, ==, 2);
  g_assert_cmpuint (info.placed, ==, 3);
}

/* Three windows that cannot fit the classic shape fall back to a grid. */
static void
test_three_windows_grid_fallback (void)
{
  TileflipRect square = { .x = 0, .y = 0, .width = 1000, .height = 1000 };
  TileflipRect rects[3];
  TileflipLayoutInfo info;

  /* With a 600 px minimum, no two-column layout fits: the large+stack
   * shape is impossible, so the adaptive grid stacks the three windows. */
  g_assert_true (tileflip_layout_compute (&square, 3, 600, MIN_H, rects, &info));
  g_assert_cmpuint (info.rows, ==, 3);
  g_assert_cmpuint (info.cols, ==, 1);

  for (guint i = 0; i < 3; i++)
    g_assert_cmpint (rects[i].width, >=, 600);
  for (guint i = 0; i < 3; i++)
    for (guint j = 0; j < 3; j++)
      if (i != j)
        g_assert_false (tileflip_rect_overlaps (&rects[i], &rects[j]));
}

/* Zero windows: trivially true, nothing written. */
static void
test_zero_windows (void)
{
  g_assert_true (tileflip_layout_compute (&THE_AREA, 0, MIN_W, MIN_H, NULL, NULL));
}

/* ===== configurable strategies, gap and margin (compute_full) ===== */

/* Master-stack: one large area on the left, the rest stacked right. */
static void
test_master_stack_landscape (void)
{
  TileflipRect rects[4];

  g_assert_true (tileflip_layout_compute_full (
      &THE_AREA, 4, TILEFLIP_LAYOUT_MASTER_STACK, TILEFLIP_ORIENTATION_HORIZONTAL, 0, 0, MIN_W, MIN_H,
      rects, NULL));

  /* The master takes the left half, full height. */
  g_assert_cmpint (rects[0].x, ==, AREA_X);
  g_assert_cmpint (rects[0].y, ==, AREA_Y);
  g_assert_cmpint (rects[0].width, ==, AREA_W / 2);
  g_assert_cmpint (rects[0].height, ==, AREA_H);

  /* The three others stack in the right half. */
  for (gint i = 1; i < 4; i++)
    {
      g_assert_cmpint (rects[i].x, ==, AREA_X + AREA_W / 2);
      g_assert_cmpint (rects[i].width, ==, AREA_W - AREA_W / 2);
      g_assert_cmpint (rects[i].height, >=, MIN_H);
    }
  g_assert_cmpint (rects[1].y + rects[1].height, ==, rects[2].y);
  g_assert_cmpint (rects[2].y + rects[2].height, ==, rects[3].y);
  g_assert_cmpint (rects[3].y + rects[3].height, ==, AREA_Y + AREA_H);
}

/* Master-stack on a portrait area: the master is on top. */
static void
test_master_stack_portrait (void)
{
  TileflipRect portrait = { .x = 0, .y = 0, .width = 1000, .height = 1600 };
  TileflipRect rects[2];

  g_assert_true (tileflip_layout_compute_full (
      &portrait, 2, TILEFLIP_LAYOUT_MASTER_STACK, TILEFLIP_ORIENTATION_VERTICAL, 0, 0, MIN_W, MIN_H,
      rects, NULL));

  g_assert_cmpint (rects[0].height, ==, 800);
  g_assert_cmpint (rects[0].width, ==, 1000);
  g_assert_cmpint (rects[1].y, ==, 800);
}

/* Grid strategy for 3 windows: a plain 2x2 grid with an empty cell. */
static void
test_grid_strategy_three_windows (void)
{
  TileflipRect rects[3];

  g_assert_true (tileflip_layout_compute_full (
      &THE_AREA, 3, TILEFLIP_LAYOUT_GRID, TILEFLIP_ORIENTATION_HORIZONTAL, 0, 0, MIN_W, MIN_H,
      rects, NULL));

  /* A plain grid for every count: 3 windows in a 1x3 grid (the grid
   * chooser minimizes empty cells), NOT the large+stack shape the
   * adaptive strategy would pick. The distinction: all three windows
   * share the same height. */
  g_assert_cmpint (rects[0].y, ==, AREA_Y);
  g_assert_cmpint (rects[1].y, ==, AREA_Y);
  g_assert_cmpint (rects[2].y, ==, AREA_Y);
  g_assert_cmpint (rects[0].height, ==, rects[1].height);
  g_assert_cmpint (rects[1].height, ==, rects[2].height);
  g_assert_cmpint (rects[0].width, ==, rects[1].width);
  g_assert_cmpint (rects[0].width, ==, AREA_W / 3);
}

/* The gap insets every window on every side. */
static void
test_gap_between_windows (void)
{
  TileflipRect rects[2];

  g_assert_true (tileflip_layout_compute_full (
      &THE_AREA, 2, TILEFLIP_LAYOUT_ADAPTIVE, TILEFLIP_ORIENTATION_HORIZONTAL, 10, 0, MIN_W, MIN_H,
      rects, NULL));

  /* The layout was computed on the full area, then each rect inset. */
  g_assert_cmpint (rects[0].x, ==, AREA_X + 5);
  g_assert_cmpint (rects[0].width, ==, AREA_W / 2 - 10);
  g_assert_cmpint (rects[1].x, ==, AREA_X + AREA_W / 2 + 5);
  g_assert_cmpint (rects[1].width, ==, AREA_W - AREA_W / 2 - 10);

  /* Visible gap between the two, no overlap. */
  g_assert_cmpint (rects[0].x + rects[0].width, <=, rects[1].x);
  g_assert_false (tileflip_rect_overlaps (&rects[0], &rects[1]));
}

/* The margin shrinks the available area before layout. */
static void
test_margin_around (void)
{
  TileflipRect rects[2];

  g_assert_true (tileflip_layout_compute_full (
      &THE_AREA, 2, TILEFLIP_LAYOUT_ADAPTIVE, TILEFLIP_ORIENTATION_HORIZONTAL, 0, 20, MIN_W, MIN_H,
      rects, NULL));

  g_assert_cmpint (rects[0].x, ==, AREA_X + 20);
  g_assert_cmpint (rects[0].y, ==, AREA_Y + 20);
  g_assert_cmpint (rects[1].x, ==, AREA_X + 20 + (AREA_W - 40) / 2);
  g_assert_cmpint (rects[1].y + rects[1].height, ==, AREA_Y + AREA_H - 20);
}

/* Gap and margin combine: margin first, then gap. */
static void
test_gap_and_margin (void)
{
  TileflipRect rects[2];

  g_assert_true (tileflip_layout_compute_full (
      &THE_AREA, 2, TILEFLIP_LAYOUT_ADAPTIVE, TILEFLIP_ORIENTATION_HORIZONTAL, 8, 20, MIN_W, MIN_H,
      rects, NULL));

  g_assert_cmpint (rects[0].x, ==, AREA_X + 20 + 4);
  g_assert_cmpint (rects[0].y, ==, AREA_Y + 20 + 4);
}

/*
 * Columns (horizontal): every window in a single row, side by side,
 * sharing the full height, covering the area gaplessly.
 */
static void
test_columns_strategy (void)
{
  TileflipRect rects[4];
  guint        i;

  g_assert_true (tileflip_layout_compute_full (
      &THE_AREA, 4, TILEFLIP_LAYOUT_SPLIT, TILEFLIP_ORIENTATION_HORIZONTAL, 0, 0, MIN_W, MIN_H,
      rects, NULL));

  for (i = 0; i < 4; i++)
    {
      g_assert_cmpint (rects[i].y, ==, AREA_Y);
      g_assert_cmpint (rects[i].height, ==, AREA_H);
      g_assert_cmpint (rects[i].width, >=, MIN_W);
    }

  /* Side by side, shared boundaries, flush with the area edges. */
  g_assert_cmpint (rects[0].x, ==, AREA_X);
  g_assert_cmpint (rects[0].x + rects[0].width, ==, rects[1].x);
  g_assert_cmpint (rects[1].x + rects[1].width, ==, rects[2].x);
  g_assert_cmpint (rects[2].x + rects[2].width, ==, rects[3].x);
  g_assert_cmpint (rects[3].x + rects[3].width, ==, AREA_X + AREA_W);
}

/*
 * Rows (vertical): every window in a single column, stacked, sharing the
 * full width, covering the area gaplessly.
 */
static void
test_rows_strategy (void)
{
  TileflipRect rects[3];
  guint        i;

  g_assert_true (tileflip_layout_compute_full (
      &THE_AREA, 3, TILEFLIP_LAYOUT_SPLIT, TILEFLIP_ORIENTATION_VERTICAL, 0, 0, MIN_W, MIN_H,
      rects, NULL));

  for (i = 0; i < 3; i++)
    {
      g_assert_cmpint (rects[i].x, ==, AREA_X);
      g_assert_cmpint (rects[i].width, ==, AREA_W);
      g_assert_cmpint (rects[i].height, >=, MIN_H);
    }

  g_assert_cmpint (rects[0].y, ==, AREA_Y);
  g_assert_cmpint (rects[0].y + rects[0].height, ==, rects[1].y);
  g_assert_cmpint (rects[1].y + rects[1].height, ==, rects[2].y);
  g_assert_cmpint (rects[2].y + rects[2].height, ==, AREA_Y + AREA_H);
}

/* The split layout fills a non-NULL info with its single-line grid. */
static void
test_split_fills_info (void)
{
  TileflipRect rects[3];
  TileflipLayoutInfo info;

  /* Horizontal: one row, three columns. */
  g_assert_true (tileflip_layout_compute_full (
      &THE_AREA, 3, TILEFLIP_LAYOUT_SPLIT, TILEFLIP_ORIENTATION_HORIZONTAL,
      0, 0, MIN_W, MIN_H, rects, &info));
  g_assert_cmpuint (info.rows, ==, 1);
  g_assert_cmpuint (info.cols, ==, 3);
  g_assert_cmpuint (info.placed, ==, 3);

  /* Vertical: three rows, one column. */
  g_assert_true (tileflip_layout_compute_full (
      &THE_AREA, 3, TILEFLIP_LAYOUT_SPLIT, TILEFLIP_ORIENTATION_VERTICAL,
      0, 0, MIN_W, MIN_H, rects, &info));
  g_assert_cmpuint (info.rows, ==, 3);
  g_assert_cmpuint (info.cols, ==, 1);
  g_assert_cmpuint (info.placed, ==, 3);
}

/* Columns refuses when a single row cannot host the width minimums. */
static void
test_columns_infeasible (void)
{
  TileflipRect rects[8];

  /* 8 windows side by side on 1872px: 234px each, below the 400 minimum. */
  g_assert_false (tileflip_layout_compute_full (
      &THE_AREA, 8, TILEFLIP_LAYOUT_SPLIT, TILEFLIP_ORIENTATION_HORIZONTAL, 0, 0, MIN_W, MIN_H,
      rects, NULL));
}

/* Master-stack refuses when the stack cannot host the minimums. */
static void
test_master_stack_infeasible (void)
{
  TileflipRect rects[16];

  /* 16 windows on 1170px of stack height: 15 cells of 78px each, below
   * the 300px minimum. */
  g_assert_false (tileflip_layout_compute_full (
      &THE_AREA, 16, TILEFLIP_LAYOUT_MASTER_STACK, TILEFLIP_ORIENTATION_HORIZONTAL, 0, 0, MIN_W, MIN_H,
      rects, NULL));
}

/* The historical entry point behaves exactly like compute_full with
 * the default preferences. */
static void
test_legacy_entry_point_matches (void)
{
  TileflipRect legacy[3];
  TileflipRect full[3];

  g_assert_true (tileflip_layout_compute (&THE_AREA, 3, MIN_W, MIN_H,
                                          legacy, NULL));
  g_assert_true (tileflip_layout_compute_full (
      &THE_AREA, 3, TILEFLIP_LAYOUT_ADAPTIVE, TILEFLIP_ORIENTATION_HORIZONTAL, 0, 0, MIN_W, MIN_H,
      full, NULL));

  for (guint i = 0; i < 3; i++)
    {
      g_assert_cmpint (legacy[i].x, ==, full[i].x);
      g_assert_cmpint (legacy[i].y, ==, full[i].y);
      g_assert_cmpint (legacy[i].width, ==, full[i].width);
      g_assert_cmpint (legacy[i].height, ==, full[i].height);
    }
}

/* Rect helpers behave as expected. */
static void
test_rect_helpers (void)
{
  TileflipRect a = { .x = 0, .y = 0, .width = 100, .height = 100 };
  TileflipRect b = { .x = 50, .y = 50, .width = 100, .height = 100 };
  TileflipRect c = { .x = 100, .y = 100, .width = 100, .height = 100 };
  TileflipRect inside = { .x = 10, .y = 10, .width = 50, .height = 50 };
  gchar *text;

  g_assert_true (tileflip_rect_overlaps (&a, &b));
  g_assert_true (tileflip_rect_overlaps (&b, &a));
  g_assert_false (tileflip_rect_overlaps (&a, &c)); /* touching, not overlapping */
  g_assert_true (tileflip_rect_contains (&a, &inside));
  g_assert_false (tileflip_rect_contains (&inside, &a));
  g_assert_true (tileflip_rect_contains (&a, &a));

  text = tileflip_rect_to_string (&a);
  g_assert_cmpstr (text, ==, "(0,0) 100x100");
  g_free (text);

  text = tileflip_rect_to_string (NULL);
  g_assert_cmpstr (text, ==, "(null)");
  g_free (text);
}

int
main (int argc, char *argv[])
{
  g_test_init (&argc, &argv, NULL);

  g_test_add_func ("/tileflip/layout/one-window", test_one_window);
  g_test_add_func ("/tileflip/layout/one-window-gap-margin", test_one_window_gap_margin);
  g_test_add_func ("/tileflip/layout/two-windows", test_two_windows);
  g_test_add_func ("/tileflip/layout/two-windows-stacked-fallback", test_two_windows_stacked_fallback);
  g_test_add_func ("/tileflip/layout/three-windows", test_three_windows);
  g_test_add_func ("/tileflip/layout/three-windows-portrait", test_three_windows_portrait);
  g_test_add_func ("/tileflip/layout/three-windows-grid-fallback", test_three_windows_grid_fallback);
  g_test_add_func ("/tileflip/layout/four-windows", test_four_windows);
  g_test_add_func ("/tileflip/layout/five-windows", test_five_windows);
  g_test_add_func ("/tileflip/layout/eight-windows", test_eight_windows);
  g_test_add_func ("/tileflip/layout/minimum-dimensions", test_minimum_dimensions_force_bigger_cells);
  g_test_add_func ("/tileflip/layout/infeasible", test_infeasible_returns_false);
  g_test_add_func ("/tileflip/layout/deterministic", test_deterministic);
  g_test_add_func ("/tileflip/layout/zero-windows", test_zero_windows);
  g_test_add_func ("/tileflip/layout/master-stack-landscape", test_master_stack_landscape);
  g_test_add_func ("/tileflip/layout/master-stack-portrait", test_master_stack_portrait);
  g_test_add_func ("/tileflip/layout/grid-strategy-three", test_grid_strategy_three_windows);
  g_test_add_func ("/tileflip/layout/columns-strategy", test_columns_strategy);
  g_test_add_func ("/tileflip/layout/rows-strategy", test_rows_strategy);
  g_test_add_func ("/tileflip/layout/split-fills-info", test_split_fills_info);
  g_test_add_func ("/tileflip/layout/columns-infeasible", test_columns_infeasible);
  g_test_add_func ("/tileflip/layout/gap-between-windows", test_gap_between_windows);
  g_test_add_func ("/tileflip/layout/margin-around", test_margin_around);
  g_test_add_func ("/tileflip/layout/gap-and-margin", test_gap_and_margin);
  g_test_add_func ("/tileflip/layout/master-stack-infeasible", test_master_stack_infeasible);
  g_test_add_func ("/tileflip/layout/legacy-entry-point-matches", test_legacy_entry_point_matches);
  g_test_add_func ("/tileflip/layout/rect-helpers", test_rect_helpers);

  return g_test_run ();
}
