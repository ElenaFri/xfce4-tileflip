/*
 * tileflip-window-list.c
 *
 * Implementation of the event-driven window discovery. See
 * tileflip-window-list.h.
 *
 * Copyright (c) 2026 The TileFlip authors
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#define WNCK_I_KNOW_THIS_IS_UNSTABLE
#include <gdk/gdk.h>
#include <libwnck/libwnck.h>

#include "tileflip-window-list.h"

struct _TileflipWindowList
{
  WnckHandle                    *handle;
  WnckScreen                     *screen;
  GPtrArray                      *windows;   /* TileflipWindow * */
  GHashTable                     *wnck_by_xid; /* gulong -> WnckWindow * */
  guint                           n_seen;    /* all X windows, incl. excluded */
  TileflipWindowListEventFunc     callback;
  gpointer                        callback_data;
};

/* Forward declarations. */
static void     on_window_opened (WnckScreen         *screen,
                                  WnckWindow         *wnck_window,
                                  TileflipWindowList *list);
static void     on_window_closed (WnckScreen         *screen,
                                  WnckWindow         *wnck_window,
                                  TileflipWindowList *list);
static void     on_window_changed (WnckWindow         *wnck_window,
                                   TileflipWindowList *list);
static void     on_window_state_changed (WnckWindow      *wnck_window,
                                        WnckWindowState  changed_mask,
                                        WnckWindowState  new_state,
                                        TileflipWindowList *list);
static gboolean tileflip_window_is_tileable (WnckWindow *wnck_window);

static TileflipWindowType
tileflip_window_type_from_wnck (WnckWindowType type)
{
  switch (type)
    {
    case WNCK_WINDOW_DESKTOP:  return TILEFLIP_WINDOW_DESKTOP;
    case WNCK_WINDOW_DOCK:     return TILEFLIP_WINDOW_DOCK;
    case WNCK_WINDOW_TOOLBAR:  return TILEFLIP_WINDOW_TOOLBAR;
    case WNCK_WINDOW_MENU:     return TILEFLIP_WINDOW_MENU;
    case WNCK_WINDOW_UTILITY: return TILEFLIP_WINDOW_UTILITY;
    case WNCK_WINDOW_SPLASHSCREEN: return TILEFLIP_WINDOW_SPLASH;
    case WNCK_WINDOW_DIALOG:  return TILEFLIP_WINDOW_DIALOG;
    case WNCK_WINDOW_NORMAL:   return TILEFLIP_WINDOW_NORMAL;
    default:                   return TILEFLIP_WINDOW_UNKNOWN;
    }
}

/*
 * A window is a tiling candidate when it is an ordinary application window
 * that did not ask to be kept out of task lists (notification bubbles,
 * combo popups and friends set _NET_WM_STATE_SKIP_TASKLIST).
 */
static gboolean
tileflip_window_is_tileable (WnckWindow *wnck_window)
{
  WnckWindowState state = wnck_window_get_state (wnck_window);

  return wnck_window_get_window_type (wnck_window) == WNCK_WINDOW_NORMAL
         && (state & WNCK_WINDOW_STATE_SKIP_TASKLIST) == 0;
}

/* Snapshot the observable state of a wnck window into a fresh record. */
static TileflipWindow *
record_new_from_wnck (WnckWindow *wnck_window)
{
  TileflipWindow *record;
  WnckWorkspace  *workspace;

  record = tileflip_window_new ();

  record->xid = wnck_window_get_xid (wnck_window);
  record->title = g_strdup (wnck_window_get_name (wnck_window));
  record->wm_class = g_strdup (wnck_window_get_class_group_name (wnck_window));
  wnck_window_get_geometry (wnck_window,
                             &record->x, &record->y,
                             &record->width, &record->height);
  record->minimized = wnck_window_is_minimized (wnck_window);
  record->maximized = wnck_window_is_maximized (wnck_window);
  record->fullscreen = wnck_window_is_fullscreen (wnck_window);

  workspace = wnck_window_get_workspace (wnck_window);
  record->workspace = (workspace != NULL)
                        ? wnck_workspace_get_number (workspace)
                        : -1; /* sticky: visible on all workspaces */

  record->type = tileflip_window_type_from_wnck (wnck_window_get_window_type (wnck_window));
  record->skip_tasklist = (wnck_window_get_state (wnck_window)
                             & WNCK_WINDOW_STATE_SKIP_TASKLIST) != 0;

  /* A window transient-for another (WM_TRANSIENT_FOR) is a satellite of its
   * parent — a dialog, a tool window — even when its _NET_WM_WINDOW_TYPE is
   * NORMAL. Record the fact so the eligibility filter can leave it out when
   * the user excludes dialogs. */
  record->transient = wnck_window_get_transient (wnck_window) != NULL;

  return record;
}

