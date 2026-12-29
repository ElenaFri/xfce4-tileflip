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

#include "tileflip-reconcile.h"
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

typedef struct _PlacedWindow PlacedWindow;

/* Current tiled geometry in the live layout model: updated by the tiler
 * and reconciled after user-initiated changes. */
struct _PlacedWindow
{
  gulong        xid;
  TileflipRect  rect;
};

/* Interactive supervision: reconcile once the user's drag has settled
 * (no geometry event for TILEFLIP_SETTLE_US), checked every
 * TILEFLIP_MONITOR_TICK_MS. */
#define TILEFLIP_SETTLE_US        (300 * 1000)
#define TILEFLIP_MONITOR_TICK_MS  100

struct _TileflipTiler
{
  TileflipWindowList *list;    /* borrowed, owned elsewhere */
  GArray             *saved;   /* SavedWindow */
  gboolean            tiled;
  TileflipLayoutInfo  layout;
  TileflipRect        workarea;
  gint                min_width;   /* bottleneck minimums, cached at tile time */
  gint                min_height;
  GArray             *placed;   /* PlacedWindow: the live layout model */
  guint               monitor_id; /* settle-check timeout */
  gint64              last_event_us;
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

  /* The hint can only raise the floor: GTK and friends set tiny label
   * minimums (58x17 for our probes) that must not shrink the tiling
   * constraints, while a real requirement (a 80x24 terminal, say) must. */
  if (XGetWMNormalHints (xdisplay, (Window) xid, &hints, &supplied) != 0
      && (hints.flags & PMinSize) != 0)
    {
      if (hints.min_width > TILEFLIP_DEFAULT_MIN_WIDTH)
        *min_width = hints.min_width;
      if (hints.min_height > TILEFLIP_DEFAULT_MIN_HEIGHT)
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

/* ---------- interactive supervision ---------- */

static gboolean
model_rect_equal (const TileflipRect *a,
                  const TileflipRect *b)
{
  return a->x == b->x && a->y == b->y
         && a->width == b->width && a->height == b->height;
}

/* Every geometry change of a tracked window pokes us: remember when. */
static void
on_window_list_changed (TileflipWindowList *list,
                        gpointer            user_data)
{
  TileflipTiler *tiler = user_data;

  (void) list;

  if (tiler->tiled)
    tiler->last_event_us = g_get_monotonic_time ();
}

/* Reconciles the layout with what the user just did, once settled. */
static void
reconcile_now (TileflipTiler *tiler)
{
  guint          n = tiler->placed->len;
  TileflipRect  *rects;
  TileflipRect  *actual;
  gboolean      *valid;
  gboolean      *changed;
  gint           moved = -1;
  guint          n_diff = 0;
  guint          i;
  gboolean       layout_changed;
  Display       *xdisplay;

  if (n == 0)
    return;

  rects = g_new (TileflipRect, n);
  actual = g_new (TileflipRect, n);
  valid = g_new (gboolean, n);
  changed = g_new (gboolean, n);

  for (i = 0; i < n; i++)
    {
      PlacedWindow *placed = &g_array_index (tiler->placed, PlacedWindow, i);
      WnckWindow   *wnck_window;

      rects[i] = placed->rect;
      valid[i] = FALSE;

      wnck_window = tileflip_window_list_find_wnck (tiler->list, placed->xid);
      if (wnck_window == NULL)
        continue; /* closed while tiled: skipped, also at restore time */

      valid[i] = TRUE;
      wnck_window_get_geometry (wnck_window,
                                &actual[i].x, &actual[i].y,
                                &actual[i].width, &actual[i].height);

      /* A window the user chose to maximize or minimize is left alone. */
      if (wnck_window_is_maximized (wnck_window)
          || wnck_window_is_minimized (wnck_window))
        continue;

      if (!model_rect_equal (&rects[i], &actual[i]))
        {
          moved = (gint) i;
          n_diff++;
        }
    }

  if (n_diff == 0)
    goto out;

  if (n_diff > 1)
    {
      /* Several windows moved at once (WM churn or a very fast user):
       * adopt reality instead of guessing. */
      g_warning ("TileFlip: %u windows moved at once; adopting the current "
                 "geometries as the layout", n_diff);

      for (i = 0; i < n; i++)
        {
          if (valid[i])
            g_array_index (tiler->placed, PlacedWindow, i).rect = actual[i];
        }

      goto out;
    }

  /* Classify: a size change is a resize, a position change is a move. */
  if (rects[moved].width != actual[moved].width
      || rects[moved].height != actual[moved].height)
    layout_changed = tileflip_reconcile_resize (rects, n, moved, &actual[moved],
                                                 &tiler->workarea,
                                                 tiler->min_width,
                                                 tiler->min_height,
                                                 changed);
  else
    layout_changed = tileflip_reconcile_move (rects, n, moved, &actual[moved],
                                              changed);

  if (!layout_changed)
    goto out;

  /* Apply the reconciled layout: only the windows that ended up somewhere
   * else than they actually are. */
  xdisplay = gdk_x11_get_default_xdisplay ();

  for (i = 0; i < n; i++)
    {
      WnckWindow *wnck_window;

      g_array_index (tiler->placed, PlacedWindow, i).rect = rects[i];

      if (!changed[i] || !valid[i])
        continue;

      if (model_rect_equal (&rects[i], &actual[i]))
        continue; /* already there: never fight reality */

      wnck_window = tileflip_window_list_find_wnck (tiler->list,
                     g_array_index (tiler->placed, PlacedWindow, i).xid);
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

out:
  g_free (rects);
  g_free (actual);
  g_free (valid);
  g_free (changed);
}

static gboolean
monitor_tick (gpointer user_data)
{
  TileflipTiler *tiler = user_data;

  if (!tiler->tiled)
    return G_SOURCE_REMOVE;

  if (g_get_monotonic_time () - tiler->last_event_us >= TILEFLIP_SETTLE_US)
    reconcile_now (tiler);

  return G_SOURCE_CONTINUE;
}

static void
start_monitoring (TileflipTiler *tiler)
{
  tiler->last_event_us = g_get_monotonic_time ();

  tileflip_window_list_set_callback (tiler->list,
                                      on_window_list_changed, tiler);

  if (tiler->monitor_id == 0)
    tiler->monitor_id = g_timeout_add (TILEFLIP_MONITOR_TICK_MS,
                                        monitor_tick, tiler);
}

static void
stop_monitoring (TileflipTiler *tiler)
{
  if (tiler->monitor_id != 0)
    {
      g_source_remove (tiler->monitor_id);
      tiler->monitor_id = 0;
    }

  tileflip_window_list_set_callback (tiler->list, NULL, NULL);
}

TileflipTiler *
tileflip_tiler_new (TileflipWindowList *list)
{
  TileflipTiler *tiler;

  g_return_val_if_fail (list != NULL, NULL);

  tiler = g_new0 (TileflipTiler, 1);
  tiler->list = list;
  tiler->saved = g_array_new (FALSE, FALSE, sizeof (SavedWindow));
  tiler->placed = g_array_new (FALSE, FALSE, sizeof (PlacedWindow));

  return tiler;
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

  /* Cache the bottleneck: interactive reconciliation clamps with it. */
  tiler->min_width = min_width;
  tiler->min_height = min_height;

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

  /* The live layout model, and the interactive supervision. */
  g_array_set_size (tiler->placed, 0);
  for (i = 0; i < candidates->len; i++)
    {
      PlacedWindow placed;

      placed.xid = g_array_index (candidates, gulong, i);
      placed.rect = rects[i];
      g_array_append_val (tiler->placed, placed);
    }

  tiler->tiled = TRUE;
  start_monitoring (tiler);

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

  stop_monitoring (tiler);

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
  g_array_set_size (tiler->placed, 0);
  tiler->tiled = FALSE;

  return TRUE;
}

/* Also drop the live model, in case we were tiled. */
void
tileflip_tiler_free (TileflipTiler *tiler)
{
  if (tiler == NULL)
    return;

  stop_monitoring (tiler);

  g_array_unref (tiler->saved);
  g_array_unref (tiler->placed);
  g_free (tiler);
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

guint
tileflip_tiler_n_placed (const TileflipTiler *tiler)
{
  g_return_val_if_fail (tiler != NULL, 0);

  return tiler->placed->len;
}

const TileflipRect *
tileflip_tiler_get_placed (const TileflipTiler *tiler,
                           guint                index,
                           gulong              *out_xid)
{
  const PlacedWindow *placed;

  g_return_val_if_fail (tiler != NULL, NULL);

  if (index >= tiler->placed->len)
    return NULL;

  placed = &g_array_index (tiler->placed, PlacedWindow, index);

  if (out_xid != NULL)
    *out_xid = placed->xid;

  return &placed->rect;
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

  for (i = 0; i < tiler->placed->len; i++)
    {
      const PlacedWindow *placed = &g_array_index (tiler->placed, PlacedWindow, i);
      gchar              *rect = tileflip_rect_to_string (&placed->rect);

      g_string_append_printf (dump, "  tiled 0x%lx %s\n", placed->xid, rect);
      g_free (rect);
    }

  return g_string_free (dump, FALSE);
}
