/*
 * tileflip-layout.c
 *
 * Implementation of the pure tiling layout computation.
 * See tileflip-layout.h for the layout rules.
 *
 * Copyright (c) 2026 The TileFlip authors
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <math.h>

#include "tileflip-layout.h"

/*
 * Grid layouts distribute the area with integer division; the last row and
 * column absorb the rounding remainder so the area is fully covered.
 */
static void
fill_grid (const TileflipRect *area,
           guint               rows,
           guint               cols,
           guint               n_windows,
           TileflipRect       *out_rects)
{
  guint base_w = area->width / cols;
  guint base_h = area->height / rows;
  guint extra_w = area->width % cols;
  guint extra_h = area->height % rows;
  guint index = 0;

  for (guint row = 0; row < rows && index < n_windows; row++)
    {
      gint y = area->y + (gint) (row * base_h + MIN (row, extra_h) * 1);
      gint h = (gint) base_h + (row < extra_h ? 1 : 0);

      for (guint col = 0; col < cols && index < n_windows; col++)
        {
          gint x = area->x + (gint) (col * base_w + MIN (col, extra_w));
          gint w = (gint) base_w + (col < extra_w ? 1 : 0);

          out_rects[index].x = x;
          out_rects[index].y = y;
          out_rects[index].width = w;
          out_rects[index].height = h;
          index++;
        }
    }
}

/* Feasibility of a rows x cols grid for windows with the given minimums. */
static gboolean
grid_feasible (const TileflipRect *area,
               guint               rows,
               guint               cols,
               gint                min_width,
               gint                min_height)
{
  return (gint) (area->width / cols) >= min_width
         && (gint) (area->height / rows) >= min_height;
}

/*
 * Adaptive grid for n >= 2 windows. Among all feasible grids whose cell
 * count is at least n, pick the one that:
 *   1. wastes the fewest empty cells, then
 *   2. has cells whose aspect ratio is closest to the area's own aspect
 *      (so layouts feel proportioned like the screen), then
 *   3. prefers fewer rows (wider windows on landscape screens).
 *
 * Returns TRUE and fills rows/cols when a feasible grid exists.
 */
static gboolean
choose_grid (const TileflipRect *area,
             guint               n_windows,
             gint                min_width,
             gint                min_height,
             guint              *out_rows,
             guint              *out_cols)
{
  gdouble area_aspect = (gdouble) area->width / (gdouble) area->height;
  gboolean found = FALSE;
  guint best_rows = 0, best_cols = 0;
  gint best_waste = 0;
  gdouble best_aspect_penalty = 0.0;

  for (guint rows = 1; rows <= n_windows; rows++)
    {
      guint cols = (n_windows + rows - 1) / rows;

      if (!grid_feasible (area, rows, cols, min_width, min_height))
        continue;

      gint waste = (gint) (rows * cols - n_windows);
      /* The aspect penalty ranks candidate grids: it must compare the
       * EXACT cell shapes, not integer-truncated ones, or a grid can win
       * on rounding artefacts rather than geometry. */
      gdouble cell_aspect = ((gdouble) area->width / cols)
                            / ((gdouble) area->height / rows);
      gdouble aspect_penalty = ABS (log (cell_aspect / area_aspect));
      gboolean better = FALSE;

      if (!found)
        better = TRUE;
      else if (waste != best_waste)
        better = waste < best_waste;
      else
        {
          gdouble diff = aspect_penalty - best_aspect_penalty;

          /* Tolerance on floating point comparisons. (No rows tie-break:
           * rows ascend in the loop, a later candidate can never have
           * fewer rows than the current best.) */
          if (diff < -1e-9)
            better = TRUE;
        }

      if (better)
        {
          found = TRUE;
          best_rows = rows;
          best_cols = cols;
          best_waste = waste;
          best_aspect_penalty = aspect_penalty;
        }
    }

  if (found)
    {
      *out_rows = best_rows;
      *out_cols = best_cols;
    }

  return found;
}

