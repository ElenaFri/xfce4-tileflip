/*
 * tileflip-reconcile.c
 *
 * Implementation of the interactive-tiling geometry reconciliation.
 * See tileflip-reconcile.h for the semantics.
 *
 * The layout is modelled as separation LINES, not as pairwise shared
 * edges: moving one edge of a window moves the whole boundary line it
 * lies on. Windows on the shrinking side of the line give space (down to
 * their minimum), windows on the growing side take it. This keeps the
 * tiling gapless and non-overlapping for every drag, including corner
 * drags whose result reshapes two lines at once.
 *
 * Copyright (c) 2026 The TileFlip authors
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "tileflip-reconcile.h"

/* TRUE when @a and @b are within the boundary-matching tolerance. */
static gboolean
near (gint a, gint b)
{
  return ABS (a - b) <= TILEFLIP_RECONCILE_TOLERANCE_PX;
}

static gboolean
rect_equal (const TileflipRect *a,
            const TileflipRect *b)
{
  return a->x == b->x && a->y == b->y
         && a->width == b->width && a->height == b->height;
}

static gboolean
point_in (const TileflipRect *rect,
          gint               px,
          gint               py)
{
  return px >= rect->x && px < rect->x + rect->width
         && py >= rect->y && py < rect->y + rect->height;
}

/*
 * Slack of the shrinking side of a vertical line move: the windows whose
 * left edge sits on the line (they shrink when it moves right), or whose
 * right edge sits on it (they shrink when it moves left). Every window on
 * the shrinking side loses the same shift, so the binding constraint is
 * the smallest individual slack.
 *
 * Returns -1 when the shrinking side is empty (free move), otherwise the
 * smallest slack, possibly 0 (the line cannot move at all).
 */
static gint
vertical_line_slack (const TileflipRect *rects,
                     guint               n,
                     guint               moved,
                     gint                line_x,
                     gint                delta,
                     gint                min_width)
{
  gint  best = -1;
  guint i;

  for (i = 0; i < n; i++)
    {
      gint slack = -1;

      if (i == moved)
        continue;

      if (delta > 0 && near (rects[i].x, line_x))
        slack = rects[i].width - min_width;
      else if (delta < 0 && near (rects[i].x + rects[i].width, line_x))
        slack = rects[i].width - min_width;

      if (slack >= 0)
        best = (best < 0) ? slack : MIN (best, slack);
    }

  return best;
}

/* Same for a horizontal line (top/bottom edges). */
static gint
horizontal_line_slack (const TileflipRect *rects,
                       guint               n,
                       guint               moved,
                       gint                line_y,
                       gint                delta,
                       gint                min_height)
{
  gint  best = -1;
  guint i;

  for (i = 0; i < n; i++)
    {
      gint slack = -1;

      if (i == moved)
        continue;

      if (delta > 0 && near (rects[i].y, line_y))
        slack = rects[i].height - min_height;
      else if (delta < 0 && near (rects[i].y + rects[i].height, line_y))
        slack = rects[i].height - min_height;

      if (slack >= 0)
        best = (best < 0) ? slack : MIN (best, slack);
    }

  return best;
}

/*
 * Limits a line shift to what the shrinking side can give.
 * @slack: from vertical_line_slack()/horizontal_line_slack(); -1 = free.
 */
static gint
clamp_shift (gint delta,
             gint slack)
{
  if (slack < 0 || delta == 0)
    return delta;

  /* Shifting into the shrinking side: at most its slack. */
  if (delta > 0)
    return MIN (delta, slack);

  return MAX (delta, -slack);
}

/*
 * Moves the vertical line x == line_x by @delta: windows with an edge on
 * the line follow it (the ones on the shrinking side lose the shift, the
 * others gain it). The moved window itself is excluded: it is adjusted
 * separately from its own four edges.
 */
static void
shift_vertical_line (TileflipRect *rects,
                     guint         n,
                     guint         moved,
                     gint          line_x,
                     gint          delta,
                     gboolean     *out_changed)
{
  guint i;

  if (delta == 0)
    return;

  for (i = 0; i < n; i++)
    {
      if (i == moved)
        continue;

      /* Two independent ifs: a window can have its left edge on this
       * line and its right edge on another moved line at the same time. */
      if (near (rects[i].x, line_x))
        {
          rects[i].x += delta;
          rects[i].width -= delta;
          out_changed[i] = TRUE;
        }

      if (near (rects[i].x + rects[i].width, line_x))
        {
          rects[i].width += delta;
          out_changed[i] = TRUE;
        }
    }
}

