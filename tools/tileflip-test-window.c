/*
 * tileflip-test-window.c
 *
 * A minimal resizable GTK window, used as a probe for tiling verification
 * on an isolated display (Xvfb + a dedicated Xfwm4). Development only, not
 * installed. Usage: tileflip-test-window TITLE
 *
 * Copyright (c) 2026 The TileFlip authors
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <gtk/gtk.h>
#include <string.h>

gint
main (gint argc, gchar *argv[])
{
  GtkWidget *window;
  GtkWidget *label;
  const gchar *title = (argc > 1) ? argv[1] : "TileFlip probe";

  gtk_init (&argc, &argv);

  window = gtk_window_new (GTK_WINDOW_TOPLEVEL);
  gtk_window_set_title (GTK_WINDOW (window), title);
  gtk_window_set_default_size (GTK_WINDOW (window), 600, 400);

  label = gtk_label_new (title);
  gtk_container_add (GTK_CONTAINER (window), label);

  gtk_widget_show_all (window);

  g_signal_connect (window, "destroy", G_CALLBACK (gtk_main_quit), NULL);

  gtk_main ();

  return 0;
}
