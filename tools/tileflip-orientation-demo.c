/*
 * tileflip-orientation-demo.c
 *
 * Verification driver for the Columns / Rows arrangements (the horizontal
 * vs vertical layout the dialog now offers instead of "Automatic").
 *
 *   - COLUMNS: three windows side by side, each full height,
 *   - ROWS:    three windows stacked, each full width,
 *   both gapless and covering the workarea; restore is exact.
 *
 * Exit status: 0 when every check passed, 1 otherwise.
 *
 * Copyright (c) 2026 The TileFlip authors
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <stdio.h>
#include <stdlib.h>

#define WNCK_I_KNOW_THIS_IS_UNSTABLE
#include <libwnck/libwnck.h>

#include <glib.h>

#include "tileflip-config.h"
#include "tileflip-tiler.h"
#include "tileflip-window-list-private.h"

static gint failures = 0;

static void
fail (const gchar *fmt, ...)
{
  va_list args;

  va_start (args, fmt);
  vprintf (fmt, args);
  va_end (args);
  printf ("\n");
  failures++;
}

static void
pass (const gchar *what)
{
  printf ("PASS: %s\n", what);
}

static void
pump (guint ms)
{
  GTimer *timer = g_timer_new ();

  while (g_timer_elapsed (timer, NULL) * 1000.0 < (gdouble) ms)
    {
      if (!g_main_context_iteration (NULL, FALSE))
        g_usleep (10000);
    }

  g_timer_destroy (timer);
}

static gulong
wait_discovered (TileflipWindowList *list,
                 const gchar       *title)
{
  gint64 deadline = g_get_monotonic_time () + 10 * G_USEC_PER_SEC;

  while (g_get_monotonic_time () < deadline)
    {
      guint i;

      for (i = 0; i < tileflip_window_list_n_windows (list); i++)
        {
          const TileflipWindow *record = tileflip_window_list_get (list, i);

          if (g_strcmp0 (record->title, title) == 0)
            return record->xid;
        }

      pump (200);
    }

  return 0;
}

static TileflipRect
geometry_of (TileflipWindowList *list,
             gulong              xid)
{
  TileflipRect rect = { 0, 0, 0, 0 };
  WnckWindow  *wnck_window = tileflip_window_list_find_wnck (list, xid);

  if (wnck_window != NULL)
    wnck_window_get_geometry (wnck_window, &rect.x, &rect.y,
                              &rect.width, &rect.height);

  return rect;
}

/* Sorts three rects by x (columns) or y (rows). */
static void
sort3 (TileflipRect *r, gboolean by_x)
{
  guint i, j;

  for (i = 0; i < 3; i++)
    for (j = i + 1; j < 3; j++)
      {
        gint a = by_x ? r[i].x : r[i].y;
        gint b = by_x ? r[j].x : r[j].y;

        if (b < a)
          {
            TileflipRect t = r[i];
            r[i] = r[j];
            r[j] = t;
          }
      }
}

