/*
 * tileflip-tiler.c
 *
 * Implementation of the tiling engine. See tileflip-tiler.h.
 *
 * Everything is done through EWMH/X11 so that Xfwm4 stays in charge:
 * geometry changes are requested with _NET_MOVERESIZE_WINDOW (via
 * wnck_window_set_geometry), maximize/unmaximize with the corresponding
 * _NET_WM_STATE messages, and the available area is the EWMH workarea
 * (_NET_WORKAREA) that Xfwm4 keeps up to date with the panel struts.
 *
 * Copyright (c) 2026 The TileFlip authors
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <X11/Xatom.h>
#include <X11/Xlib.h>
#include <X11/Xutil.h>

#include <gdk/gdkx.h>

#define WNCK_I_KNOW_THIS_IS_UNSTABLE
#include <libwnck/libwnck.h>

#include "tileflip-tiler.h"
#include "tileflip-window-list-private.h"

/* Window minimums assumed when the app does not set WM_NORMAL_HINTS. */
#define TILEFLIP_DEFAULT_MIN_WIDTH  400
#define TILEFLIP_DEFAULT_MIN_HEIGHT 300

typedef struct _SavedWindow SavedWindow;

/* Original geometry and state, captured before any modification. */
struct _SavedWindow
{
  gulong        xid;
  TileflipRect  rect;
  gboolean      was_maximized;
};

struct _TileflipTiler
{
  TileflipWindowList *list;    /* borrowed, owned elsewhere */
  GArray             *saved;   /* SavedWindow */
  gboolean            tiled;
  TileflipLayoutInfo  layout;
  TileflipRect        workarea;
};

G_DEFINE_QUARK (tileflip-tiler-error-quark, tileflip_tiler_error)

/*
 * Reads the EWMH _NET_WORKAREA entry for @desktop: the usable screen area
 * minus docks and panels, as maintained by the window manager.
 */
static gboolean
read_workarea (Display        *xdisplay,
               gint            desktop,
               TileflipRect   *area)
{
  Atom      net_workarea = XInternAtom (xdisplay, "_NET_WORKAREA", False);
  Atom      type = None;
  gint      format = 0;
  gulong    nitems = 0, bytes_after = 0;
  guchar   *data = NULL;
  gboolean  ok = FALSE;

  if (XGetWindowProperty (xdisplay, DefaultRootWindow (xdisplay),
                          net_workarea, 0, G_MAXLONG, False, XA_CARDINAL,
                          &type, &format, &nitems, &bytes_after, &data) != Success
      || data == NULL)
    {
      if (data != NULL)
        XFree (data);
      return FALSE;
    }

  /* CARDINAL/32 entries come padded into longs; each desktop uses 4. */
  if (type == XA_CARDINAL && format == 32 && nitems >= (gulong) (4 * (desktop + 1)))
    {
      const glong *cardinals = (const glong *) data;

      area->x = (gint) cardinals[4 * desktop];
      area->y = (gint) cardinals[4 * desktop + 1];
      area->width = (gint) cardinals[4 * desktop + 2];
      area->height = (gint) cardinals[4 * desktop + 3];
      ok = area->width > 0 && area->height > 0;
    }

  XFree (data);

  return ok;
}

/* Per-window minimum size from WM_NORMAL_HINTS, with sane defaults. */
static void
window_min_size (Display *xdisplay,
                 gulong   xid,
                 gint    *min_width,
                 gint    *min_height)
{
  XSizeHints hints;
  glong      supplied = 0;

  *min_width = TILEFLIP_DEFAULT_MIN_WIDTH;
  *min_height = TILEFLIP_DEFAULT_MIN_HEIGHT;

  if (XGetWMNormalHints (xdisplay, (Window) xid, &hints, &supplied) != 0
      && (hints.flags & PMinSize) != 0)
    {
      if (hints.min_width > 0)
        *min_width = hints.min_width;
      if (hints.min_height > 0)
        *min_height = hints.min_height;
    }
}

/*
 * Collects the tiling candidates: windows visible on the active workspace
 * (including sticky ones), excluding minimized windows. Minimized windows
 * are left completely untouched, in geometry and in state.
 */
static GArray *
collect_candidates (const TileflipWindowList *list,
                    gint                     active_workspace)
{
  GArray *candidates = g_array_new (FALSE, FALSE, sizeof (gulong));
  guint   i;

  for (i = 0; i < tileflip_window_list_n_windows (list); i++)
    {
      const TileflipWindow *record = tileflip_window_list_get (list, i);

      if (record->minimized)
        continue;

      if (record->workspace != active_workspace && record->workspace != -1)
        continue;

      g_array_append_val (candidates, record->xid);
    }

  return candidates;
}

/*
 * Bounded, event-driven wait until every window in @xids reports being
 * unmaximized. The EWMH unmaximize request is asynchronous; Xfwm4
 * confirms through the wnck events relayed by the GLib main loop. After
 * about 3 seconds we give up and proceed best-effort.
 */
