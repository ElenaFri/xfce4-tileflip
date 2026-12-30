/*
 * tileflip-gap-demo.c
 *
 * Verification driver for the "Spacing (px)" setting: it must correspond
 * to the space between the tiled windows, including through the
 * remembered-layout path.
 *
 * Scenario:
 *   1. tile two windows with gap = 0 — they touch,
 *   2. restore, change the spacing to 24, re-activate: the remembered
 *      layout must NOT override the new spacing — the windows must now
 *      sit 24 px apart (the explicit setting outranks the layout memory),
 *   3. restore: exact originals.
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

/* The horizontal space between the two windows, in pixels. */
static gint
space_between (TileflipWindowList *list, gulong a, gulong b)
{
  TileflipRect ra = geometry_of (list, a);
  TileflipRect rb = geometry_of (list, b);
  const TileflipRect *left = ra.x <= rb.x ? &ra : &rb;
  const TileflipRect *right = left == &ra ? &rb : &ra;

  return right->x - (left->x + left->width);
}

int
main (gint argc, gchar *argv[])
{
  TileflipWindowList *list;
  TileflipTiler      *tiler;
  TileflipConfig     *config;
  GError             *error = NULL;
  gulong              a, b;
  TileflipRect        orig_a, orig_b;
  gint                space;

  (void) argc; (void) argv;

  if (g_getenv ("DISPLAY") == NULL)
    {
      fprintf (stderr, "no DISPLAY\n");
      return EXIT_FAILURE;
    }

  list = tileflip_window_list_new ();
  tiler = tileflip_tiler_new (list);
  config = tileflip_config_new ();
  config->strategy = TILEFLIP_LAYOUT_SPLIT;
  config->orientation = TILEFLIP_ORIENTATION_HORIZONTAL;
  config->gap = 0;
  tileflip_tiler_set_config (tiler, config);

  pump (500);

  g_spawn_command_line_async ("./build/tools/tileflip-test-window tfg-a", NULL);
  pump (900);
  g_spawn_command_line_async ("./build/tools/tileflip-test-window tfg-b", NULL);
  pump (2500);

  a = wait_discovered (list, "tfg-a");
  b = wait_discovered (list, "tfg-b");
  g_assert (a && b);
  orig_a = geometry_of (list, a);
  orig_b = geometry_of (list, b);

  printf ("--- spacing scenario ---\n");

  /* 1. Tile with gap 0: the windows touch. */
  if (!tileflip_tiler_tile (tiler, &error))
    { fail ("FAIL: tile: %s", error->message); return EXIT_FAILURE; }
  pump (2500);

  space = space_between (list, a, b);
  if (abs (space) <= 4)
    pass ("gap 0: the windows touch");
  else
    fail ("FAIL: gap 0, but %d px between the windows", space);

  tileflip_tiler_restore (tiler, NULL);
  pump (1500);

  /* 2. Change the spacing, re-activate: the remembered layout must not
   *    override the new setting. */
  config->gap = 24;
  tileflip_tiler_set_config (tiler, config);

  if (!tileflip_tiler_tile (tiler, &error))
    { fail ("FAIL: re-tile: %s", error->message); return EXIT_FAILURE; }
  pump (2500);

  space = space_between (list, a, b);
  if (abs (space - 24) <= 4)
    pass ("gap 24: exactly 24 px between the windows (even from memory)");
  else
    fail ("FAIL: spacing set to 24, but %d px between the windows — "
          "the remembered layout ignored the setting", space);

  /* 3. Restore: the exact originals. */
  tileflip_tiler_restore (tiler, NULL);
  pump (1500);

  {
    TileflipRect ra = geometry_of (list, a);
    TileflipRect rb = geometry_of (list, b);

    if (ra.x == orig_a.x && ra.y == orig_a.y
        && ra.width == orig_a.width && ra.height == orig_a.height
        && rb.x == orig_b.x && rb.y == orig_b.y
        && rb.width == orig_b.width && rb.height == orig_b.height)
      pass ("restore: the exact original desktop is back");
    else
      fail ("FAIL: restore did not return the originals");
  }

  {
    WnckWindow *wa = tileflip_window_list_find_wnck (list, a);
    WnckWindow *wb = tileflip_window_list_find_wnck (list, b);

    if (wa) wnck_window_close (wa, 0);
    if (wb) wnck_window_close (wb, 0);
  }
  pump (500);

  tileflip_config_free (config);
  tileflip_tiler_free (tiler);
  tileflip_window_list_free (list);

  printf ("%s: %d failure(s)\n",
          failures == 0 ? "RESULT: ALL PASS" : "RESULT: FAILURES", failures);
  return failures == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
