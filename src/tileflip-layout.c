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
      gdouble cell_aspect = (gdouble) (area->width / cols)
                            / (gdouble) (area->height / rows);
      gdouble aspect_penalty = ABS (log (cell_aspect / area_aspect));
      gboolean better = FALSE;

      if (!found)
        better = TRUE;
      else if (waste != best_waste)
        better = waste < best_waste;
      else
        {
          gdouble diff = aspect_penalty - best_aspect_penalty;
          /* Tolerance on floating point comparisons. */
          if (diff < -1e-9)
            better = TRUE;
          else if (diff <= 1e-9 && rows < best_rows)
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
tileflip_layout_compute (const TileflipRect  *area,
                          guint                n_windows,
                          gint                 min_width,
                          gint                 min_height,
                          TileflipRect        *out_rects,
                          TileflipLayoutInfo  *info)
{
  guint rows, cols;

  g_return_val_if_fail (area != NULL, FALSE);
  g_return_val_if_fail (area->width > 0 && area->height > 0, FALSE);
  g_return_val_if_fail (n_windows == 0 || out_rects != NULL, FALSE);

  if (info != NULL)
    {
      info->rows = 0;
      info->cols = 0;
      info->placed = 0;
    }

  if (n_windows == 0)
    return TRUE;

  /* 1 window: the whole area. */
  if (n_windows == 1)
    {
      out_rects[0] = *area;
      if (info != NULL)
        {
          info->rows = 1;
          info->cols = 1;
          info->placed = 1;
        }
      return TRUE;
    }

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