/* Index of the record with @xid in @list, or -1 when absent. */
static gint
find_record_index (TileflipWindowList *list,
                   gulong              xid)
{
  guint i;

  for (i = 0; i < list->windows->len; i++)
    {
      TileflipWindow *record = g_ptr_array_index (list->windows, i);

      if (record->xid == xid)
        return (gint) i;
    }

  return -1;
}

/* Replace (or append) the record for @wnck_window. Idempotent. */
static void
upsert_record (TileflipWindowList *list,
               WnckWindow         *wnck_window)
{
  TileflipWindow *record = record_new_from_wnck (wnck_window);
  gint            index = find_record_index (list, record->xid);

  if (index >= 0)
    {
      tileflip_window_free (g_ptr_array_index (list->windows, index));
      g_ptr_array_index (list->windows, index) = record;
    }
  else
    g_ptr_array_add (list->windows, record);

  g_hash_table_insert (list->wnck_by_xid,
                       GSIZE_TO_POINTER (record->xid), wnck_window);
}

/* Stop observing a window and drop its record, if any. */
static void
remove_window (TileflipWindowList *list,
               WnckWindow         *wnck_window)
{
  gulong xid = wnck_window_get_xid (wnck_window);
  gint   index = find_record_index (list, xid);

  /* Drop every handler we registered on this window (both the plain and
   * the state-changed one), whatever their exact GCallback shim. */
  g_signal_handlers_disconnect_matched (wnck_window,
                                         G_SIGNAL_MATCH_DATA, 0, 0,
                                         NULL, NULL, list);

  if (index >= 0)
    g_ptr_array_remove_index (list->windows, index);

  g_hash_table_remove (list->wnck_by_xid, GSIZE_TO_POINTER (xid));
}

/*
 * A tracked window changed somehow (name, geometry, state, workspace,
 * type). Refresh its record; drop it if it stopped being a tiling
 * candidate (e.g. its _NET_WM_WINDOW_TYPE changed).
 */
static void
on_window_changed (WnckWindow         *wnck_window,
                   TileflipWindowList *list)
{
  if (tileflip_window_is_tileable (wnck_window))
    upsert_record (list, wnck_window);
  else
    remove_window (list, wnck_window);

  if (list->callback != NULL)
    list->callback (list, list->callback_data);
}

/*
 * "state-changed" carries two extra arguments (changed_mask, new_state)
 * before user_data; it needs its own shim to keep the right signature.
 */
static void
on_window_state_changed (WnckWindow         *wnck_window,
                          WnckWindowState     changed_mask,
                          WnckWindowState     new_state,
                          TileflipWindowList *list)
{
  (void) changed_mask;
  (void) new_state;

  on_window_changed (wnck_window, list);
}

/* Starts watching every relevant change of a window; the record is
 * refreshed on each event. */
static void
watch_window (TileflipWindowList *list,
              WnckWindow        *wnck_window)
{
  g_signal_connect (wnck_window, "name-changed",
                    G_CALLBACK (on_window_changed), list);
  g_signal_connect (wnck_window, "geometry-changed",
                    G_CALLBACK (on_window_changed), list);
  g_signal_connect (wnck_window, "state-changed",
                    G_CALLBACK (on_window_state_changed), list);
  g_signal_connect (wnck_window, "workspace-changed",
                    G_CALLBACK (on_window_changed), list);
  g_signal_connect (wnck_window, "type-changed",
                    G_CALLBACK (on_window_changed), list);
}

static void
on_window_opened (WnckScreen         *screen,
                  WnckWindow         *wnck_window,
                  TileflipWindowList *list)
{
  (void) screen;

  list->n_seen++;

  if (!tileflip_window_is_tileable (wnck_window))
    return;

  upsert_record (list, wnck_window);

  /* Watch every relevant change; the record is refreshed on each event. */
  watch_window (list, wnck_window);

  if (list->callback != NULL)
    list->callback (list, list->callback_data);
}

static void
on_window_closed (WnckScreen         *screen,
                  WnckWindow         *wnck_window,
                  TileflipWindowList *list)
{
  (void) screen;

  remove_window (list, wnck_window);

  if (list->n_seen > 0)
    list->n_seen--;

  if (list->callback != NULL)
    list->callback (list, list->callback_data);
}

/**
 * tileflip_window_list_new:
 *
 * Connects to the default screen, takes a synchronous snapshot of the
 * existing windows and subscribes to further changes. Must be called with
 * a running X session, and the GLib main loop must run for events to be
 * received.
 *
 * Returns: (transfer full): a new #TileflipWindowList, free with
 * tileflip_window_list_free().
 */
