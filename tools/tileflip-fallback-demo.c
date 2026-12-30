/*
 * tileflip-fallback-demo.c
 *
 * Verification driver for the graceful fallback: when the chosen
 * arrangement cannot fit every window at its minimum size (a vertical
 * split of windows too tall to stack, as with a 326px-min gedit), the
 * engine must not refuse to tile. It falls back to the adaptive 2D layout
 * so every window still gets a non-overlapping place inside the workarea.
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
wait_discovered (TileflipWindowList *list, const gchar *title)
{
  gint64 deadline = g_get_monotonic_time () + 10 * G_USEC_PER_SEC;

  while (g_get_monotonic_time () < deadline)
    {
      guint i;

      for (i = 0; i < tileflip_window_list_n_windows (list); i++)
        {
          const TileflipWindow *r = tileflip_window_list_get (list, i);

          if (g_strcmp0 (r->title, title) == 0)
            return r->xid;
        }
      pump (200);
    }
  return 0;
}

static TileflipRect
geometry_of (TileflipWindowList *list, gulong xid)
{
  TileflipRect rect = { 0, 0, 0, 0 };
  WnckWindow  *w = tileflip_window_list_find_wnck (list, xid);

  if (w != NULL)
    wnck_window_get_geometry (w, &rect.x, &rect.y, &rect.width, &rect.height);
  return rect;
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
  guint               i, j;

  (void) argc; (void) argv;

  if (g_getenv ("DISPLAY") == NULL)
    {
      fprintf (stderr, "no DISPLAY\n");
      return EXIT_FAILURE;
    }

  list = tileflip_window_list_new ();
  tiler = tileflip_tiler_new (list);
  config = tileflip_config_new ();

  /* Vertical split, as the user set on the workspace with the tall gedit. */
  config->strategy = TILEFLIP_LAYOUT_SPLIT;
  config->orientation = TILEFLIP_ORIENTATION_VERTICAL;
  tileflip_tiler_set_config (tiler, config);

  pump (500);

  /* Three windows, one far too tall (500px minimum) to stack three ways
   * on a ~1170px workarea (1170/3 = 390 < 500): the vertical split is
   * infeasible, so the engine must fall back. */
  g_spawn_command_line_async ("./build/tools/tileflip-test-window tffb-a", NULL);
  pump (900);
  g_spawn_command_line_async ("./build/tools/tileflip-test-window tffb-b", NULL);
  pump (900);
  g_spawn_command_line_async (
      "./build/tools/tileflip-test-window tffb-c --min 600x500", NULL);
  pump (2500);

  w[0] = wait_discovered (list, "tffb-a");
  w[1] = wait_discovered (list, "tffb-b");
  w[2] = wait_discovered (list, "tffb-c");
  g_assert (w[0] && w[1] && w[2]);

  printf ("--- infeasible vertical split falls back ---\n");

  if (!tileflip_tiler_tile (tiler, &error))
    {
      fail ("FAIL: tiling refused instead of falling back: %s",
            error != NULL ? error->message : "(no error)");
      return EXIT_FAILURE;
    }
  pass ("tiling succeeded (did not refuse the infeasible vertical split)");
  pump (3000);

  area = tileflip_tiler_get_workarea (tiler);
  workarea = *area;

  {
    TileflipRect r[3] = { geometry_of (list, w[0]),
                          geometry_of (list, w[1]),
                          geometry_of (list, w[2]) };
    gboolean inside = TRUE, overlap = FALSE;

    for (i = 0; i < 3; i++)
      {
        if (r[i].x < workarea.x - 2 || r[i].y < workarea.y - 2
            || r[i].x + r[i].width > workarea.x + workarea.width + 2
            || r[i].y + r[i].height > workarea.y + workarea.height + 2)
          inside = FALSE;

        for (j = i + 1; j < 3; j++)
          if (r[i].x < r[j].x + r[j].width && r[j].x < r[i].x + r[i].width
              && r[i].y < r[j].y + r[j].height && r[j].y < r[i].y + r[i].height)
            overlap = TRUE;
      }

    if (!overlap)
      pass ("the fallback layout has no overlap");
    else
      fail ("FAIL: windows overlap in the fallback layout");

    if (inside)
      pass ("every window stays inside the workarea");
    else
      fail ("FAIL: a window escapes the workarea");

    /* The tall window got a slot at least its minimum height. */
    {
      TileflipRect rc = geometry_of (list, w[2]);

      if (rc.height >= 500 - 4)
        pass ("the tall window got a slot that respects its 500px minimum");
      else
        fail ("FAIL: the tall window is %d px high, below its 500px minimum",
              rc.height);
    }
  }

  tileflip_tiler_restore (tiler, NULL);
  pump (1500);

  {
    WnckWindow *a = tileflip_window_list_find_wnck (list, w[0]);
    WnckWindow *b = tileflip_window_list_find_wnck (list, w[1]);
    WnckWindow *c = tileflip_window_list_find_wnck (list, w[2]);

    if (a) wnck_window_close (a, 0);
    if (b) wnck_window_close (b, 0);
    if (c) wnck_window_close (c, 0);
  }
  pump (500);

  tileflip_config_free (config);
  tileflip_tiler_free (tiler);
  tileflip_window_list_free (list);

  printf ("%s: %d failure(s)\n",
          failures == 0 ? "RESULT: ALL PASS" : "RESULT: FAILURES", failures);
  return failures == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