gboolean
tileflip_layout_compute (const TileflipRect   *area,
                          guint                 n_windows,
                          gint                  min_width,
                          gint                  min_height,
                          TileflipRect         *out_rects,
                          TileflipLayoutInfo   *info)
{
  return tileflip_layout_compute_full (area, n_windows,
                                       TILEFLIP_LAYOUT_ADAPTIVE,
                                       TILEFLIP_ORIENTATION_HORIZONTAL, 0, 0,
                                       min_width, min_height,
                                       out_rects, info);
}

static gboolean
layout_adaptive_body (const TileflipRect  *area,
                      guint                n_windows,
                      gint                min_width,
                      gint                min_height,
                      TileflipRect        *out_rects,
                      TileflipLayoutInfo  *info)
{
  guint rows, cols;

  /* Precondition: called only from tileflip_layout_compute_full(),
   * which already validated the arguments and handled n_windows <= 1.
   * No defensive duplication here — the guards would be dead code. */

  /* 2 windows: side by side, stacked when the area is too narrow. */
  if (n_windows == 2)
    {
      if (grid_feasible (area, 1, 2, min_width, min_height))
        {
          fill_grid (area, 1, 2, 2, out_rects);
          if (info != NULL)
            {
              info->rows = 1;
              info->cols = 2;
              info->placed = 2;
            }
        }
      else if (grid_feasible (area, 2, 1, min_width, min_height))
        {
          fill_grid (area, 2, 1, 2, out_rects);
          if (info != NULL)
            {
              info->rows = 2;
              info->cols = 1;
              info->placed = 2;
            }
        }
      else
        return FALSE;

      return TRUE;
    }

  /*
   * 3 windows: one large area plus two stacked smaller areas. On a wide
   * area the large one is the left half; on a portrait area it is the top
   * half (same shape reasoning as the adaptive grid).
   */
  if (n_windows == 3)
    {
      if (area->width >= area->height
          && grid_feasible (area, 1, 2, min_width, min_height))
        {
          /* Wide area: large area on the left, two stacked on the right. */
          out_rects[0].x = area->x;
          out_rects[0].y = area->y;
          out_rects[0].width = area->width / 2;
          out_rects[0].height = area->height;
          out_rects[1].x = area->x + area->width / 2;
          out_rects[1].y = area->y;
          out_rects[1].width = area->width - area->width / 2;
          out_rects[1].height = area->height / 2;
          out_rects[2].x = out_rects[1].x;
          out_rects[2].y = area->y + area->height / 2;
          out_rects[2].width = out_rects[1].width;
          out_rects[2].height = area->height - area->height / 2;

          if (info != NULL)
            {
              info->rows = 2;
              info->cols = 2;
              info->placed = 3;
            }
          return TRUE;
        }
      if (area->width < area->height
          && grid_feasible (area, 2, 1, min_width, min_height))
        {
          /* Portrait: large on top, two side by side below. */
          out_rects[0].x = area->x;
          out_rects[0].y = area->y;
          out_rects[0].width = area->width;
          out_rects[0].height = area->height / 2;
          out_rects[1].x = area->x;
          out_rects[1].y = area->y + area->height / 2;
          out_rects[1].width = area->width / 2;
          out_rects[1].height = area->height - area->height / 2;
          out_rects[2].x = area->x + area->width / 2;
          out_rects[2].y = out_rects[1].y;
          out_rects[2].width = area->width - area->width / 2;
          out_rects[2].height = out_rects[1].height;

          if (info != NULL)
            {
              info->rows = 2;
              info->cols = 2;
              info->placed = 3;
            }
          return TRUE;
        }

      /* Fall back to the adaptive grid if the classic shape does not fit. */
    }

  /* 4+ windows (and the 3-window fallback): adaptive grid. */
  if (!choose_grid (area, n_windows, min_width, min_height, &rows, &cols))
    return FALSE;

  fill_grid (area, rows, cols, n_windows, out_rects);

  if (info != NULL)
    {
      info->rows = rows;
      info->cols = cols;
      info->placed = n_windows;
    }

  return TRUE;
}