TileflipWindowList *
tileflip_window_list_new (void)
{
  TileflipWindowList *list = g_new0 (TileflipWindowList, 1);
  GList              *wnck_windows, *lp;

  /* libwnck (43.x) obtains its X connection through GDK, and checks for a
   * display as soon as the handle is created. Make sure a display is open
   * before that, even when the host application is not a GTK one (e.g.
   * the diagnostic tool). */
  if (gdk_display_get_default () == NULL)
    gdk_display_open (NULL);

  list->handle = wnck_handle_new (WNCK_CLIENT_TYPE_PAGER);

  list->screen = wnck_handle_get_default_screen (list->handle);
  list->windows = g_ptr_array_new_with_free_func ((GDestroyNotify) tileflip_window_free);
  list->wnck_by_xid = g_hash_table_new (NULL, NULL);

  /* Synchronous initial population from _NET_CLIENT_LIST. Windows that
   * already exist get the same event-driven refresh as later ones. */
  wnck_screen_force_update (list->screen);
  wnck_windows = wnck_screen_get_windows (list->screen);
  for (lp = wnck_windows; lp != NULL; lp = lp->next)
    {
      WnckWindow *wnck_window = WNCK_WINDOW (lp->data);

      list->n_seen++;
      if (tileflip_window_is_tileable (wnck_window))
        {
          upsert_record (list, wnck_window);
          watch_window (list, wnck_window);
        }
    }

  /* Event-driven updates from now on: no polling. */
  g_signal_connect (list->screen, "window-opened",
                    G_CALLBACK (on_window_opened), list);
  g_signal_connect (list->screen, "window-closed",
                    G_CALLBACK (on_window_closed), list);

  return list;
}

/**
 * tileflip_window_list_free:
 * @list: (nullable) (transfer full): a #TileflipWindowList, or %NULL.
 */
void
tileflip_window_list_free (TileflipWindowList *list)
{
  GHashTableIter iter;
  gpointer       wnck_window;

  if (list == NULL)
    return;

  g_signal_handlers_disconnect_by_func (list->screen, on_window_opened, list);
  g_signal_handlers_disconnect_by_func (list->screen, on_window_closed, list);

  g_hash_table_iter_init (&iter, list->wnck_by_xid);
  while (g_hash_table_iter_next (&iter, NULL, &wnck_window))
    g_signal_handlers_disconnect_matched (wnck_window,
                                          G_SIGNAL_MATCH_DATA, 0, 0,
                                          NULL, NULL, list);

  g_ptr_array_unref (list->windows);
  g_hash_table_destroy (list->wnck_by_xid);
  g_free (list);
}

guint
tileflip_window_list_n_windows (const TileflipWindowList *list)
{
  g_return_val_if_fail (list != NULL, 0);

  return list->windows->len;
}

/**
 * tileflip_window_list_get:
 * @list: a #TileflipWindowList.
 * @index: index of the window to retrieve.
 *
 * Returns: (transfer none) (nullable): the record at @index, or %NULL when
 * out of bounds. The record belongs to @list; use tileflip_window_copy()
 * to keep it.
 */
const TileflipWindow *
tileflip_window_list_get (const TileflipWindowList *list,
                          guint                     index)
{
  g_return_val_if_fail (list != NULL, NULL);

  if (index >= list->windows->len)
    return NULL;

  return g_ptr_array_index (list->windows, index);
}

guint
tileflip_window_list_n_seen (const TileflipWindowList *list)
{
  g_return_val_if_fail (list != NULL, 0);

  return list->n_seen;
}

/* Private bridge for the tiling engine (see tileflip-window-list-private.h). */
WnckScreen *
tileflip_window_list_get_screen (const TileflipWindowList *list)
{
  g_return_val_if_fail (list != NULL, NULL);

  return list->screen;
}

WnckWindow *
tileflip_window_list_find_wnck (const TileflipWindowList *list,
                                 gulong                    xid)
{
  g_return_val_if_fail (list != NULL, NULL);

  return g_hash_table_lookup (list->wnck_by_xid, GSIZE_TO_POINTER (xid));
}

void
tileflip_window_list_set_callback (TileflipWindowList         *list,
                                   TileflipWindowListEventFunc func,
                                   gpointer                    user_data)
{
  g_return_if_fail (list != NULL);

  list->callback = func;
  list->callback_data = user_data;
}

/**
 * tileflip_window_list_dump:
 * @list: a #TileflipWindowList.
 *
 * Returns: (transfer full): a multi-line diagnostic dump, terminated with
 * a header describing how many windows are tracked out of how many exist.
 * Free with g_free().
 */
gchar *
tileflip_window_list_dump (const TileflipWindowList *list)
{
  GString *dump;
  guint    i;

  g_return_val_if_fail (list != NULL, NULL);

  dump = g_string_new ("");

  for (i = 0; i < list->windows->len; i++)
    {
      gchar *line = tileflip_window_to_string (g_ptr_array_index (list->windows, i));

      g_string_append_printf (dump, "%3u  %s\n", i + 1, line);
      g_free (line);
    }

  g_string_append_printf (dump,
                          "%u of %u X windows tracked "
                          "(tiling candidates: type=normal; excluded: desktop, "
                          "docks, panels, dialogs, toolbars, menus, splash, "
                          "skip-tasklist)\n",
                          list->windows->len, list->n_seen);

  return g_string_free (dump, FALSE);
}
