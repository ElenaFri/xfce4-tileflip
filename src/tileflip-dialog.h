/*
 * tileflip-dialog.h
 *
 * The GTK 3 preferences dialog. The xfconf persistence lives in
 * tileflip-prefs.h.
 *
 * Copyright (c) 2026 The TileFlip authors
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef TILEFLIP_DIALOG_H
#define TILEFLIP_DIALOG_H

#include <gtk/gtk.h>

#include "tileflip-config.h"

G_BEGIN_DECLS

/* The dialog itself: instant apply, the XFCE convention. */
GtkWidget *tileflip_dialog_new (gpointer         panel_plugin,
                                gpointer         channel,
                                TileflipConfig  *config,
                                gint             n_workspaces);

G_END_DECLS

#endif /* TILEFLIP_DIALOG_H */
