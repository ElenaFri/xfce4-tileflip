/*
 * tileflip-multi-demo.c
 *
 * Verification driver for the per-workspace tiling state: two workspaces
 * tiled independently, each keeping its own layout and its own originals,
 * and restore() affecting only the workspace it is called on.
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

static void
switch_ws (gint n)
{
  gchar *cmd = g_strdup_printf ("wmctrl -s %d", n);

  g_spawn_command_line_async (cmd, NULL);
  g_free (cmd);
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

gint
main (gint argc, gchar *argv[])
{
  TileflipWindowList *list;
  TileflipTiler      *tiler;
    TileflipRect        a_orig, b_orig, c_orig;
  gulong              a, b, c;
  GError             *error = NULL;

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

  /* 2 fenêtres sur ws0, 2 sur ws1. */
  switch_ws (0);
  pump (500);
  spawn_probe ("ws0-a");
  spawn_probe ("ws0-b");
  pump (3000);
  a = wait_discovered (list, "ws0-a");
  b = wait_discovered (list, "ws0-b");
  a_orig = geometry_of (list, a);
  b_orig = geometry_of (list, b);

  switch_ws (1);
  pump (500);
  spawn_probe ("ws1-c");
  spawn_probe ("ws1-d");
  pump (3000);
  c = wait_discovered (list, "ws1-c");
  c_orig = geometry_of (list, c);

  if (a == 0 || b == 0 || c == 0)
    {
      fprintf (stderr, "probe windows not found\n");
      return EXIT_FAILURE;
    }

  printf ("--- per-workspace scenario ---\n");

  /* 1. Tile sur ws0 (2 fenêtres → côte à côte). */
  switch_ws (0);
  pump (500);

  if (!tileflip_tiler_tile (tiler, &error))
    {
      fail ("FAIL: tile on ws0: %s", error->message);
      return EXIT_FAILURE;
    }
  pump (2000);

  if (tileflip_tiler_workspace_tiled (tiler, 0))
    printf ("PASS: ws0 tiled (API workspace_tiled(0) = TRUE)\n");
  else
    fail ("FAIL: workspace_tiled(0) should be TRUE");

  if (!tileflip_tiler_workspace_tiled (tiler, 1))
    printf ("PASS: ws1 not tiled yet (API workspace_tiled(1) = FALSE)\n");
  else
    fail ("FAIL: workspace_tiled(1) should be FALSE");

  {
    TileflipRect ra = geometry_of (list, a);

    if (ra.width != a_orig.width)
      printf ("PASS: ws0 windows actually moved (tiled)\n");
    else
      fail ("FAIL: ws0 windows did not move");
  }

  /* 2. Passe sur ws1 et tile-le : ws0 doit rester tuilé. */
  switch_ws (1);
  pump (500);

  {
    WnckScreen *s = tileflip_window_list_get_screen (list);
    WnckWorkspace *aw = wnck_screen_get_active_workspace (s);

    printf ("[debug] active workspace = %d (want 1)\n",
            aw ? wnck_workspace_get_number (aw) : -1);
  }

  if (!tileflip_tiler_tile (tiler, &error))
    {
      fail ("FAIL: tile on ws1: %s", error->message);
      return EXIT_FAILURE;
    }
  pump (2000);

  if (tileflip_tiler_workspace_tiled (tiler, 1))
    printf ("PASS: ws1 tiled independently (workspace_tiled(1) = TRUE)\n");
  else
    fail ("FAIL: workspace_tiled(1) should be TRUE after tiling ws1");

  /* The icon must show ON for BOTH tiled workspaces. */
  if (tileflip_tiler_workspace_tiled (tiler, 0)
      && tileflip_tiler_workspace_tiled (tiler, 1))
    printf ("PASS: both workspaces independently tiled\n");
  else
    fail ("FAIL: not both workspaces tiled");

  /* ws0 a-t-il gardé sa disposition tuilée ? */
  {
    TileflipRect ra = geometry_of (list, a);

    if (ra.width != a_orig.width)
      printf ("PASS: ws0 kept its tiling while ws1 got tiled\n");
    else
      fail ("FAIL: ws0 lost its tiling when ws1 was tiled");
  }

  /* ws1 a-t-il bougé ? */
  {
    TileflipRect rc = geometry_of (list, c);

    if (rc.width != c_orig.width)
      printf ("PASS: ws1 windows actually moved (tiled)\n");
    else
      fail ("FAIL: ws1 windows did not move");
  }

  /* 3. Restore sur ws1 : ws0 ne doit PAS être restauré. */
  if (!tileflip_tiler_restore (tiler, &error))
    fail ("FAIL: restore ws1: %s", error->message);
  else
    {
      pump (2000);

      TileflipRect rc = geometry_of (list, c);

      if (rc.width == c_orig.width)
        printf ("PASS: ws1 restored to its originals\n");
      else
        fail ("FAIL: ws1 not restored");

      {
        TileflipRect ra = geometry_of (list, a);

        if (ra.width != a_orig.width)
          printf ("PASS: ws0 still tiled after ws1 was restored\n");
        else
          fail ("FAIL: ws0 got restored when it should not");
      }
    }

  /* 3b. Retour sur ws0 : l'icône doit montrer ON (ws0 encore tuilé). */
  switch_ws (0);
  pump (500);

  if (tileflip_tiler_workspace_tiled (tiler, 0))
    printf ("PASS: back on ws0, the icon would show ON (still tiled)\n");
  else
    fail ("FAIL: ws0 lost its tiled state while restoring ws1");

  if (!tileflip_tiler_workspace_tiled (tiler, 1))
    printf ("PASS: ws1 shows OFF from ws0's perspective (not tiled)\n");
  else
    fail ("FAIL: ws1 incorrectly still marked tiled");

  /* 4. Restore ws0 : les originaux de ws0 reviennent. */
  if (!tileflip_tiler_restore (tiler, &error))
    fail ("FAIL: restore ws0: %s", error->message);
  else
    {
      pump (2000);

      TileflipRect ra = geometry_of (list, a);
      TileflipRect rb = geometry_of (list, b);

      if (ra.x == a_orig.x && ra.width == a_orig.width
          && rb.x == b_orig.x && rb.width == b_orig.width)
        printf ("PASS: ws0 restored to its exact originals\n");
      else
        fail ("FAIL: ws0 originals lost");
    }

  tileflip_tiler_free (tiler);
  tileflip_window_list_free (list);

  printf ("%s: %d failure(s)\n",
          failures == 0 ? "RESULT: ALL PASS" : "RESULT: FAILURES",
          failures);

  return failures == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
