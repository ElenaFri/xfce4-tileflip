/*
 * test-layout-branches.c
 *
 * Branch-coverage companion for the layout module: the guards, the
 * master-stack feasibility corners, the grid fallbacks and the rectangle
 * helpers' edge branches. These complement test-layout.c, which covers
 * the top-level behaviours.
 *
 * Copyright (c) 2026 The TileFlip authors
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <string.h>

#include <glib.h>

#include "tileflip-layout.h"

static const TileflipRect AREA = { .x = 0, .y = 30, .width = 1872, .height = 1170 };
#define MIN_W 400
#define MIN_H 300

/* ===== compute_full contract guards ===== */

/* NULL area / NULL output arrays are rejected. */
static void
test_full_contract_guards (void)
{
  TileflipRect rects[2];

  g_test_expect_message ("TileFlip", G_LOG_LEVEL_CRITICAL,
                         "*tileflip_layout_compute_full*assertion 'area != NULL' failed");
  g_assert_false (tileflip_layout_compute_full (NULL, 2, TILEFLIP_LAYOUT_ADAPTIVE, TILEFLIP_ORIENTATION_HORIZONTAL,
                                                0, 0, MIN_W, MIN_H, rects, NULL));
  g_test_assert_expected_messages ();

  g_test_expect_message ("TileFlip", G_LOG_LEVEL_CRITICAL,
                         "*tileflip_layout_compute_full*assertion 'area->width > 0 && area->height > 0' failed");
  {
    TileflipRect zero = { .x = 0, .y = 0, .width = 0, .height = 500 };

    g_assert_false (tileflip_layout_compute_full (&zero, 2, TILEFLIP_LAYOUT_ADAPTIVE, TILEFLIP_ORIENTATION_HORIZONTAL,
                                                  0, 0, MIN_W, MIN_H, rects, NULL));
  }
  g_test_assert_expected_messages ();

  /* The other short-circuit edge: width valid, height not. */
  g_test_expect_message ("TileFlip", G_LOG_LEVEL_CRITICAL,
                         "*tileflip_layout_compute_full*assertion 'area->width > 0 && area->height > 0' failed");
  {
    TileflipRect zero = { .x = 0, .y = 0, .width = 500, .height = 0 };

    g_assert_false (tileflip_layout_compute_full (&zero, 2, TILEFLIP_LAYOUT_ADAPTIVE, TILEFLIP_ORIENTATION_HORIZONTAL,
                                                  0, 0, MIN_W, MIN_H, rects, NULL));
  }
  g_test_assert_expected_messages ();

  g_test_expect_message ("TileFlip", G_LOG_LEVEL_CRITICAL,
                         "*tileflip_layout_compute_full*assertion 'n_windows == 0 || out_rects != NULL' failed");
  g_assert_false (tileflip_layout_compute_full (&AREA, 2, TILEFLIP_LAYOUT_ADAPTIVE, TILEFLIP_ORIENTATION_HORIZONTAL,
                                                0, 0, MIN_W, MIN_H, NULL, NULL));
  g_test_assert_expected_messages ();
}

/* ===== single window with a non-NULL info fills it ===== */

static void
test_single_window_with_info (void)
{
  TileflipRect rects[1];
  TileflipLayoutInfo info;

  g_assert_true (tileflip_layout_compute_full (
      &AREA, 1, TILEFLIP_LAYOUT_MASTER_STACK, TILEFLIP_ORIENTATION_HORIZONTAL, 8, 16, MIN_W, MIN_H,
      rects, &info));

  g_assert_cmpuint (info.rows, ==, 1);
  g_assert_cmpuint (info.cols, ==, 1);
  g_assert_cmpuint (info.placed, ==, 1);
}

/* ===== master-stack feasibility corners ===== */

/* Landscape master-stack with a too-narrow stack column: refused. */
static void
test_master_stack_stack_too_narrow (void)
{
  TileflipRect narrow = { .x = 0, .y = 0, .width = 790, .height = 600 };
  TileflipRect rects[4];
  TileflipLayoutInfo info;

  /* master = 395, stack = 395 < 400 minimum. */
  g_assert_false (tileflip_layout_compute_full (
      &narrow, 2, TILEFLIP_LAYOUT_MASTER_STACK, TILEFLIP_ORIENTATION_HORIZONTAL, 0, 0, 400, 300,
      rects, &info));
}

/* Portrait master-stack with an infeasible stack column: refused. */
static void
test_master_stack_portrait_infeasible (void)
{
  TileflipRect portrait = { .x = 0, .y = 0, .width = 1000, .height = 1600 };
  TileflipRect rects[6];

  /* 5 windows: 4 stack cells of 250 px each, below the 400 minimum. */
  g_assert_false (tileflip_layout_compute_full (
      &portrait, 5, TILEFLIP_LAYOUT_MASTER_STACK, TILEFLIP_ORIENTATION_VERTICAL, 0, 0, 400, 300,
      rects, NULL));
}

