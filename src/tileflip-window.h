/*
 * tileflip-window.h
 *
 * Plain data record describing a window observed on the current workspace
 * set. The record is pure data (GLib only): the discovery layer that fills
 * it in lives in tileflip-window-list.h, and nothing here touches the X
 * server, so records can be manipulated and unit-tested headlessly.
 *
 * Copyright (c) 2026 The TileFlip authors
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef TILEFLIP_WINDOW_H
#define TILEFLIP_WINDOW_H

#include <glib.h>

G_BEGIN_DECLS

/**
 * TileflipWindowType:
 *
 * The kind of window, following the EWMH _NET_WM_WINDOW_TYPE taxonomy.
 * Only %TILEFLIP_WINDOW_NORMAL windows are candidates for tiling.
 */
typedef enum
{
  TILEFLIP_WINDOW_UNKNOWN = 0,
  TILEFLIP_WINDOW_DESKTOP,      /* the root-feeling desktop window */
  TILEFLIP_WINDOW_DOCK,         /* panels, docks, xfce4-panel */
  TILEFLIP_WINDOW_TOOLBAR,
  TILEFLIP_WINDOW_MENU,
  TILEFLIP_WINDOW_UTILITY,
  TILEFLIP_WINDOW_SPLASH,
  TILEFLIP_WINDOW_DIALOG,
  TILEFLIP_WINDOW_NORMAL         /* ordinary application window */
} TileflipWindowType;

/**
 * TileflipWindow:
 *
 * Snapshot of the observable state of one window.
 *
 * @workspace is the workspace number (0-based), or -1 when the window is
 * visible on all workspaces ("sticky"). Coordinates and sizes are the
 * outer geometry, as managed by the window manager.
 */
typedef struct _TileflipWindow TileflipWindow;

struct _TileflipWindow
{
  gulong              xid;           /* X window ID */
  gchar             *title;         /* current name, may be %NULL */
  gchar             *wm_class;      /* res_class of WM_CLASS, may be %NULL */
  gint               x;
  gint               y;
  gint               width;
  gint               height;
  gboolean           minimized;
  gboolean           maximized;
  gboolean           fullscreen;   /* excluded from tiling while set */
  gint               workspace;     /* -1 = all workspaces (sticky) */
  TileflipWindowType type;
  gboolean           skip_tasklist; /* asked not to appear in taskbars */
  gboolean           transient;     /* transient-for another window (WM_TRANSIENT_FOR):
                                       a dialog-like window even when its type is
                                       NORMAL; excluded when dialogs are excluded */
};

TileflipWindow  *tileflip_window_new            (void);
TileflipWindow  *tileflip_window_copy           (const TileflipWindow *window);
void             tileflip_window_free           (TileflipWindow        *window);

const gchar     *tileflip_window_type_to_string (TileflipWindowType     type);

/*
 * Returns: (transfer full): a one-line diagnostic description of @window,
 * e.g. 0xdeadbeef "Title" type=normal pos=(10,20) size=800x600
 * minimized=no maximized=no workspace=0. Free with g_free().
 */
gchar           *tileflip_window_to_string      (const TileflipWindow  *window)
                  G_GNUC_WARN_UNUSED_RESULT;

G_END_DECLS

#endif /* TILEFLIP_WINDOW_H */