/* Same for the horizontal line y == line_y. */
static void
shift_horizontal_line (TileflipRect *rects,
                       guint         n,
                       guint         moved,
                       gint          line_y,
                       gint          delta,
                       gboolean     *out_changed)
{
  guint i;

  if (delta == 0)
    return;

  for (i = 0; i < n; i++)
    {
      if (i == moved)
        continue;

      if (near (rects[i].y, line_y))
        {
          rects[i].y += delta;
          rects[i].height -= delta;
          out_changed[i] = TRUE;
        }

      if (near (rects[i].y + rects[i].height, line_y))
        {
          rects[i].height += delta;
          out_changed[i] = TRUE;
        }
    }
}

gboolean
tileflip_reconcile_resize (TileflipRect        *rects,
                           guint                n,
                           guint                moved,
                           const TileflipRect  *user_rect,
                           const TileflipRect  *area,
                           gint                 min_width,
                           gint                 min_height,
                           gboolean            *out_changed)
{
  TileflipRect  a;
  gint          dl, dr, dt, db;

  g_return_val_if_fail (rects != NULL, FALSE);
  g_return_val_if_fail (n == 0 || moved < n, FALSE);
  g_return_val_if_fail (user_rect != NULL, FALSE);
  g_return_val_if_fail (area != NULL, FALSE);
  g_return_val_if_fail (n == 0 || out_changed != NULL, FALSE);

  if (n == 0)
    return FALSE;

  memset (out_changed, 0, n * sizeof (gboolean));

  a = rects[moved];

  if (rect_equal (&a, user_rect))
    return FALSE;

  /* The per-edge shifts requested by the user. */
  dl = user_rect->x - a.x;
  dr = (user_rect->x + user_rect->width) - (a.x + a.width);
  dt = user_rect->y - a.y;
  db = (user_rect->y + user_rect->height) - (a.y + a.height);

  /* Clamp to the available area: only extending beyond it is limited. */
  if (dl < 0)
    dl = MAX (dl, area->x - a.x);
  if (dt < 0)
    dt = MAX (dt, area->y - a.y);
  if (dr > 0)
    dr = MIN (dr, (area->x + area->width) - (a.x + a.width));
  if (db > 0)
    db = MIN (db, (area->y + area->height) - (a.y + a.height));

  /* Clamp to what the shrinking side of each boundary line can give. */
  dl = clamp_shift (dl, vertical_line_slack (rects, n, moved, a.x, dl, min_width));
  dr = clamp_shift (dr, vertical_line_slack (rects, n, moved, a.x + a.width, dr, min_width));
  dt = clamp_shift (dt, horizontal_line_slack (rects, n, moved, a.y, dt, min_height));
  db = clamp_shift (db, horizontal_line_slack (rects, n, moved, a.y + a.height, db, min_height));

  /* Move the four boundary lines. */
  shift_vertical_line (rects, n, moved, a.x, dl, out_changed);
  shift_vertical_line (rects, n, moved, a.x + a.width, dr, out_changed);
  shift_horizontal_line (rects, n, moved, a.y, dt, out_changed);
  shift_horizontal_line (rects, n, moved, a.y + a.height, db, out_changed);

  /* The moved window itself: its edges sit on the four moved lines, and it
   * ends up between its old and requested rectangles, which both satisfy
   * the minimum, so it does too. */
  rects[moved].x = a.x + dl;
  rects[moved].width = a.width - dl + dr;
  rects[moved].y = a.y + dt;
  rects[moved].height = a.height - dt + db;
  out_changed[moved] = TRUE;

  return TRUE;
}

gboolean
tileflip_reconcile_move (TileflipRect        *rects,
                         guint                n,
                         guint                moved,
                         const TileflipRect  *user_rect,
                         gboolean            *out_changed)
{
  gint   cx, cy;
  guint  i, target = G_MAXUINT;

  g_return_val_if_fail (rects != NULL, FALSE);
  g_return_val_if_fail (n == 0 || moved < n, FALSE);
  g_return_val_if_fail (user_rect != NULL, FALSE);
  g_return_val_if_fail (n == 0 || out_changed != NULL, FALSE);

  if (n == 0)
    return FALSE;

  memset (out_changed, 0, n * sizeof (gboolean));

  if (rect_equal (&rects[moved], user_rect))
    return FALSE;

  /* Drop point: the centre of the moved window. */
  cx = user_rect->x + user_rect->width / 2;
  cy = user_rect->y + user_rect->height / 2;

  for (i = 0; i < n; i++)
    {
      if (i != moved && point_in (&rects[i], cx, cy))
        {
          target = i;
          break;
        }
    }

  if (target == G_MAXUINT)
    {
      /* Dropped outside the layout: snap back to the model. */
      out_changed[moved] = TRUE;
      return TRUE;
    }

  /* Swap the two windows. */
  {
    TileflipRect swap = rects[moved];

    rects[moved] = rects[target];
    rects[target] = swap;
  }

  out_changed[moved] = TRUE;
  out_changed[target] = TRUE;

  return TRUE;
}