static void
wait_unmaximized (TileflipWindowList *list,
                  GArray            *xids)
{
  GTimer *timer = g_timer_new ();

  while (g_timer_elapsed (timer, NULL) < 3.0)
    {
      gboolean still_maximized = FALSE;

      for (guint i = 0; i < xids->len; i++)
        {
          WnckWindow *wnck_window;

          wnck_window = tileflip_window_list_find_wnck (list,
                                                        g_array_index (xids, gulong, i));
          if (wnck_window != NULL && wnck_window_is_maximized (wnck_window))
            still_maximized = TRUE;
        }

      if (!still_maximized)
        break;

      if (!g_main_context_iteration (NULL, FALSE))
        g_usleep (20000);
    }

  g_timer_destroy (timer);
}

TileflipTiler *
tileflip_tiler_new (TileflipWindowList *list)
{
  TileflipTiler *tiler;

  g_return_val_if_fail (list != NULL, NULL);

  tiler = g_new0 (TileflipTiler, 1);
  tiler->list = list;
  tiler->saved = g_array_new (FALSE, FALSE, sizeof (SavedWindow));

  return tiler;
}

void
tileflip_tiler_free (TileflipTiler *tiler)
{
  if (tiler == NULL)
    return;

  g_array_unref (tiler->saved);
  g_free (tiler);
}

gboolean
tileflip_tiler_tile (TileflipTiler  *tiler,
                     GError        **error)
{
  GdkDisplay    *gdk_display;
  Display       *xdisplay;
  WnckScreen    *screen;
  WnckWorkspace *active_ws;
  gint           active_workspace;
  GArray        *candidates;
  TileflipRect  *rects;
  gint           min_width = 1, min_height = 1;
  guint          i;

  g_return_val_if_fail (tiler != NULL, FALSE);
  g_return_val_if_fail (error == NULL || *error == NULL, FALSE);

  /* Repeated activation must not re-save the tiled geometry as original. */
  if (tiler->tiled)
    return TRUE;

  gdk_display = gdk_display_get_default ();
  if (gdk_display == NULL || !GDK_IS_X11_DISPLAY (gdk_display))
    {
      g_set_error (error, TILEFLIP_TILER_ERROR,
                   TILEFLIP_TILER_ERROR_NO_DISPLAY,
                   "no X display available");
      return FALSE;
    }
  xdisplay = gdk_x11_get_default_xdisplay ();

  screen = tileflip_window_list_get_screen (tiler->list);
  active_ws = wnck_screen_get_active_workspace (screen);
  if (active_ws == NULL)
    {
      g_set_error (error, TILEFLIP_TILER_ERROR,
                   TILEFLIP_TILER_ERROR_NO_WORKAREA,
                   "no active workspace");
      return FALSE;
    }
  active_workspace = wnck_workspace_get_number (active_ws);

  /* Available area, panels excluded. */
  if (!read_workarea (xdisplay, active_workspace, &tiler->workarea))
    {
      g_set_error (error, TILEFLIP_TILER_ERROR,
                   TILEFLIP_TILER_ERROR_NO_WORKAREA,
                   "could not read the EWMH workarea (_NET_WORKAREA)");
      return FALSE;
    }

  candidates = collect_candidates (tiler->list, active_workspace);

  /* The layout must respect every window: use the largest minimum. */
  for (i = 0; i < candidates->len; i++)
    {
      gint w, h;

      window_min_size (xdisplay, g_array_index (candidates, gulong, i), &w, &h);
      min_width = MAX (min_width, w);
      min_height = MAX (min_height, h);
    }

  rects = g_new (TileflipRect, candidates->len);

  if (!tileflip_layout_compute (&tiler->workarea, candidates->len,
                                min_width, min_height,
                                rects, &tiler->layout))
    {
      g_set_error (error, TILEFLIP_TILER_ERROR,
                   TILEFLIP_TILER_ERROR_INFEASIBLE,
                   "no layout for %u windows respecting %dx%d minimums",
                   candidates->len, min_width, min_height);
      g_free (rects);
      g_array_unref (candidates);
      return FALSE;
    }

  /*
   * Unmaximize first, and wait for the window manager to confirm: EWMH
   * requests are asynchronous, and a geometry request landing on a window
   * that is still maximized corrupts the layout. Waiting also lets the
   * saved geometry be the true pre-maximize floating geometry.
   */
  {
    GArray *maximized = g_array_new (FALSE, FALSE, sizeof (gulong));

    for (i = 0; i < candidates->len; i++)
      {
        gulong      xid = g_array_index (candidates, gulong, i);
        WnckWindow *wnck_window = tileflip_window_list_find_wnck (tiler->list, xid);

        if (wnck_window != NULL && wnck_window_is_maximized (wnck_window))
          {
            wnck_window_unmaximize (wnck_window);
            g_array_append_val (maximized, xid);
          }
      }

    if (maximized->len > 0)
      wait_unmaximized (tiler->list, maximized);

    /* Save the originals, reading the live (now floating) state. */
    g_array_set_size (tiler->saved, 0);
    for (i = 0; i < candidates->len; i++)
      {
        SavedWindow  saved;
        WnckWindow  *wnck_window;
        guint        k;

        saved.xid = g_array_index (candidates, gulong, i);
        saved.was_maximized = FALSE;

        for (k = 0; k < maximized->len; k++)
          {
            if (g_array_index (maximized, gulong, k) == saved.xid)
              saved.was_maximized = TRUE;
          }

        saved.rect.x = 0;
        saved.rect.y = 0;
        saved.rect.width = 0;
        saved.rect.height = 0;

        wnck_window = tileflip_window_list_find_wnck (tiler->list, saved.xid);
        if (wnck_window != NULL)
          wnck_window_get_geometry (wnck_window,
                                    &saved.rect.x, &saved.rect.y,
                                    &saved.rect.width, &saved.rect.height);

        g_array_append_val (tiler->saved, saved);
      }

    g_array_unref (maximized);
  }

  /* Apply the tiled geometry. */
  for (i = 0; i < candidates->len; i++)
    {
      WnckWindow *wnck_window;

      wnck_window = tileflip_window_list_find_wnck (tiler->list,
                                                    g_array_index (candidates, gulong, i));
      if (wnck_window == NULL)
        continue;

      wnck_window_set_geometry (wnck_window,
                                WNCK_WINDOW_GRAVITY_STATIC,
                                WNCK_WINDOW_CHANGE_X | WNCK_WINDOW_CHANGE_Y
                                | WNCK_WINDOW_CHANGE_WIDTH | WNCK_WINDOW_CHANGE_HEIGHT,
                                rects[i].x, rects[i].y,
                                rects[i].width, rects[i].height);
    }

  XFlush (xdisplay);

  tiler->tiled = TRUE;

  g_free (rects);
  g_array_unref (candidates);

  return TRUE;
}