/*
 * Master-stack: one large "master" area and the other windows stacked
 * next to it. The orientation decides the master side: the left half when
 * horizontal, the top half when vertical.
 */
static gboolean
layout_master_stack (const TileflipRect  *area,
                      guint                n_windows,
                      gint                 min_width,
                      gint                 min_height,
                      gboolean             horizontal,
                      TileflipRect        *out_rects)
{
  /* Precondition: compute_full handled n_windows <= 1. */

  if (horizontal)
    {
      gint master_width = area->width / 2;
      gint stack_height = area->height / (gint) (n_windows - 1);
      gint i;

      /* The stack cells must stay usable. */
      if (stack_height < min_height || area->width - master_width < min_width)
        return FALSE;

      out_rects[0].x = area->x;
      out_rects[0].y = area->y;
      out_rects[0].width = master_width;
      out_rects[0].height = area->height;

      for (i = 1; i < (gint) n_windows; i++)
        {
          out_rects[i].x = area->x + master_width;
          out_rects[i].y = area->y + (i - 1) * stack_height;
          out_rects[i].width = area->width - master_width;
          out_rects[i].height = (i == (gint) n_windows - 1)
                                 ? area->height - (i - 1) * stack_height
                                 : stack_height;
        }
    }
  else
    {
      gint master_height = area->height / 2;
      gint stack_width = area->width / (gint) (n_windows - 1);
      gint i;

      if (stack_width < min_width || area->height - master_height < min_height)
        return FALSE;

      out_rects[0].x = area->x;
      out_rects[0].y = area->y;
      out_rects[0].width = area->width;
      out_rects[0].height = master_height;

      for (i = 1; i < (gint) n_windows; i++)
        {
          out_rects[i].x = area->x + (i - 1) * stack_width;
          out_rects[i].y = area->y + master_height;
          out_rects[i].width = (i == (gint) n_windows - 1)
                                 ? area->width - (i - 1) * stack_width
                                 : stack_width;
          out_rects[i].height = area->height - master_height;
        }
    }

  return TRUE;
}

/*
 * Columns: every window in a single row, side by side (a horizontal
 * arrangement). Rows: every window in a single column, stacked (a
 * vertical arrangement). Both reuse the grid filler, which already
 * distributes the rounding remainder so the area is fully covered.
 */
static gboolean
layout_line (const TileflipRect  *area,
             guint                n_windows,
             gint                 min_width,
             gint                 min_height,
             gboolean             horizontal,
             TileflipRect        *out_rects,
             TileflipLayoutInfo  *info)
{
  guint rows = horizontal ? 1 : n_windows;
  guint cols = horizontal ? n_windows : 1;

  if (!grid_feasible (area, rows, cols, min_width, min_height))
    return FALSE;

  fill_grid (area, rows, cols, n_windows, out_rects);

  if (info != NULL)
    {
      info->rows = rows;
      info->cols = cols;
      info->placed = n_windows;
    }

  return TRUE;
}

/* Grid for every count: reuse the adaptive grid chooser with the special
 * layouts disabled. */
static gboolean
layout_grid (const TileflipRect  *area,
             guint                n_windows,
             gint                 min_width,
             gint                 min_height,
             TileflipRect        *out_rects,
             TileflipLayoutInfo  *info)
{
  guint rows, cols;

  if (!choose_grid (area, n_windows, min_width, min_height, &rows, &cols))
    return FALSE;

  fill_grid (area, rows, cols, n_windows, out_rects);

  if (info != NULL)
    {
      info->rows = rows;
      info->cols = cols;
      info->placed = n_windows;
    }

  return TRUE;
}

/* Insets every rectangle by the gap: half on each side, the odd pixel
 * going to the right and bottom edges. */
static void
apply_gap (TileflipRect *rects,
           guint         n,
           gint          gap)
{
  guint i;

  if (gap <= 0)
    return;

  for (i = 0; i < n; i++)
    {
      gint inset = gap / 2;

      rects[i].x += inset;
      rects[i].y += inset;
      rects[i].width = MAX (rects[i].width - gap, 1);
      rects[i].height = MAX (rects[i].height - gap, 1);
    }
}

