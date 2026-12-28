/*
 * tileflip-windows-dump.c
 *
 * Diagnostic tool for the TileFlip window discovery layer. Not installed:
 * build it (meson compile -C build) and run it inside your X session:

    build/tools/tileflip-windows-dump [seconds] [--watch]

 * It prints every tracked window with its properties, then keeps running
 * for @seconds (or forever with --watch), re-dumping the list whenever an
 * event arrives: window opened, closed, moved, resized, renamed,
 * (un)minimized, (un)maximized or changed workspace.
 *
 * Copyright (c) 2026 The TileFlip authors
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <stdio.h>
#include <stdlib.h>

#include <glib.h>

#include "tileflip-window-list.h"

static void
print_dump (TileflipWindowList *list)
{
  gchar *dump = tileflip_window_list_dump (list);

  printf ("%s\n", dump);
  fflush (stdout);
  g_free (dump);
}

static void
on_list_changed (TileflipWindowList *list,
                 gpointer            user_data)
{
  GDateTime *now = g_date_time_new_now_local ();
  gchar     *stamp = g_date_time_format (now, "%H:%M:%S");

  (void) user_data;

  printf ("--- change at %s ---\n", stamp);
  g_free (stamp);
  g_date_time_unref (now);

  print_dump (list);
}

static gboolean
quit_main_loop (gpointer user_data)
{
  g_main_loop_quit ((GMainLoop *) user_data);

  return G_SOURCE_REMOVE;
}

gint
main (gint argc, gchar *argv[])
{
  TileflipWindowList *list;
  GMainLoop          *loop;
  guint               seconds = 10;
  gboolean            watch = FALSE;
  gint                i;

  for (i = 1; i < argc; i++)
    {
      if (g_strcmp0 (argv[i], "--watch") == 0)
        watch = TRUE;
      else if (g_strcmp0 (argv[i], "--help") == 0)
        {
          printf ("Usage: %s [seconds] [--watch]\n", argv[0]);
          return EXIT_SUCCESS;
        }
      else
        seconds = (guint) CLAMP (atoi (argv[i]), 1, 24 * 3600);
    }

  if (g_getenv ("DISPLAY") == NULL)
    {
      fprintf (stderr, "%s: no DISPLAY; this tool needs a running X session.\n",
               argv[0]);
      return EXIT_FAILURE;
    }

  /* libwnck relays EWMH events through the GLib main loop. */
  loop = g_main_loop_new (NULL, FALSE);

  list = tileflip_window_list_new ();
  tileflip_window_list_set_callback (list, on_list_changed, NULL);

  printf ("TileFlip window discovery — initial snapshot\n");
  print_dump (list);
  printf ("Watching events for %s…\n", watch ? "ever (--watch)" : "a few seconds");
  fflush (stdout);

  if (!watch)
    g_timeout_add_seconds (seconds, quit_main_loop, loop);

  g_main_loop_run (loop);

  printf ("Final state\n");
  print_dump (list);

  tileflip_window_list_free (list);
  g_main_loop_unref (loop);

  return EXIT_SUCCESS;
}