gboolean
tileflip_tiler_restore (TileflipTiler  *tiler,
                        GError        **error)
{
  Display *xdisplay;
  guint    i;

  g_return_val_if_fail (tiler != NULL, FALSE);
  g_return_val_if_fail (error == NULL || *error == NULL, FALSE);

  /* Restoring when not tiled is a no-op, not an error. */
  if (!tiler->tiled)
    return TRUE;

  xdisplay = gdk_x11_get_default_xdisplay ();

  for (i = 0; i < tiler->saved->len; i++)
    {
      const SavedWindow *saved = &g_array_index (tiler->saved, SavedWindow, i);
      WnckWindow         *wnck_window;

      /* Windows closed while tiled are gone; skip them. */
      wnck_window = tileflip_window_list_find_wnck (tiler->list, saved->xid);
      if (wnck_window == NULL)
        continue;

      wnck_window_set_geometry (wnck_window,
                                WNCK_WINDOW_GRAVITY_STATIC,
                                WNCK_WINDOW_CHANGE_X | WNCK_WINDOW_CHANGE_Y
                                | WNCK_WINDOW_CHANGE_WIDTH | WNCK_WINDOW_CHANGE_HEIGHT,
                                saved->rect.x, saved->rect.y,
                                saved->rect.width, saved->rect.height);

      if (saved->was_maximized)
        wnck_window_maximize (wnck_window);
    }

  XFlush (xdisplay);

  g_array_set_size (tiler->saved, 0);
  tiler->tiled = FALSE;

  return TRUE;
}

gboolean
tileflip_tiler_is_tiled (const TileflipTiler *tiler)
{
  g_return_val_if_fail (tiler != NULL, FALSE);

  return tiler->tiled;
}

guint
tileflip_tiler_n_saved (const TileflipTiler *tiler)
{
  g_return_val_if_fail (tiler != NULL, 0);

  return tiler->saved->len;
}

const TileflipLayoutInfo *
tileflip_tiler_get_layout (const TileflipTiler *tiler)
{
  g_return_val_if_fail (tiler != NULL, NULL);

  return &tiler->layout;
}

const TileflipRect *
tileflip_tiler_get_workarea (const TileflipTiler *tiler)
{
  g_return_val_if_fail (tiler != NULL, NULL);

  return &tiler->workarea;
}

gchar *
tileflip_tiler_dump (const TileflipTiler *tiler)
{
  GString *dump;
  gchar   *area;
  guint    i;

  g_return_val_if_fail (tiler != NULL, NULL);

  dump = g_string_new ("");
  area = tileflip_rect_to_string (&tiler->workarea);
  g_string_append_printf (dump, "workarea %s\n", area);
  g_free (area);

  if (!tiler->tiled)
    {
      g_string_append (dump, "mode: not tiled\n");
      return g_string_free (dump, FALSE);
    }

  g_string_append_printf (dump, "mode: tiled, %ux%u grid, %u saved\n",
                          tiler->layout.cols, tiler->layout.rows,
                          tiler->saved->len);

  for (i = 0; i < tiler->saved->len; i++)
    {
      const SavedWindow *saved = &g_array_index (tiler->saved, SavedWindow, i);
      gchar             *rect = tileflip_rect_to_string (&saved->rect);

      g_string_append_printf (dump, "  saved 0x%lx %s%s\n",
                              saved->xid, rect,
                              saved->was_maximized ? " (was maximized)" : "");
      g_free (rect);
    }

  return g_string_free (dump, FALSE);
}
