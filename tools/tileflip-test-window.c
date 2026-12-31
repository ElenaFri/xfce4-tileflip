/*
 * tileflip-test-window.c
 *
 * A minimal resizable GTK window, used as a probe for tiling verification
 * on an isolated display (Xvfb + a dedicated Xfwm4). Development only, not
 * installed.
 *
 * Usage: tileflip-test-window TITLE [MAX_WIDTHxMAX_HEIGHT] [--csd]
 *            [--transient]
 *
 * The optional size argument sets an X11 maximum size hint — exactly what
 * makes some real applications refuse to fill their tiled slot — e.g.
 * tileflip-test-window probe 500x300.
 *
 * --csd gives the window a GTK header bar, which turns on client-side
 * decorations and makes GTK publish _GTK_FRAME_EXTENTS (the invisible
 * shadow border) — reproducing the gap modern GTK apps leave when tiled.
 *
 * --transient XID flags the window WM_TRANSIENT_FOR the given window,
 * while keeping its _NET_WM_WINDOW_TYPE NORMAL: the satellite window
 * some toolkits produce — a dialog-like window the tiling must exclude.
 * The property is set before the window maps, the way a real client would,
 * so the window manager and libwnck see it from the start. The parent must
 * be a managed window libwnck knows, or the transiency stays invisible to
 * wnck_window_get_transient().
 *
 * Copyright (c) 2026 The TileFlip authors
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <gtk/gtk.h>
#include <gdk/gdkx.h>
#include <X11/Xlib.h>
#include <string.h>
#include <stdlib.h>

gint
main (gint argc, gchar *argv[])
{
  GtkWidget *window;
  GtkWidget *label;
  const gchar *title = (argc > 1) ? argv[1] : "TileFlip probe";
  gboolean csd = FALSE;
  Window transient_for = None;
  gint i;

  gtk_init (&argc, &argv);

  window = gtk_window_new (GTK_WINDOW_TOPLEVEL);
  gtk_window_set_title (GTK_WINDOW (window), title);
  gtk_window_set_default_size (GTK_WINDOW (window), 600, 400);

  for (i = 2; i < argc; i++)
    {
      const gchar *arg = argv[i];

      if (g_strcmp0 (arg, "--csd") == 0)
        {
          GtkWidget *header = gtk_header_bar_new ();

          gtk_header_bar_set_title (GTK_HEADER_BAR (header), title);
          gtk_header_bar_set_show_close_button (GTK_HEADER_BAR (header), TRUE);
          gtk_window_set_titlebar (GTK_WINDOW (window), header);
          csd = TRUE;
          continue;
        }

      if (g_strcmp0 (arg, "--transient") == 0 && i + 1 < argc)
        {
          transient_for = (Window) strtoul (argv[i + 1], NULL, 0);
          i++;
          continue;
        }

      /* --min WxH sets a minimum size hint, like gedit's 677x326. */
      if (g_strcmp0 (arg, "--min") == 0 && i + 1 < argc)
        {
          GdkGeometry geometry;
          gchar *end = NULL;
          long min_width = strtol (argv[i + 1], &end, 10);

          if (min_width > 0 && end != NULL && *end == 'x')
            {
              long min_height = strtol (end + 1, NULL, 10);

              if (min_height > 0)
                {
                  geometry.min_width = (gint) min_width;
                  geometry.min_height = (gint) min_height;
                  gtk_window_set_geometry_hints (GTK_WINDOW (window), NULL,
                                                 &geometry, GDK_HINT_MIN_SIZE);
                }
            }
          i++;
          continue;
        }

      {
        GdkGeometry geometry;
        gchar *end = NULL;
        long max_width = strtol (arg, &end, 10);

        if (max_width > 0 && end != NULL && *end == 'x')
          {
            long max_height = strtol (end + 1, NULL, 10);

            if (max_height > 0)
              {
                geometry.max_width = (gint) max_width;
                geometry.max_height = (gint) max_height;
                gtk_window_set_geometry_hints (GTK_WINDOW (window), NULL,
                                               &geometry, GDK_HINT_MAX_SIZE);
              }
          }
      }
    }

  (void) csd;

  /* Realize without mapping: the X window exists, and the transient hint
   * can be set on it before it appears on screen. */
  if (transient_for != None)
    {
      Display *xdisplay = gdk_x11_get_default_xdisplay ();

      gtk_widget_realize (window);
      XSetTransientForHint (xdisplay,
                            gdk_x11_window_get_xid (gtk_widget_get_window (window)),
                            transient_for);
    }

  label = gtk_label_new (title);
  gtk_container_add (GTK_CONTAINER (window), label);

  gtk_widget_show_all (window);

  g_signal_connect (window, "destroy", G_CALLBACK (gtk_main_quit), NULL);

  gtk_main ();

  return 0;
}