/*
 * The historical adaptive layout: 2 side by side, 3 as one large area
 * plus two stacked, 4 as a balanced 2x2 grid, more as an adaptive grid.
 */

gboolean
tileflip_layout_compute_full (const TileflipRect      *area,
                              guint                    n_windows,
                              TileflipLayoutStrategy   strategy,
                              TileflipOrientation      orientation,
                              gint                     gap,
                              gint                     margin,
                              gint                     min_width,
                              gint                     min_height,
                              TileflipRect            *out_rects,
                              TileflipLayoutInfo      *info)
{
  TileflipRect effective;
  gboolean     ok;
  gint         effective_min_width;
  gint         effective_min_height;

  g_return_val_if_fail (area != NULL, FALSE);
  g_return_val_if_fail (area->width > 0 && area->height > 0, FALSE);
  g_return_val_if_fail (n_windows == 0 || out_rects != NULL, FALSE);

  /* The margin shrinks the available area before anything else. */
  margin = MAX (margin, 0);
  effective.x = area->x + margin;
  effective.y = area->y + margin;
  effective.width = MAX (area->width - 2 * margin, 1);
  effective.height = MAX (area->height - 2 * margin, 1);

  /* The gap insets each window, so the minimums must fit inside a gapless
   * cell for the layout to be honest about feasibility. */
  gap = MAX (gap, 0);
  effective_min_width = MAX (min_width + gap, min_width);
  effective_min_height = MAX (min_height + gap, min_height);

  if (n_windows == 0)
    return TRUE;

  if (n_windows == 1)
    {
      out_rects[0] = effective;
      apply_gap (out_rects, 1, gap);
      if (info != NULL)
        {
          info->rows = 1;
          info->cols = 1;
          info->placed = 1;
        }
      return TRUE;
    }

  switch (strategy)
    {
    case TILEFLIP_LAYOUT_MASTER_STACK:
      ok = layout_master_stack (&effective, n_windows,
                                effective_min_width, effective_min_height,
                                orientation == TILEFLIP_ORIENTATION_HORIZONTAL,
                                out_rects);
      if (ok && info != NULL)
        {
          info->rows = 1;
          info->cols = 2;
          info->placed = n_windows;
        }
      break;

    case TILEFLIP_LAYOUT_GRID:
      ok = layout_grid (&effective, n_windows,
                        effective_min_width, effective_min_height,
                        out_rects, info);
      break;

    case TILEFLIP_LAYOUT_SPLIT:
      ok = layout_line (&effective, n_windows,
                        effective_min_width, effective_min_height,
                        orientation == TILEFLIP_ORIENTATION_HORIZONTAL,
                        out_rects, info);
      break;

    case TILEFLIP_LAYOUT_ADAPTIVE:
    default:
      ok = layout_adaptive_body (&effective, n_windows,
                                  effective_min_width, effective_min_height,
                                  out_rects, info);
      break;
    }

  if (!ok)
    return FALSE;

  apply_gap (out_rects, n_windows, gap);

  return TRUE;
}

gboolean
tileflip_rect_overlaps (const TileflipRect *a,
                        const TileflipRect *b)
{
  g_return_val_if_fail (a != NULL && b != NULL, FALSE);

  return a->x < b->x + b->width
         && b->x < a->x + a->width
         && a->y < b->y + b->height
         && b->y < a->y + a->height;
}

gboolean
tileflip_rect_contains (const TileflipRect *outer,
                        const TileflipRect *inner)
{
  g_return_val_if_fail (outer != NULL && inner != NULL, FALSE);

  return inner->x >= outer->x
         && inner->y >= outer->y
         && inner->x + inner->width <= outer->x + outer->width
         && inner->y + inner->height <= outer->y + outer->height;
}

gchar *
tileflip_rect_to_string (const TileflipRect *rect)
{
  if (rect == NULL)
    return g_strdup ("(null)");

  return g_strdup_printf ("(%d,%d) %dx%d",
                          rect->x, rect->y, rect->width, rect->height);
}
