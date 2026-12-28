/*
 * tileflip-window-list.h
 *
 * Event-driven window discovery for the current X screen.
 *
 * This layer wraps libwnck (the EWMH introspection library used by the
 * XFCE panel itself until 4.18) and keeps an internal list of "tileable"
 * windows: ordinary application windows, excluding the desktop, docks,
 * panels, dialogs, toolbars, menus, splash screens and windows that ask to
 * be excluded from task lists.
 *
 * The list is purely passive: nothing here moves, resizes, minimizes or
 * otherwise modifies windows. It only observes. Refreshes are driven by
 * X/EWMH events relayed by libwnck through the GLib main loop; there is no
 * polling.
 *
 * Copyright (c) 2026 The TileFlip authors
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef TILEFLIP_WINDOW_LIST_H
#define TILEFLIP_WINDOW_LIST_H

#include <glib.h>

#include "tileflip-window.h"

G_BEGIN_DECLS

typedef struct _TileflipWindowList TileflipWindowList;

/**
 * TileflipWindowListEventFunc:
 * @list: the #TileflipWindowList that changed.
 * @user_data: data set when the callback was registered.
 *
 * Called from the GLib main loop whenever the window list was created,
 * destroyed, or had one of its records added, removed or refreshed.
 */
typedef void (*TileflipWindowListEventFunc) (TileflipWindowList *list,
                                             gpointer            user_data);

TileflipWindowList   *tileflip_window_list_new         (void);
void                  tileflip_window_list_free        (TileflipWindowList  *list);

guint                 tileflip_window_list_n_windows   (const TileflipWindowList *list);
const TileflipWindow *tileflip_window_list_get         (const TileflipWindowList *list,
                                                        guint                     index);

/* Number of X windows seen on screen, including unsuitable ones. */
guint                 tileflip_window_list_n_seen      (const TileflipWindowList *list);

void                  tileflip_window_list_set_callback (TileflipWindowList         *list,
                                                         TileflipWindowListEventFunc func,
                                                         gpointer                    user_data);

/*
 * Returns: (transfer full): a diagnostic dump of every tracked window, one
 * #TileflipWindow per line, with a header summarizing the filtering. Free
 * with g_free().
 */
gchar *tileflip_window_list_dump (const TileflipWindowList *list)
        G_GNUC_WARN_UNUSED_RESULT;

G_END_DECLS

#endif /* TILEFLIP_WINDOW_LIST_H */
