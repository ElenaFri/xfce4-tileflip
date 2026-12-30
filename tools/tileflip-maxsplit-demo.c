/*
 * tileflip-maxsplit-demo.c
 *
 * Reproduction driver for "a maximized window ends up smaller than the
 * others when tiling activates" (the Zed case): maximized-policy = TILE,
 * an equal vertical split, one maximized window among three.
 *
 * The maximized window must be unmaximized AND receive a slot equal to
 * the others, not a smaller leftover. maximized-demo only checked that it
 * got "a tile", never that the tile was equal — this driver does.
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
  gulong              a, b, c;

  (void) argc; (void) argv;

  if (g_getenv ("DISPLAY") == NULL)
    {
      fprintf (stderr, "no DISPLAY\n");
      return EXIT_FAILURE;
    }

  list = tileflip_window_list_new ();
  tiler = tileflip_tiler_new (list);
  config = tileflip_config_new ();

  /* The user's workspace-2 arrangement: equal vertical split, and the
   * maximized windows are tiled (not released). */
  config->strategy = TILEFLIP_LAYOUT_SPLIT;
  config->orientation = TILEFLIP_ORIENTATION_VERTICAL;
  config->maximized_policy = TILEFLIP_MAXIMIZED_TILE;
  tileflip_tiler_set_config (tiler, config);

  pump (500);

  g_spawn_command_line_async ("./build/tools/tileflip-test-window tfms-a", NULL);
  pump (900);
  g_spawn_command_line_async ("./build/tools/tileflip-test-window tfms-b", NULL);
  pump (900);
  g_spawn_command_line_async ("./build/tools/tileflip-test-window tfms-c", NULL);
  pump (2500);

  a = wait_discovered (list, "tfms-a");
  b = wait_discovered (list, "tfms-b");
  c = wait_discovered (list, "tfms-c");
  g_assert (a && b && c);

  printf ("--- maximized window in an equal split ---\n");

  /* C starts maximized, like Zed. */
  wnck_window_maximize (tileflip_window_list_find_wnck (list, c));
  pump (1000);
  if (!wnck_window_is_maximized (tileflip_window_list_find_wnck (list, c)))
    { fail ("FAIL: setup — C did not maximize"); return EXIT_FAILURE; }

  /*
   * Phase 1 — reproduce the user's history: the workspace was first tiled
   * under the default RELEASE policy, which excludes the maximized window.
   * The engine then remembers a layout WITHOUT C.
   */
  config->maximized_policy = TILEFLIP_MAXIMIZED_RELEASE;
  tileflip_tiler_set_config (tiler, config);
  if (!tileflip_tiler_tile (tiler, &error))
    { fail ("FAIL: phase-1 tile: %s", error->message); return EXIT_FAILURE; }
  pump (2500);
  tileflip_tiler_restore (tiler, NULL);
  pump (1500);

  /* Phase 2 — the user switches the policy to TILE and re-activates. C is
   * still maximized; it must now join the split with an EQUAL slot. */
  config->maximized_policy = TILEFLIP_MAXIMIZED_TILE;
  tileflip_tiler_set_config (tiler, config);

  if (!tileflip_tiler_tile (tiler, &error))
    { fail ("FAIL: tile: %s", error->message); return EXIT_FAILURE; }
  pump (3000);

  if (wnck_window_is_maximized (tileflip_window_list_find_wnck (list, c)))
    fail ("FAIL: C stayed maximized (TILE policy should unmaximize it)");
  else
    pass ("C was unmaximized");

  {
    TileflipRect ra = geometry_of (list, a);
    TileflipRect rb = geometry_of (list, b);
    TileflipRect rc = geometry_of (list, c);

    printf ("  A: %dx%d   B: %dx%d   C (was maximized): %dx%d\n",
            ra.width, ra.height, rb.width, rb.height, rc.width, rc.height);

    /* Vertical split: equal heights for all three (within a few px). */
    if (abs (ra.height - rb.height) <= 6 && abs (rb.height - rc.height) <= 6)
      pass ("the three windows have equal heights (C is not smaller)");
    else
      fail ("FAIL: unequal heights — the maximized window got a smaller "
            "slot (A %d, B %d, C %d)", ra.height, rb.height, rc.height);

    /* And C fills the full width like the others (vertical split). */
    if (abs (rc.width - ra.width) <= 6)
      pass ("C fills the full width like its neighbours");
    else
      fail ("FAIL: C width %d, neighbours %d", rc.width, ra.width);
  }

  tileflip_tiler_restore (tiler, NULL);
  pump (1500);

  {
    WnckWindow *wa = tileflip_window_list_find_wnck (list, a);
    WnckWindow *wb = tileflip_window_list_find_wnck (list, b);
    WnckWindow *wc = tileflip_window_list_find_wnck (list, c);

    if (wa) wnck_window_close (wa, 0);
    if (wb) wnck_window_close (wb, 0);
    if (wc) wnck_window_close (wc, 0);
  }
  pump (500);

  tileflip_config_free (config);
  tileflip_tiler_free (tiler);
  tileflip_window_list_free (list);

  printf ("%s: %d failure(s)\n",
          failures == 0 ? "RESULT: ALL PASS" : "RESULT: FAILURES", failures);
  return failures == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