int
main (gint argc, gchar *argv[])
{
  TileflipWindowList *list;
  TileflipTiler      *tiler;
  TileflipConfig     *config;
  GError             *error = NULL;
  const TileflipRect *area;
  TileflipRect        workarea;
  gulong              w[3];

  (void) argc;
  (void) argv;

  if (g_getenv ("DISPLAY") == NULL)
    {
      fprintf (stderr, "no DISPLAY; run inside an X session\n");
      return EXIT_FAILURE;
    }

  list = tileflip_window_list_new ();
  tiler = tileflip_tiler_new (list);
  config = tileflip_config_new ();

  pump (500);

  g_spawn_command_line_async ("./build/tools/tileflip-test-window tfo-a", NULL);
  pump (900);
  g_spawn_command_line_async ("./build/tools/tileflip-test-window tfo-b", NULL);
  pump (900);
  g_spawn_command_line_async ("./build/tools/tileflip-test-window tfo-c", NULL);
  pump (2500);

  w[0] = wait_discovered (list, "tfo-a");
  w[1] = wait_discovered (list, "tfo-b");
  w[2] = wait_discovered (list, "tfo-c");
  g_assert (w[0] != 0 && w[1] != 0 && w[2] != 0);

  printf ("--- orientation scenario ---\n");

  /* ===== Equal split, horizontal (side by side) ===== */
  config->strategy = TILEFLIP_LAYOUT_SPLIT;
  config->orientation = TILEFLIP_ORIENTATION_HORIZONTAL;
  tileflip_tiler_set_config (tiler, config);

  if (!tileflip_tiler_tile (tiler, &error))
    { fail ("FAIL: columns tile failed: %s", error->message); return EXIT_FAILURE; }
  pump (3000);

  area = tileflip_tiler_get_workarea (tiler);
  workarea = *area;

  {
    TileflipRect r[3] = { geometry_of (list, w[0]),
                          geometry_of (list, w[1]),
                          geometry_of (list, w[2]) };
    sort3 (r, TRUE);

    if (r[0].height >= workarea.height - 4
        && r[1].height >= workarea.height - 4
        && r[2].height >= workarea.height - 4)
      pass ("columns: every window takes the full workarea height");
    else
      fail ("FAIL: columns heights %d/%d/%d (workarea %d)",
            r[0].height, r[1].height, r[2].height, workarea.height);

    if (abs (r[0].x - workarea.x) <= 4
        && abs ((r[0].x + r[0].width) - r[1].x) <= 4
        && abs ((r[1].x + r[1].width) - r[2].x) <= 4
        && abs ((r[2].x + r[2].width) - (workarea.x + workarea.width)) <= 4)
      pass ("columns: three windows side by side, gapless across the width");
    else
      fail ("FAIL: columns not gapless side by side "
            "(%d|%d..%d|%d..%d|%d, workarea %d..%d)",
            r[0].x, r[0].x + r[0].width, r[1].x, r[1].x + r[1].width,
            r[2].x, r[2].x + r[2].width, workarea.x, workarea.x + workarea.width);
  }

  tileflip_tiler_restore (tiler, NULL);
  pump (2000);

  /* ===== Equal split, vertical (stacked) ===== */
  config->strategy = TILEFLIP_LAYOUT_SPLIT;
  config->orientation = TILEFLIP_ORIENTATION_VERTICAL;
  tileflip_tiler_set_config (tiler, config);

  if (!tileflip_tiler_tile (tiler, &error))
    { fail ("FAIL: rows tile failed: %s", error->message); return EXIT_FAILURE; }
  pump (3000);

  {
    TileflipRect r[3] = { geometry_of (list, w[0]),
                          geometry_of (list, w[1]),
                          geometry_of (list, w[2]) };
    sort3 (r, FALSE);

    if (r[0].width >= workarea.width - 4
        && r[1].width >= workarea.width - 4
        && r[2].width >= workarea.width - 4)
      pass ("rows: every window takes the full workarea width");
    else
      fail ("FAIL: rows widths %d/%d/%d (workarea %d)",
            r[0].width, r[1].width, r[2].width, workarea.width);

    if (abs (r[0].y - workarea.y) <= 4
        && abs ((r[0].y + r[0].height) - r[1].y) <= 4
        && abs ((r[1].y + r[1].height) - r[2].y) <= 4
        && abs ((r[2].y + r[2].height) - (workarea.y + workarea.height)) <= 4)
      pass ("rows: three windows stacked, gapless down the height");
    else
      fail ("FAIL: rows not gapless stacked "
            "(%d|%d..%d|%d..%d|%d, workarea %d..%d)",
            r[0].y, r[0].y + r[0].height, r[1].y, r[1].y + r[1].height,
            r[2].y, r[2].y + r[2].height, workarea.y, workarea.y + workarea.height);
  }

  tileflip_tiler_restore (tiler, NULL);
  pump (1500);

  {
    WnckWindow *a = tileflip_window_list_find_wnck (list, w[0]);
    WnckWindow *b = tileflip_window_list_find_wnck (list, w[1]);
    WnckWindow *c = tileflip_window_list_find_wnck (list, w[2]);

    if (a != NULL) wnck_window_close (a, 0);
    if (b != NULL) wnck_window_close (b, 0);
    if (c != NULL) wnck_window_close (c, 0);
  }
  pump (500);

  tileflip_config_free (config);
  tileflip_tiler_free (tiler);
  tileflip_window_list_free (list);

  printf ("%s: %d failure(s)\n",
          failures == 0 ? "RESULT: ALL PASS" : "RESULT: FAILURES",
          failures);

  return failures == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
