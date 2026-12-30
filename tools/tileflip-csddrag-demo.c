/*
 * tileflip-csddrag-demo.c
 *
 * Reproduction driver: a FLOATING client-side-decoration window (Brave,
 * Zed…) is the master; the user drags its edge (raw width, like a real WM
 * edge drag); the tiling is disabled — the CSD window must come back to
 * its EXACT original geometry, like every other window.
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
  gulong              csd, plain_a;
  TileflipRect        orig_csd, orig_a;

  (void) argc; (void) argv;

  if (g_getenv ("DISPLAY") == NULL)
    {
      fprintf (stderr, "no DISPLAY\n");
      return EXIT_FAILURE;
    }

  list = tileflip_window_list_new ();
  tiler = tileflip_tiler_new (list);
  config = tileflip_config_new ();
  /* The user's real setup: master + stack (general layout = 1). */
  config->strategy = TILEFLIP_LAYOUT_MASTER_STACK;
  config->orientation = TILEFLIP_ORIENTATION_HORIZONTAL;
  tileflip_tiler_set_config (tiler, config);

  pump (500);

  /* Two windows only: whichever is discovered first becomes the master.
   * The CSD probe must end up master — exactly the real-session case
   * (a focused Brave window leading the workspace). */
  g_spawn_command_line_async ("./build/tools/tileflip-test-window 'Plain'", NULL);
  pump (900);
  g_spawn_command_line_async (
      "./build/tools/tileflip-test-window 'CSD' --csd", NULL);
  pump (2500);

  csd = wait_discovered (list, "CSD");
  plain_a = wait_discovered (list, "Plain");
  g_assert (csd && plain_a);

  orig_csd = geometry_of (list, csd);
  orig_a = geometry_of (list, plain_a);

  printf ("--- CSD master dragged, then restore (2nd cycle, from memory) ---\n");

  /* First cycle: tile then restore, so the workspace keeps a remembered
   * layout — the second activation goes through the remembered path,
   * exactly like the user's third toggle of the evening. */
  if (!tileflip_tiler_tile (tiler, &error))
    { fail ("FAIL: tile #1: %s", error->message); return EXIT_FAILURE; }
  pump (2000);
  tileflip_tiler_restore (tiler, NULL);
  pump (1500);

  if (!tileflip_tiler_tile (tiler, &error))
    { fail ("FAIL: tile #2: %s", error->message); return EXIT_FAILURE; }
  pump (3000);

  /* The dragged window is the LEFTMOST — like the real-session script.
   * It MUST be the CSD: this driver reproduces that exact case. */
  {
    TileflipRect rc = geometry_of (list, csd);
    TileflipRect rp = geometry_of (list, plain_a);

    if (rc.x > rp.x)
      {
        fail ("FAIL: setup — the CSD probe is not the master "
              "(CSD x=%d, plain x=%d)", rc.x, rp.x);
        return EXIT_FAILURE;
      }
  }

  /* The user drags the CSD window's right edge: raw width, small steps. */
  {
    WnckWindow *w = tileflip_window_list_find_wnck (list, csd);
    gint x, y, width, height;

    wnck_window_get_geometry (w, &x, &y, &width, &height);
    for (gint i = 0; i < 12; i++)
      {
        width += 12;
        wnck_window_set_geometry (w, WNCK_WINDOW_GRAVITY_STATIC,
                                  WNCK_WINDOW_CHANGE_WIDTH,
                                  x, y, width, height);
        pump (110);
      }
  }

  pump (1500); /* settle + reconcile: the neighbour follows */

  if (!tileflip_tiler_restore (tiler, &error))
    { fail ("FAIL: restore: %s", error->message); return EXIT_FAILURE; }
  pump (2500);

  {
    TileflipRect rc = geometry_of (list, csd);
    TileflipRect ra = geometry_of (list, plain_a);

    printf ("  CSD: (%d,%d) %dx%d -> (%d,%d) %dx%d\n",
            orig_csd.x, orig_csd.y, orig_csd.width, orig_csd.height,
            rc.x, rc.y, rc.width, rc.height);

    if (rc.x == orig_csd.x && rc.y == orig_csd.y
        && rc.width == orig_csd.width && rc.height == orig_csd.height)
      pass ("the CSD window returned to its EXACT original geometry");
    else
      fail ("FAIL: the CSD window did not restore exactly "
            "(%d,%d %dx%d, wanted %d,%d %dx%d)",
            rc.x, rc.y, rc.width, rc.height,
            orig_csd.x, orig_csd.y, orig_csd.width, orig_csd.height);

    if (ra.x == orig_a.x && ra.y == orig_a.y
        && ra.width == orig_a.width && ra.height == orig_a.height)
      pass ("the plain window returned exactly");
    else
      fail ("FAIL: the plain window did not restore exactly");
  }

  {
    WnckWindow *wc = tileflip_window_list_find_wnck (list, csd);
    WnckWindow *wa = tileflip_window_list_find_wnck (list, plain_a);

    if (wc) wnck_window_close (wc, 0);
    if (wa) wnck_window_close (wa, 0);
  }
  pump (500);

  tileflip_config_free (config);
  tileflip_tiler_free (tiler);
  tileflip_window_list_free (list);

  printf ("%s: %d failure(s)\n",
          failures == 0 ? "RESULT: ALL PASS" : "RESULT: FAILURES", failures);
  return failures == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
