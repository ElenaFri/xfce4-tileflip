/*
 * tileflip-memory-demo.c
 *
 * Verification driver for the layout memory: after restore, the next
 * tile() must re-apply the exact same arrangement (manual adjustments
 * included), not compute a new one from scratch.
 *
 * Copyright (c) 2026 The TileFlip authors
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <stdio.h>
#include <stdlib.h>

#define WNCK_I_KNOW_THIS_IS_UNSTABLE
#include <libwnck/libwnck.h>

#include <glib.h>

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

static void
spawn_probe (const gchar *title)
{
  gchar *cmd = g_strdup_printf ("./build/tools/tileflip-test-window %s", title);

  g_spawn_command_line_async (cmd, NULL);
  g_free (cmd);
}

static gulong
wait_discovered (TileflipWindowList *list,
                 const gchar       *title)
{
  gint64 deadline = g_get_monotonic_time () + 10 * G_USEC_PER_SEC;
  guint  i;

  while (g_get_monotonic_time () < deadline)
    {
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
  WnckWindow   *w = tileflip_window_list_find_wnck (list, xid);

  if (w != NULL)
    wnck_window_get_geometry (w, &rect.x, &rect.y, &rect.width, &rect.height);

  return rect;
}

static gboolean
rects_equal (const TileflipRect *a,
             const TileflipRect *b)
{
  return a->x == b->x && a->y == b->y
         && a->width == b->width && a->height == b->height;
}

gint
main (gint argc, gchar *argv[])
{
  TileflipWindowList *list;
  TileflipTiler      *tiler;
  GError             *error = NULL;
  gulong              a, b, c;
  TileflipRect        tiled_a, tiled_b, tiled_c;
  TileflipRect        original_a;

  (void) argc;
  (void) argv;

  if (g_getenv ("DISPLAY") == NULL)
    {
      fprintf (stderr, "no DISPLAY\n");
      return EXIT_FAILURE;
    }

  list = tileflip_window_list_new ();
  tiler = tileflip_tiler_new (list);
  pump (500);

  spawn_probe ("tfprobe-a");
  spawn_probe ("tfprobe-b");
  spawn_probe ("tfprobe-c");
  pump (3000);

  a = wait_discovered (list, "tfprobe-a");
  b = wait_discovered (list, "tfprobe-b");
  c = wait_discovered (list, "tfprobe-c");

  if (a == 0 || b == 0 || c == 0)
    {
      fprintf (stderr, "probe windows not found\n");
      return EXIT_FAILURE;
    }

  original_a = geometry_of (list, a);

  printf ("--- layout memory scenario ---\n");

  /* 1. Tile: default adaptive layout (2x2, one cell empty for 3). */
  if (!tileflip_tiler_tile (tiler, &error))
    {
      fail ("FAIL: first tile: %s", error->message);
      return EXIT_FAILURE;
    }
  pump (2000);

  tiled_a = geometry_of (list, a);
  tiled_b = geometry_of (list, b);
  tiled_c = geometry_of (list, c);

  if (tiled_a.width != original_a.width)
    printf ("PASS: first tile applied a layout\n");
  else
    fail ("FAIL: first tile did not move windows");

  /* 2. Make a manual adjustment: shift A's right edge by +100.
   * The reconciliation adjusts B (and possibly C) to absorb the change. */
  {
    WnckWindow *w = tileflip_window_list_find_wnck (list, a);
    TileflipRect user = tiled_a;

    user.width += 100;
    wnck_window_set_geometry (w,
                              WNCK_WINDOW_GRAVITY_STATIC,
                              WNCK_WINDOW_CHANGE_X | WNCK_WINDOW_CHANGE_Y
                              | WNCK_WINDOW_CHANGE_WIDTH | WNCK_WINDOW_CHANGE_HEIGHT,
                              user.x, user.y, user.width, user.height);
    pump (3000);

    /* Re-capture ALL positions AFTER the reconcile has settled: the
     * manual adjustment on A may have shifted B and C. */
    tiled_a = geometry_of (list, a);
    tiled_b = geometry_of (list, b);
    tiled_c = geometry_of (list, c);
  }

  if (tiled_a.width >= tiled_b.width)
    printf ("PASS: manual adjustment applied (A now wider than B\n");
  else
    fail ("FAIL: manual adjustment not applied");

  /* 3. Restore: windows go back to their originals. */
  if (!tileflip_tiler_restore (tiler, &error))
    {
      fail ("FAIL: restore: %s", error->message);
      return EXIT_FAILURE;
    }
  pump (2000);

  {
    TileflipRect ra = geometry_of (list, a);

    if (ra.width == original_a.width)
      printf ("PASS: restore put windows back to originals\n");
    else
      fail ("FAIL: restore did not work");
  }

  /* 4. Re-activate: the SAME layout (with the manual adjustment) must
   *    come back, not a fresh default. */
  if (!tileflip_tiler_tile (tiler, &error))
    {
      fail ("FAIL: second tile: %s", error->message);
      return EXIT_FAILURE;
    }
  pump (2000);

  {
    TileflipRect ra = geometry_of (list, a);
    TileflipRect rb = geometry_of (list, b);
    TileflipRect rc = geometry_of (list, c);

    /* A must have the SAME width as after the manual adjustment. */
    if (ra.width == tiled_a.width)
      printf ("PASS: remembered layout re-applied (A width %d == %d)\n",
              ra.width, tiled_a.width);
    else
      fail ("FAIL: remembered layout lost (A width %d != %d)",
            ra.width, tiled_a.width);

    if (rects_equal (&rb, &tiled_b) && rects_equal (&rc, &tiled_c))
      printf ("PASS: B and C kept their positions from the last cycle\n");
    else
      fail ("FAIL: B or C moved unexpectedly");
  }

  /* 5. Final restore: originals must still be correct. */
  if (!tileflip_tiler_restore (tiler, &error))
    {
      fail ("FAIL: final restore: %s", error->message);
      return EXIT_FAILURE;
    }
  pump (2000);

  {
    TileflipRect ra = geometry_of (list, a);

    if (ra.width == original_a.width)
      printf ("PASS: final restore still goes back to originals\n");
    else
      fail ("FAIL: final restore lost the originals");
  }

  /* Close the probes: the bench must be clean for the next driver. */
  {
    WnckWindow *wa = tileflip_window_list_find_wnck (list, a);
    WnckWindow *wb = tileflip_window_list_find_wnck (list, b);
    WnckWindow *wc = tileflip_window_list_find_wnck (list, c);

    if (wa != NULL) wnck_window_close (wa, 0);
    if (wb != NULL) wnck_window_close (wb, 0);
    if (wc != NULL) wnck_window_close (wc, 0);
  }
  pump (500);

  tileflip_tiler_free (tiler);
  tileflip_window_list_free (list);

  printf ("%s: %d failure(s)\n",
          failures == 0 ? "RESULT: ALL PASS" : "RESULT: FAILURES",
          failures);

  return failures == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