/* Portrait master-stack with an infeasible master row: refused. */
static void
test_master_stack_portrait_master_too_short (void)
{
  TileflipRect squat = { .x = 0, .y = 0, .width = 500, .height = 590 };
  TileflipRect rects[2];

  /* Portrait (500 < 590): master = 295 high, stack area = 295 < 300. */
  g_assert_false (tileflip_layout_compute_full (
      &squat, 2, TILEFLIP_LAYOUT_MASTER_STACK, TILEFLIP_ORIENTATION_VERTICAL, 0, 0, 400, 300,
      rects, NULL));
}

/* Portrait master-stack with three windows: the middle stack cell takes
 * the fixed-width ternary branch, and the info is filled. */
static void
test_master_stack_portrait_three_with_info (void)
{
  TileflipRect portrait = { .x = 0, .y = 0, .width = 1200, .height = 1800 };
  TileflipRect rects[3];
  TileflipLayoutInfo info;

  g_assert_true (tileflip_layout_compute_full (
      &portrait, 3, TILEFLIP_LAYOUT_MASTER_STACK, TILEFLIP_ORIENTATION_VERTICAL, 0, 0, 400, 300,
      rects, &info));

  /* The master is on top, two windows side by side below. */
  g_assert_cmpint (rects[0].height, ==, 900);
  g_assert_cmpint (rects[1].y, ==, 900);
  g_assert_cmpint (rects[2].y, ==, 900);
  g_assert_cmpint (rects[1].x + rects[1].width, ==, rects[2].x);
  g_assert_cmpuint (info.placed, ==, 3);
}

/* ===== grid strategy corners ===== */

/* Grid refuses when no grid can respect the minimums. */
static void
test_grid_infeasible (void)
{
  TileflipRect tiny = { .x = 0, .y = 0, .width = 800, .height = 500 };
  TileflipRect rects[20];

  g_assert_false (tileflip_layout_compute_full (
      &tiny, 20, TILEFLIP_LAYOUT_GRID, TILEFLIP_ORIENTATION_HORIZONTAL, 0, 0, 400, 300,
      rects, NULL));
}

/* Grid with a non-NULL info fills it. */
static void
test_grid_with_info (void)
{
  TileflipRect rects[3];
  TileflipLayoutInfo info;

  g_assert_true (tileflip_layout_compute_full (
      &AREA, 3, TILEFLIP_LAYOUT_GRID, TILEFLIP_ORIENTATION_HORIZONTAL, 0, 0, MIN_W, MIN_H,
      rects, &info));

  g_assert_cmpuint (info.rows, >=, 1);
  g_assert_cmpuint (info.cols, >=, 1);
  g_assert_cmpuint (info.placed, ==, 3);
}

/* ===== adaptive-body corners (called through compute_full) ===== */

/* The 2-window stacked fallback with a non-NULL info fills it. */
static void
test_stacked_fallback_with_info (void)
{
  TileflipRect narrow = { .x = 0, .y = 0, .width = 600, .height = 1000 };
  TileflipRect rects[2];
  TileflipLayoutInfo info;

  g_assert_true (tileflip_layout_compute_full (
      &narrow, 2, TILEFLIP_LAYOUT_ADAPTIVE, TILEFLIP_ORIENTATION_HORIZONTAL, 0, 0, 400, 300,
      rects, &info));

  g_assert_cmpuint (info.rows, ==, 2);
  g_assert_cmpuint (info.cols, ==, 1);
  g_assert_cmpuint (info.placed, ==, 2);
}

/* The 3-window wide layout with a non-NULL info fills it. */
static void
test_three_landscape_with_info (void)
{
  TileflipRect rects[3];
  TileflipLayoutInfo info;

  g_assert_true (tileflip_layout_compute_full (
      &AREA, 3, TILEFLIP_LAYOUT_ADAPTIVE, TILEFLIP_ORIENTATION_HORIZONTAL, 0, 0, MIN_W, MIN_H,
      rects, &info));

  g_assert_cmpuint (info.rows, ==, 2);
  g_assert_cmpuint (info.cols, ==, 2);
  g_assert_cmpuint (info.placed, ==, 3);
}

/* The 3-window portrait layout with a non-NULL info fills it. */
static void
test_three_portrait_with_info (void)
{
  TileflipRect portrait = { .x = 0, .y = 0, .width = 1000, .height = 1600 };
  TileflipRect rects[3];
  TileflipLayoutInfo info;

  g_assert_true (tileflip_layout_compute_full (
      &portrait, 3, TILEFLIP_LAYOUT_ADAPTIVE, TILEFLIP_ORIENTATION_HORIZONTAL, 0, 0, MIN_W, MIN_H,
      rects, &info));

  g_assert_cmpuint (info.rows, ==, 2);
  g_assert_cmpuint (info.cols, ==, 2);
  g_assert_cmpuint (info.placed, ==, 3);
}

