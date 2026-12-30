/*
 * tileflip-layout-shot.c
 *
 * Screenshot generator for the README: spawns N probe windows on the bench,
 * tiles them with the given arrangement and direction, waits for the
 * layout to settle, and captures the screen with ImageMagick's import.
 *
 *   tileflip-layout-shot N {split|master|grid} {horizontal|vertical} OUT.png
 *
 * Development tool only. Run inside an X session (the Xvfb bench).
 *
 * Copyright (c) 2026 The TileFlip authors
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define WNCK_I_KNOW_THIS_IS_UNSTABLE
#include <libwnck/libwnck.h>

#include <glib.h>

#include "tileflip-config.h"
#include "tileflip-tiler.h"
#include "tileflip-window-list-private.h"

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
          const TileflipWindow *r = tileflip_window_list_get (list, i);

          if (g_strcmp0 (r->title, title) == 0)
            return r->xid;
        }
      pump (200);
    }
  return 0;
}

int
main (gint argc, gchar *argv[])
{
  TileflipWindowList *list;
  TileflipTiler      *tiler;
  TileflipConfig     *config;
  GError             *error = NULL;
  guint               n, i;
  TileflipLayoutStrategy strategy;
  TileflipOrientation    orientation;

  if (argc != 5)
    {
      fprintf (stderr,
               "usage: %s N {split|master|grid} {horizontal|vertical} OUT.png\n",
               argv[0]);
      return 2;
    }

  n = (guint) atoi (argv[1]);
  if (n < 2 || n > 8)
    {
      fprintf (stderr, "N must be 2..8\n");
      return 2;
    }

  if (strcmp (argv[2], "split") == 0)
    strategy = TILEFLIP_LAYOUT_SPLIT;
  else if (strcmp (argv[2], "master") == 0)
    strategy = TILEFLIP_LAYOUT_MASTER_STACK;
  else if (strcmp (argv[2], "grid") == 0)
    strategy = TILEFLIP_LAYOUT_GRID;
  else
    {
      fprintf (stderr, "unknown layout %s\n", argv[2]);
      return 2;
    }

  if (strcmp (argv[3], "horizontal") == 0)
    orientation = TILEFLIP_ORIENTATION_HORIZONTAL;
  else if (strcmp (argv[3], "vertical") == 0)
    orientation = TILEFLIP_ORIENTATION_VERTICAL;
  else
    {
      fprintf (stderr, "unknown orientation %s\n", argv[3]);
      return 2;
    }

  list = tileflip_window_list_new ();
  tiler = tileflip_tiler_new (list);
  config = tileflip_config_new ();
  config->strategy = strategy;
  config->orientation = orientation;
  tileflip_tiler_set_config (tiler, config);

  pump (500);

  /* Probe windows, numbered: the layout is readable in the screenshot. */
  for (i = 1; i <= n; i++)
    {
      gchar *cmd = g_strdup_printf (
          "./build/tools/tileflip-test-window 'Window %u'", i);

      g_spawn_command_line_async (cmd, NULL);
      g_free (cmd);
      pump (800);
    }
  pump (2000);

  for (i = 1; i <= n; i++)
    {
      gchar *title = g_strdup_printf ("Window %u", i);

      if (wait_discovered (list, title) == 0)
        {
          fprintf (stderr, "window %u not discovered\n", i);
          return EXIT_FAILURE;
        }
      g_free (title);
    }

  if (!tileflip_tiler_tile (tiler, &error))
    {
      fprintf (stderr, "tiling failed: %s\n", error->message);
      return EXIT_FAILURE;
    }

  pump (3000); /* settle: applies, unmaximize confirmations, shadows */

  {
    gchar *cmd = g_strdup_printf ("import -window root %s", argv[4]);

    if (!g_spawn_command_line_sync (cmd, NULL, NULL, NULL, &error))
      {
        fprintf (stderr, "screenshot failed: %s\n", error->message);
        return EXIT_FAILURE;
      }
    g_free (cmd);
  }

  printf ("captured %s\n", argv[4]);

  /* Tear the engine down FIRST: while it watches, closing the probes makes
   * it reconcile windows the window manager is already destroying, and the
   * stray X requests crash the process (BadWindow). */
  tileflip_config_free (config);
  tileflip_tiler_free (tiler);

  for (i = 0; i < tileflip_window_list_n_windows (list); i++)
    {
      WnckWindow *w = tileflip_window_list_find_wnck (
          list, tileflip_window_list_get (list, i)->xid);

      if (w != NULL)
        wnck_window_close (w, 0);
    }
  pump (500);

  tileflip_window_list_free (list);

  return EXIT_SUCCESS;
}