/* ===== rectangle helper guards and edges ===== */

static void
test_rect_helper_guards (void)
{
  TileflipRect a = { .x = 0, .y = 0, .width = 100, .height = 100 };

  g_test_expect_message ("TileFlip", G_LOG_LEVEL_CRITICAL,
                         "*tileflip_rect_overlaps*assertion 'a != NULL && b != NULL' failed");
  g_assert_false (tileflip_rect_overlaps (NULL, &a));
  g_test_assert_expected_messages ();

  g_test_expect_message ("TileFlip", G_LOG_LEVEL_CRITICAL,
                         "*tileflip_rect_contains*assertion 'outer != NULL && inner != NULL' failed");
  g_assert_false (tileflip_rect_contains (NULL, &a));
  g_test_assert_expected_messages ();
}

/* rect_contains fails on each side of the boundary. */
static void
test_rect_contains_edges (void)
{
  TileflipRect outer = { .x = 100, .y = 100, .width = 300, .height = 200 };
  TileflipRect inner;

  /* Above the top edge: y < outer.y. */
  inner = (TileflipRect) { .x = 150, .y = 80, .width = 50, .height = 50 };
  g_assert_false (tileflip_rect_contains (&outer, &inner));

  /* Left of the left edge: x < outer.x. */
  inner = (TileflipRect) { .x = 80, .y = 150, .width = 50, .height = 50 };
  g_assert_false (tileflip_rect_contains (&outer, &inner));

  /* Overflows on the right: x + width > outer right edge. */
  inner = (TileflipRect) { .x = 200, .y = 150, .width = 300, .height = 50 };
  g_assert_false (tileflip_rect_contains (&outer, &inner));

  /* Overflows at the bottom: y + height > outer bottom edge. */
  inner = (TileflipRect) { .x = 150, .y = 200, .width = 50, .height = 150 };
  g_assert_false (tileflip_rect_contains (&outer, &inner));

  /* Fully inside passes. */
  inner = (TileflipRect) { .x = 150, .y = 150, .width = 50, .height = 50 };
  g_assert_true (tileflip_rect_contains (&outer, &inner));
}

/* ===== adaptive grid chooser: the width-feasibility branch ===== */

/* A grid feasible on width but not on height is rejected. */
static void
test_choose_grid_height_infeasible (void)
{
  /* Two windows on a wide, short area: side by side fits, stacked does
   * not — the adaptive path must pick side by side, not the fallback. */
  TileflipRect squat = { .x = 0, .y = 0, .width = 1872, .height = 500 };
  TileflipRect rects[2];

  g_assert_true (tileflip_layout_compute_full (
      &squat, 2, TILEFLIP_LAYOUT_ADAPTIVE, TILEFLIP_ORIENTATION_HORIZONTAL, 0, 0, MIN_W, MIN_H,
      rects, NULL));

  /* Side by side: same y, stacked columns. */
  g_assert_cmpint (rects[0].y, ==, rects[1].y);
  g_assert_cmpint (rects[0].height, ==, 500);
}

int
main (int argc, char *argv[])
{
  g_test_init (&argc, &argv, NULL);

  g_test_add_func ("/tileflip/layout/branches/full-contract-guards", test_full_contract_guards);
  g_test_add_func ("/tileflip/layout/branches/single-with-info", test_single_window_with_info);
  g_test_add_func ("/tileflip/layout/branches/master-stack-stack-too-narrow", test_master_stack_stack_too_narrow);
  g_test_add_func ("/tileflip/layout/branches/master-stack-portrait-infeasible", test_master_stack_portrait_infeasible);
  g_test_add_func ("/tileflip/layout/branches/master-stack-portrait-master-too-short", test_master_stack_portrait_master_too_short);
  g_test_add_func ("/tileflip/layout/branches/master-stack-portrait-three-info", test_master_stack_portrait_three_with_info);
  g_test_add_func ("/tileflip/layout/branches/grid-infeasible", test_grid_infeasible);
  g_test_add_func ("/tileflip/layout/branches/grid-with-info", test_grid_with_info);
  g_test_add_func ("/tileflip/layout/branches/stacked-fallback-info", test_stacked_fallback_with_info);
  g_test_add_func ("/tileflip/layout/branches/three-landscape-info", test_three_landscape_with_info);
  g_test_add_func ("/tileflip/layout/branches/three-portrait-info", test_three_portrait_with_info);
  g_test_add_func ("/tileflip/layout/branches/rect-helper-guards", test_rect_helper_guards);
  g_test_add_func ("/tileflip/layout/branches/rect-contains-edges", test_rect_contains_edges);
  g_test_add_func ("/tileflip/layout/branches/grid-height-infeasible", test_choose_grid_height_infeasible);

  return g_test_run ();
}
