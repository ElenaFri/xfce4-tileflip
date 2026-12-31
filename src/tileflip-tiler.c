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

#include "tileflip-config.h"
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
  glong         frame_ext[4]; /* _GTK_FRAME_EXTENTS compensated at the last
                                 apply; a change means a CSD window toggled
                                 its shadow (e.g. after unmaximizing) and the
                                 slot must be re-filled. G_MININT = unset. */
};

/* Interactive supervision: reconcile once the user's drag has settled
 * (no geometry event for TILEFLIP_SETTLE_US), checked every
 * TILEFLIP_MONITOR_TICK_MS. */
#define TILEFLIP_SETTLE_US        (300 * 1000)
#define TILEFLIP_MONITOR_TICK_MS  100


/*
 * The tiling state of one workspace: what the engine needs to manage the
 * layout of that workspace, kept separate from every other workspace.
 */
typedef struct _TileflipWorkspaceState TileflipWorkspaceState;

struct _TileflipWorkspaceState
{
  gint                    number;    /* workspace this state belongs to */
  GArray                 *saved;     /* SavedWindow: originals to restore */
  GArray                 *placed;    /* PlacedWindow: the live layout model */
  gboolean                tiled;     /* tiling active on this workspace */
  TileflipLayoutStrategy  strategy;  /* arrangement type captured for THIS
                                        workspace at tile time */
  TileflipOrientation     orientation; /* direction captured likewise */
  gint                    gap;       /* spacing captured likewise: a change
                                        must invalidate the remembered
                                        layout, or the setting would not
                                        apply on re-activation */
  gint                    margin;    /* outer margin, same treatment */
  gulong                  focus_xid; /* the window focused when this workspace
                                        was tiled: re-activated on restore so
                                        the keyboard focus comes back where the
                                        user left it. 0 = none captured */
};

struct _TileflipTiler
{
  TileflipWindowList *list;    /* borrowed, owned elsewhere */

  /*
   * Per-workspace tiling state. The tiler can tile several workspaces
   * independently: each entry of this hash table (workspace number →
   * TileflipWorkspaceState) holds the saved originals and the live layout
   * model of ONE workspace. The convenience pointers below point to the
   * state of the workspace the tiler is currently working on, set by
   * tileflip_tiler_tile() and the reconciliation.
   */
  GHashTable        *workspaces;   /* gint → TileflipWorkspaceState* */
  TileflipWorkspaceState *current; /* the state of the active workspace */

  TileflipLayoutInfo  layout;
  TileflipRect        workarea;
  gint                min_width;   /* bottleneck minimums, cached at tile time */
  gint                min_height;
  guint               monitor_id; /* settle-check timeout */
  gint64              last_event_us;    /* poked on every tracked change */
  gint64              last_reconcile_us; /* when the last reconcile pass
                                             ran: a pass only re-runs when
                                             new events arrived since, or
                                             when applies are still in
                                             flight — no idle polling */
  Display            *watch_display;    /* private connection: screen changes */
  GIOChannel         *watch_channel;
  guint               watch_id;
  Atom                watch_workarea_atom;
  GArray             *pending;   /* PendingApply: our geometry requests in flight */
  TileflipConfig     *config;    /* copy of the preferences, never NULL */
};
/* One of our geometry requests, waiting for the window manager to apply
 * it: the gesture reconciliation must not mistake it for a user change. */
typedef struct _PendingApply PendingApply;

struct _PendingApply
{
  gulong        xid;
  TileflipRect  expected;
  TileflipRect  last_seen;      /* actual geometry at the previous check */
  gboolean      last_seen_valid;
  gint64        deadline_us;
  guint         retries;
};

/* Our own applies are given this long to land before being retried. */
#define TILEFLIP_APPLY_TIMEOUT_US  (2 * G_USEC_PER_SEC)
#define TILEFLIP_APPLY_MAX_RETRIES  3

/* State of one of our geometry requests, for the gesture reconciliation. */
typedef enum
{
  TILEFLIP_APPLY_NONE,     /* no request in flight: a divergence is real */
  TILEFLIP_APPLY_FLYING,   /* request sent, waiting for the WM */
  TILEFLIP_APPLY_ADOPTED   /* the WM refused: reality was adopted instead */
} TileflipApplyState;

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
 * Whether the window can legally sit at @rect according to its
 * WM_NORMAL_HINTS: maximum size, and the resize-increment grid a
 * character-grid application (a terminal) imposes. When the model
 * asks for a geometry the hints forbid, the window manager clamps the
 * request: such a divergence is a WM refusal, not a user gesture.
 */
static gboolean
window_hints_allow (Display           *xdisplay,
                   gulong             xid,
                   const TileflipRect *rect)
{
  XSizeHints hints;
  glong      supplied = 0;

  if (XGetWMNormalHints (xdisplay, (Window) xid, &hints, &supplied) == 0)
    return TRUE;   /* no hints on file: anything goes */

  if ((hints.flags & PMaxSize) != 0
      && (rect->width > hints.max_width || rect->height > hints.max_height))
    return FALSE;

  if ((hints.flags & PResizeInc) != 0)
    {
      gint base_w = (hints.flags & PBaseSize) != 0 ? hints.base_width : 0;
      gint base_h = (hints.flags & PBaseSize) != 0 ? hints.base_height : 0;

      if (hints.width_inc > 1
          && (rect->width - base_w) % hints.width_inc != 0)
        return FALSE;

      if (hints.height_inc > 1
          && (rect->height - base_h) % hints.height_inc != 0)
        return FALSE;
    }

  return TRUE;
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

  if (tiler->current->tiled)
    tiler->last_event_us = g_get_monotonic_time ();
}

/*
 * Reads _GTK_FRAME_EXTENTS, the invisible client-side-decoration border a
 * GTK window draws around its content for its shadow and resize handles.
 * Fills @ext = {left, right, top, bottom} and returns TRUE when present,
 * else zeroes it and returns FALSE.
 *
 * This border is why tiling leaves a gap around modern GTK windows: the
 * window manager fills the slot with the window INCLUDING its invisible
 * border, so the visible content ends up smaller than its slot. The tiler
 * works in VISIBLE coordinates and compensates for this border whenever it
 * reads or writes a geometry (see read_visible_geometry/apply_geometry).
 */
static gboolean
gtk_frame_extents (Display *xdisplay,
                   gulong   xid,
                   glong    ext[4])
{
  static Atom    atom = None;
  Atom           actual_type;
  gint           actual_format;
  gulong         nitems = 0, bytes_after = 0;
  guchar        *data = NULL;

  ext[0] = ext[1] = ext[2] = ext[3] = 0;

  if (atom == None)
    atom = XInternAtom (xdisplay, "_GTK_FRAME_EXTENTS", False);

  if (XGetWindowProperty (xdisplay, (Window) xid, atom, 0, 4, False,
                          XA_CARDINAL, &actual_type, &actual_format,
                          &nitems, &bytes_after, &data) != Success)
    return FALSE;

  if (data == NULL)
    return FALSE;

  if (actual_type == XA_CARDINAL && actual_format == 32 && nitems >= 4)
    {
      const glong *cardinals = (const glong *) data;

      ext[0] = cardinals[0];
      ext[1] = cardinals[1];
      ext[2] = cardinals[2];
      ext[3] = cardinals[3];
      XFree (data);
      return TRUE;
    }

  XFree (data);
  return FALSE;
}

/*
 * Reads a window's VISIBLE geometry: the wnck geometry inset by its
 * invisible CSD border. The tiler's model and the layout live in these
 * coordinates, the ones the user actually sees.
 */
static void
read_visible_geometry (WnckWindow   *wnck_window,
                       gulong        xid,
                       TileflipRect *rect)
{
  glong ext[4];

  wnck_window_get_geometry (wnck_window, &rect->x, &rect->y,
                            &rect->width, &rect->height);

  if (gtk_frame_extents (gdk_x11_get_default_xdisplay (), xid, ext))
    {
      rect->x += (gint) ext[0];
      rect->y += (gint) ext[2];
      rect->width -= (gint) (ext[0] + ext[1]);
      rect->height -= (gint) (ext[2] + ext[3]);
    }
}

/*
 * Sends a VISIBLE-geometry request, expanding it by the window's invisible
 * CSD border so the visible content fills @rect exactly (no shadow gap).
 */
static void
set_visible_geometry (WnckWindow         *wnck_window,
                      gulong              xid,
                      const TileflipRect *rect)
{
  TileflipRect client = *rect;
  glong        ext[4];

  if (gtk_frame_extents (gdk_x11_get_default_xdisplay (), xid, ext))
    {
      client.x -= (gint) ext[0];
      client.y -= (gint) ext[2];
      client.width += (gint) (ext[0] + ext[1]);
      client.height += (gint) (ext[2] + ext[3]);
    }

  wnck_window_set_geometry (wnck_window,
                            WNCK_WINDOW_GRAVITY_STATIC,
                            WNCK_WINDOW_CHANGE_X | WNCK_WINDOW_CHANGE_Y
                            | WNCK_WINDOW_CHANGE_WIDTH | WNCK_WINDOW_CHANGE_HEIGHT,
                            client.x, client.y, client.width, client.height);
}

/* Applies a model rectangle to a window through EWMH (never a fight), and
 * remembers the request until the window manager confirms it. */
static void
apply_geometry (TileflipTiler      *tiler,
               gulong              xid,
               const TileflipRect *rect)
{
  WnckWindow *wnck_window = tileflip_window_list_find_wnck (tiler->list, xid);
  guint       i;

  if (wnck_window == NULL)
    return;

  set_visible_geometry (wnck_window, xid, rect);

  /* Track the request: while it is in flight, a divergence between the
   * model and the actual geometry is ours, not the user's. */
  for (i = 0; i < tiler->pending->len; i++)
    {
      PendingApply *pending = &g_array_index (tiler->pending, PendingApply, i);

      if (pending->xid == xid)
        {
          pending->expected = *rect;
          pending->last_seen_valid = FALSE;
          pending->deadline_us = g_get_monotonic_time () + TILEFLIP_APPLY_TIMEOUT_US;
          return;
        }
    }

  {
    PendingApply pending;

    pending.xid = xid;
    pending.expected = *rect;
    pending.last_seen_valid = FALSE;
    pending.deadline_us = g_get_monotonic_time () + TILEFLIP_APPLY_TIMEOUT_US;
    pending.retries = 0;

    g_array_append_val (tiler->pending, pending);
  }
}

/*
 * Clears a pending request once the window manager has applied it (the
 * actual matches it, divergent or not). Called for every placed window
 * on each reconciliation pass.
 */
static void
pending_clear_landed (TileflipTiler       *tiler,
                      gulong               xid,
                      const TileflipRect  *actual)
{
  guint i;

  for (i = 0; i < tiler->pending->len; i++)
    {
      PendingApply *pending = &g_array_index (tiler->pending, PendingApply, i);

      if (pending->xid == xid
          && model_rect_equal (&pending->expected, actual))
        {
          g_array_remove_index (tiler->pending, i);
          return;
        }
    }
}

/*
 * Classifies the divergence of a window for the gesture reconciliation.
 *
 * While one of our requests is in flight, the divergence is ours as long
 * as the window stays at its pre-request geometry. As soon as the actual
 * becomes something new, either the request landed (cleared by
 * pending_clear_landed()) or the user acted: a genuine user change is
 * then classified normally. A request that never lands is re-sent a few
 * times; one the window manager persistently refuses is dropped and
 * REALITY IS ADOPTED for that window.
 */
static TileflipApplyState
apply_flight_state (TileflipTiler       *tiler,
                    gulong               xid,
                    const TileflipRect  *actual)
{
  gint64 now = g_get_monotonic_time ();
  guint  i;

  for (i = 0; i < tiler->pending->len; i++)
    {
      PendingApply *pending = &g_array_index (tiler->pending, PendingApply, i);

      if (pending->xid != xid)
        continue;

      if (!pending->last_seen_valid)
        {
          /* First check since the request: remember the current actual as
           * the pre-request state to compare against. */
          pending->last_seen = *actual;
          pending->last_seen_valid = TRUE;

          if (now <= pending->deadline_us)
            return TILEFLIP_APPLY_FLYING;
        }
      else if (model_rect_equal (&pending->last_seen, actual))
        {
          /* Still at the pre-request geometry: our request in flight. */
          if (now <= pending->deadline_us)
            return TILEFLIP_APPLY_FLYING;
        }
      else
        {
          /* A NEW geometry appeared while our request was in flight:
           * the user acted; our request is obsolete. */
          g_array_remove_index (tiler->pending, i);

          return TILEFLIP_APPLY_NONE;
        }

      /* The request should have landed by now: send it again. */
      if (pending->retries < TILEFLIP_APPLY_MAX_RETRIES)
        {
          pending->retries++;
          pending->deadline_us = now + TILEFLIP_APPLY_TIMEOUT_US;

          if (g_getenv ("TILEFLIP_DEBUG") != NULL)
            g_printerr ("TileFlip [debug]: re-sending apply 0x%lx "
                        "(retry %u)\n", xid, pending->retries);

          apply_geometry (tiler, xid, &pending->expected);

          return TILEFLIP_APPLY_FLYING;
        }

      /* The window manager refuses this geometry: adopt reality for this
       * window instead of mistaking the divergence for a user gesture. */
      g_array_remove_index (tiler->pending, i);

      g_warning ("TileFlip: window 0x%lx does not accept its tiled geometry; "
                 "keeping its current geometry", xid);

      {
        guint k;

        for (k = 0; k < tiler->current->placed->len; k++)
          {
            PlacedWindow *placed = &g_array_index (tiler->current->placed, PlacedWindow, k);

            if (placed->xid == xid)
              placed->rect = *actual;
          }
      }

      return TILEFLIP_APPLY_ADOPTED;
    }

  return TILEFLIP_APPLY_NONE;
}

/* The discovery record of @xid, or NULL when the window is gone. */
static const TileflipWindow *
find_record (TileflipTiler *tiler,
            gulong        xid)
{
  guint i;

  for (i = 0; i < tileflip_window_list_n_windows (tiler->list); i++)
    {
      const TileflipWindow *record = tileflip_window_list_get (tiler->list, i);

      if (record->xid == xid)
        return record;
    }

  return NULL;
}

/*
 * Whether a record belongs to the tiled layout of the active workspace.
 * The user's configurable policies apply: the WM_CLASS exclusions, the
 * treatment of maximized windows (fullscreen ones are always released —
 * tiling over them would fight the user), and the minimized policy. */
static gboolean
record_eligible (const TileflipTiler *tiler,
                 const TileflipWindow *record,
                 gint                  active_workspace)
{
  if (record == NULL)
    return FALSE;

  if (record->fullscreen)
    return FALSE;

  if (record->maximized
      && tiler->config->maximized_policy == TILEFLIP_MAXIMIZED_RELEASE)
    return FALSE;

  /* TILEFLIP_MINIMIZED_KEEP: the window stays in the model, untouched.
   * RELEASE: it leaves (its space is swallowed by a neighbour). */
  if (record->minimized
      && tiler->config->minimized_policy == TILEFLIP_MINIMIZED_RELEASE)
    return FALSE;

  if (record->workspace != active_workspace && record->workspace != -1)
    return FALSE;

  if (tileflip_config_excludes_class (tiler->config, record->wm_class))
    return FALSE;

  /* Dialogs and transients are excluded by preference: the DIALOG and
   * UTILITY window types, and any window flagged transient-for another
   * (a NORMAL-typed satellite of its parent — WM_TRANSIENT_FOR). */
  if (tiler->config->exclude_dialogs
      && (record->type == TILEFLIP_WINDOW_DIALOG
          || record->type == TILEFLIP_WINDOW_UTILITY
          || record->transient))
    return FALSE;

  return TRUE;
}

static gboolean
placed_contains (TileflipTiler *tiler,
                 gulong         xid)
{
  guint i;

  for (i = 0; i < tiler->current->placed->len; i++)
    {
      if (g_array_index (tiler->current->placed, PlacedWindow, i).xid == xid)
        return TRUE;
    }

  return FALSE;
}

static gboolean
saved_contains (TileflipTiler *tiler,
                gulong         xid)
{
  guint i;

  for (i = 0; i < tiler->current->saved->len; i++)
    {
      if (g_array_index (tiler->current->saved, SavedWindow, i).xid == xid)
        return TRUE;
    }

  return FALSE;
}

/*
 * A window left the layout (closed, minimized, fullscreen, moved away):
 * its space is swallowed by the neighbour sharing the longest boundary,
 * keeping the layout gapless and every other adjustment untouched. The
 * departed window itself is never touched.
 */
static void
remove_placed_window (TileflipTiler *tiler,
                     guint          index)
{
  guint          n = tiler->current->placed->len;
  TileflipRect  *rects = g_new (TileflipRect, n);
  gboolean      *changed = g_new (gboolean, n);
  guint          i;

  for (i = 0; i < n; i++)
    rects[i] = g_array_index (tiler->current->placed, PlacedWindow, i).rect;

  if (tileflip_reconcile_remove (rects, n, index, tiler->config->gap, changed))
    {
      for (i = 0; i < n; i++)
        {
          PlacedWindow *placed;

          if (i == index || !changed[i])
            continue;

          placed = &g_array_index (tiler->current->placed, PlacedWindow, i);
          placed->rect = rects[i];
          apply_geometry (tiler, placed->xid, &placed->rect);
        }
    }

  g_array_remove_index (tiler->current->placed, index);
  XFlush (gdk_x11_get_default_xdisplay ());

  g_free (rects);
  g_free (changed);
}

/*
 * Integrates a newcomer: half of the largest window, along its long axis.
 * Its current geometry is saved as its original, so disabling tiling
 * still restores the exact pre-integration desktop. When nothing can be
 * split without breaking a minimum, the newcomer stays floating.
 */
static void
add_window (TileflipTiler *tiler,
            gulong         xid)
{
  guint         n = tiler->current->placed->len;
  TileflipRect  new_rect;
  gboolean      was_maximized = FALSE;
  WnckWindow   *wnck_window;
  guint         i;

  /* MAXIMIZED_TILE: the integration is fake unless the newcomer is
   * unmaximized first — the geometry request below is a silent no-op on
   * a maximized window. The wait is bounded (3 s, as at activation). */
  wnck_window = tileflip_window_list_find_wnck (tiler->list, xid);
  if (wnck_window != NULL && wnck_window_is_maximized (wnck_window)
      && tiler->config->maximized_policy == TILEFLIP_MAXIMIZED_TILE)
    {
      GArray *one = g_array_new (FALSE, FALSE, sizeof (gulong));

      was_maximized = TRUE;
      wnck_window_unmaximize (wnck_window);
      g_array_append_val (one, xid);
      wait_unmaximized (tiler->list, one);
      g_array_unref (one);
    }

  if (n == 0)
    {
      /* First window of the layout: everything is available. */
      new_rect = tiler->workarea;
    }
  else
    {
      TileflipRect *rects = g_new (TileflipRect, n);
      gboolean     *changed = g_new (gboolean, n);
      guint         split_index = 0;

      for (i = 0; i < n; i++)
        rects[i] = g_array_index (tiler->current->placed, PlacedWindow, i).rect;

      if (!tileflip_reconcile_add (rects, n, tiler->min_width, tiler->min_height,
                                   tiler->config->gap,
                                   &new_rect, &split_index, changed))
        {
          /* No space to spare: the newcomer stays floating. */
          g_free (rects);
          g_free (changed);
          return;
        }

      if (g_getenv ("TILEFLIP_DEBUG") != NULL)
        g_printerr ("TileFlip [debug]: adding 0x%lx at (%d,%d) %dx%d "
                    "(split of 0x%lx, %u window(s) before)\n",
                    xid, new_rect.x, new_rect.y, new_rect.width, new_rect.height,
                    g_array_index (tiler->current->placed, PlacedWindow, split_index).xid,
                    n);

      for (i = 0; i < n; i++)
        {
          PlacedWindow *placed;

          if (!changed[i])
            continue;

          placed = &g_array_index (tiler->current->placed, PlacedWindow, i);
          placed->rect = rects[i];
          apply_geometry (tiler, placed->xid, &placed->rect);
        }

      g_free (rects);
      g_free (changed);
    }

  /* Remember where the newcomer came from, for the final restore. */
  if (!saved_contains (tiler, xid))
    {
      SavedWindow  saved;

      saved.xid = xid;
      saved.rect.x = saved.rect.y = saved.rect.width = saved.rect.height = 0;
      saved.was_maximized = was_maximized;

      if (wnck_window == NULL)
        wnck_window = tileflip_window_list_find_wnck (tiler->list, xid);

      if (wnck_window != NULL)
        wnck_window_get_geometry (wnck_window,
                                  &saved.rect.x, &saved.rect.y,
                                  &saved.rect.width, &saved.rect.height);

      g_array_append_val (tiler->current->saved, saved);
    }

  {
    PlacedWindow placed;

    placed.xid = xid;
    placed.rect = new_rect;
    placed.frame_ext[0] = G_MININT; /* unset: the first reconcile fills it */
    g_array_append_val (tiler->current->placed, placed);
  }

  apply_geometry (tiler, xid, &new_rect);
  XFlush (gdk_x11_get_default_xdisplay ());
}

/*
 * Integrates arrivals and releases departures. Returns TRUE when the
 * layout changed (the caller then skips gesture reconciliation for one
 * pass: the applies must settle first).
 */
static gboolean
reconcile_lifecycle (TileflipTiler *tiler)
{
  gint    active_workspace = tiler->current != NULL ? tiler->current->number : -1;
  gboolean changed = FALSE;
  guint   i, n_records;

  /* Windows that left the layout. */
  for (i = tiler->current->placed->len; i-- > 0; )
    {
      gulong              xid = g_array_index (tiler->current->placed, PlacedWindow, i).xid;
      const TileflipWindow *record = find_record (tiler, xid);

      if (record_eligible (tiler, record, active_workspace))
        continue;

      /* MINIMIZED_KEEP: the window stays in the model untouched — its
       * rectangle stays reserved until it comes back. */
      if (record != NULL && record->minimized
          && tiler->config->minimized_policy == TILEFLIP_MINIMIZED_KEEP)
        continue;

      /* MAXIMIZED_TILE: an unmaximize is in flight; give the window a
       * moment before re-judging it. */
      if (record != NULL && record->maximized
          && tiler->config->maximized_policy == TILEFLIP_MAXIMIZED_TILE)
        continue;

      if (g_getenv ("TILEFLIP_DEBUG") != NULL)
        g_printerr ("TileFlip [debug]: removing 0x%lx from the layout: %s\n",
                    xid,
                    record == NULL ? "not in the discovery list" :
                    record->minimized ? "minimized" :
                    record->maximized ? "maximized" :
                    record->fullscreen ? "fullscreen" :
                    "workspace moved");

      remove_placed_window (tiler, i);
      changed = TRUE;
    }

  /* Windows that arrived, in discovery order. The auto-integration
   * preference gates this: disabled, newcomers stay floating. */
  n_records = tileflip_window_list_n_windows (tiler->list);
  for (i = 0; i < n_records; i++)
    {
      const TileflipWindow *record = tileflip_window_list_get (tiler->list, i);

      if (!record_eligible (tiler, record, active_workspace))
        continue;

      if (!tiler->config->auto_integrate)
        continue;

      if (placed_contains (tiler, record->xid))
        continue;

      add_window (tiler, record->xid);
      changed = TRUE;
    }

  return changed;
}

/* Whether the EWMH workarea changed since the last pass, and its new
 * value when it did. */
static gboolean
workarea_changed (TileflipTiler *tiler)
{
  gint          active_workspace = tiler->current != NULL ? tiler->current->number : -1;
  TileflipRect  area;

  if (active_workspace < 0)
    return FALSE;

  if (!read_workarea (gdk_x11_get_default_xdisplay (), active_workspace, &area))
    return FALSE;

  if (model_rect_equal (&area, &tiler->workarea))
    return FALSE;

  if (g_getenv ("TILEFLIP_DEBUG") != NULL)
    {
      gchar *old = tileflip_rect_to_string (&tiler->workarea);
      gchar *new = tileflip_rect_to_string (&area);

      g_printerr ("TileFlip [debug]: workarea changed %s -> %s\n", old, new);
      g_free (old);
      g_free (new);
    }

  tiler->workarea = area;

  return TRUE;
}

/*
 * Computes the layout for the current workspace's arrangement, falling
 * back to the adaptive 2D layout when the chosen one cannot fit every
 * window at its minimum size. A vertical split of many windows, say, can
 * be infeasible on a short workarea (each row below the tallest window's
 * minimum height); rather than refuse to tile at all, the engine lays the
 * windows out in a grid that does fit. Returns FALSE only when even the
 * adaptive layout is infeasible.
 */
static gboolean
compute_current_layout (TileflipTiler *tiler,
                        guint          n,
                        gint           min_width,
                        gint           min_height,
                        TileflipRect  *rects)
{
  if (tileflip_layout_compute_full (&tiler->workarea, n,
                                    tiler->current->strategy,
                                    tiler->current->orientation,
                                    tiler->config->gap,
                                    tiler->config->margin,
                                    min_width, min_height,
                                    rects, &tiler->layout))
    return TRUE;

  if (tiler->current->strategy == TILEFLIP_LAYOUT_ADAPTIVE)
    return FALSE;

  if (g_getenv ("TILEFLIP_DEBUG") != NULL)
    g_printerr ("TileFlip [debug]: %u windows do not fit the chosen "
                "arrangement; falling back to the adaptive layout\n", n);

  return tileflip_layout_compute_full (&tiler->workarea, n,
                                      TILEFLIP_LAYOUT_ADAPTIVE,
                                      tiler->current->orientation,
                                      tiler->config->gap,
                                      tiler->config->margin,
                                      min_width, min_height,
                                      rects, &tiler->layout);
}

/*
 * Full relayout after a screen, monitor or panel change. Manual
 * adjustments are lost — unavoidable when the available area itself
 * changed. The original geometries are NOT re-saved: the final restore
 * still returns every window to its pre-tiling desktop.
 */
static void
relayout (TileflipTiler *tiler)
{
  gint           active_workspace = tiler->current != NULL ? tiler->current->number : -1;
  guint          n, i;
  TileflipRect  *rects;

  /* Drop the placed windows that left, so no space is reserved for them. */
  for (i = tiler->current->placed->len; i-- > 0; )
    {
      gulong xid = g_array_index (tiler->current->placed, PlacedWindow, i).xid;

      if (!record_eligible (tiler, find_record (tiler, xid), active_workspace))
        g_array_remove_index (tiler->current->placed, i);
    }

  n = tiler->current->placed->len;
  if (n == 0)
    return;

  if (g_getenv ("TILEFLIP_DEBUG") != NULL)
    g_printerr ("TileFlip [debug]: relayout of %u window(s)\n", n);

  rects = g_new (TileflipRect, n);

  if (!compute_current_layout (tiler, n, tiler->min_width, tiler->min_height,
                               rects))
    {
      g_warning ("TileFlip: no layout for %u windows after the workarea "
                 "changed; keeping the current layout", n);
      g_free (rects);
      return;
    }

  for (i = 0; i < n; i++)
    {
      PlacedWindow *placed = &g_array_index (tiler->current->placed, PlacedWindow, i);

      placed->rect = rects[i];
      apply_geometry (tiler, placed->xid, &placed->rect);
    }

  XFlush (gdk_x11_get_default_xdisplay ());
  g_free (rects);
}

/* Watches the screen on a private X connection: a root resize (resolution
 * or monitor change) or a _NET_WORKAREA update (panel struts) pokes the
 * reconciliation, which then re-reads the workarea and relayouts. */
static gboolean
on_screen_event (GIOChannel   *channel,
                 GIOCondition  condition,
                 gpointer      user_data)
{
  TileflipTiler *tiler = user_data;
  XEvent         event;
  gboolean       poke = FALSE;

  (void) channel;
  (void) condition;

  while (!poke && XPending (tiler->watch_display) > 0)
    {
      XNextEvent (tiler->watch_display, &event);

      if (event.type == ConfigureNotify)
        poke = TRUE; /* the root window itself was resized */
      else if (event.type == PropertyNotify
               && event.xproperty.atom == tiler->watch_workarea_atom
               && event.xproperty.state == PropertyNewValue)
        poke = TRUE; /* the workarea changed (panel struts, monitors) */
    }

  if (poke && tiler->current->tiled)
    tiler->last_event_us = g_get_monotonic_time ();

  return G_SOURCE_CONTINUE;
}

static void
start_screen_watch (TileflipTiler *tiler)
{
  Window root;

  if (tiler->watch_channel != NULL)
    return;

  tiler->watch_display = XOpenDisplay (NULL);
  if (tiler->watch_display == NULL)
    return;

  tiler->watch_workarea_atom = XInternAtom (tiler->watch_display,
                                            "_NET_WORKAREA", False);
  root = DefaultRootWindow (tiler->watch_display);
  XSelectInput (tiler->watch_display, root,
                StructureNotifyMask | PropertyChangeMask);

  tiler->watch_channel = g_io_channel_unix_new (ConnectionNumber (tiler->watch_display));
  tiler->watch_id = g_io_add_watch (tiler->watch_channel, G_IO_IN,
                                    on_screen_event, tiler);
}

static void
stop_screen_watch (TileflipTiler *tiler)
{
  if (tiler->watch_channel == NULL)
    return;

  g_source_remove (tiler->watch_id);
  g_io_channel_unref (tiler->watch_channel);
  tiler->watch_channel = NULL;

  XCloseDisplay (tiler->watch_display);
  tiler->watch_display = NULL;
}

/* Reconciles the layout with what the user just did, once settled. */
static void
reconcile_now (TileflipTiler *tiler)
{
  /* 1. Screen, monitor or panel change: full relayout. */
  if (workarea_changed (tiler))
    {
      relayout (tiler);
      return; /* the new layout settles; gestures reconcile next pass */
    }

  /* 2. Lifecycle: windows opened, closed, minimized, restored, moved
   * between workspaces, gone fullscreen. */
  if (reconcile_lifecycle (tiler))
    return; /* applies settle; gestures reconcile next pass */

  /* 3. Interactive gesture reconciliation. */
  {
  guint          n = tiler->current->placed->len;
  TileflipRect  *rects;
  TileflipRect  *actual;
  gboolean      *valid;
  gboolean      *changed;
  gint           moved = -1;
  guint          n_diff = 0;
  guint          i;
  gboolean       layout_changed = FALSE;
  Display       *xdisplay;

  if (n == 0)
    return;

  rects = g_new (TileflipRect, n);
  actual = g_new (TileflipRect, n);
  valid = g_new (gboolean, n);
  changed = g_new (gboolean, n);

  for (i = 0; i < n; i++)
    {
      PlacedWindow *placed = &g_array_index (tiler->current->placed, PlacedWindow, i);
      WnckWindow   *wnck_window;

      rects[i] = placed->rect;
      valid[i] = FALSE;

      wnck_window = tileflip_window_list_find_wnck (tiler->list, placed->xid);
      if (wnck_window == NULL)
        continue; /* closed while tiled: skipped, also at restore time */

      valid[i] = TRUE;
      read_visible_geometry (wnck_window, placed->xid, &actual[i]);

      pending_clear_landed (tiler, placed->xid, &actual[i]);

      /*
       * A CSD window toggles its invisible shadow when it stops being
       * maximized: the extents go from 0 to non-zero AFTER we applied the
       * slot, so the visible content ends up smaller than its slot (a
       * margin on the shadowed sides). Detect the extents change and
       * re-apply — set_visible_geometry now expands by the current shadow
       * so the visible content fills the slot. The extents are stable for
       * a floating window, so this never fights a user resize (that leaves
       * the extents untouched). */
      {
        glong ext[4];

        gtk_frame_extents (gdk_x11_get_default_xdisplay (), placed->xid, ext);

        if (placed->frame_ext[0] != ext[0] || placed->frame_ext[1] != ext[1]
            || placed->frame_ext[2] != ext[2] || placed->frame_ext[3] != ext[3])
          {
            placed->frame_ext[0] = ext[0];
            placed->frame_ext[1] = ext[1];
            placed->frame_ext[2] = ext[2];
            placed->frame_ext[3] = ext[3];

            if (!model_rect_equal (&actual[i], &placed->rect))
              {
                set_visible_geometry (wnck_window, placed->xid, &placed->rect);
                continue; /* re-applied: judge it settled next pass */
              }
          }
      }

      /* A window the user took out of the normal flow is left alone;
       * the configurable policies decide which ones. */
      if (wnck_window_is_fullscreen (wnck_window))
        continue;

      if (wnck_window_is_maximized (wnck_window)
          && tiler->config->maximized_policy == TILEFLIP_MAXIMIZED_RELEASE)
        continue;

      if (wnck_window_is_minimized (wnck_window)
          && tiler->config->minimized_policy == TILEFLIP_MINIMIZED_RELEASE)
        continue;

      /* MINIMIZED_KEEP windows stay in the model untouched: their
       * geometry is irrelevant while hidden, skip the diff. */
      if (wnck_window_is_minimized (wnck_window))
        continue;

      if (!model_rect_equal (&rects[i], &actual[i]))
        {
          TileflipApplyState flight;

          flight = apply_flight_state (tiler, placed->xid, &actual[i]);

          if (flight == TILEFLIP_APPLY_FLYING)
            continue; /* our own request, still on its way */

          if (flight == TILEFLIP_APPLY_ADOPTED)
            {
              /* The window manager persistently refuses the model geometry
               * (size hints). Adopt reality — and re-anchor against the
               * area boundary the window could not reach, so the residue
               * goes to the interior where the neighbours absorb it. */
              layout_changed |= tileflip_reconcile_adopt (
                  rects, n, i, &actual[i], &tiler->workarea,
                  tiler->min_width, tiler->min_height, tiler->config->gap,
                  changed);
              continue;
            }

          moved = (gint) i;
          n_diff++;
        }
    }

  if (n_diff == 0)
    {
      if (layout_changed)
        goto apply;   /* an adopted window was re-anchored */
      goto out;
    }

  if (n_diff > 1)
    {
      /*
       * Several windows diverged at once: window-manager churn, or —
       * the common case — several slots that size hints clamped in the
       * same settle window. Blanket adoption of the actual geometries
       * would leave the freed space empty forever; instead adopt each
       * one in order — reality kept, residue re-anchored to the area
       * boundaries, neighbours absorbing it — so the tiling keeps
       * filling the workarea.
       */
      layout_changed = FALSE;

      for (i = 0; i < n; i++)
 {
          if (!valid[i] || model_rect_equal (&rects[i], &actual[i]))
            continue;

          layout_changed |= tileflip_reconcile_adopt (
              rects, n, i, &actual[i], &tiler->workarea,
              tiler->min_width, tiler->min_height, tiler->config->gap,
              changed);
        }

      if (layout_changed)
        goto apply;

      goto out;
    }

  /* A model geometry the window's own size hints forbid was never a user
   * gesture: the window manager clamped our request (a terminal's
   * character grid, a maximum size). Adopt reality — re-anchored so the
   * residue goes to the interior — instead of treating it as a resize. */
  if (!window_hints_allow (gdk_x11_get_default_xdisplay (),
                          g_array_index (tiler->current->placed,
                                         PlacedWindow, moved).xid,
                          &rects[moved]))
    {
      if (g_getenv ("TILEFLIP_DEBUG") != NULL)
        g_printerr ("TileFlip [debug]: WM clamp on 0x%lx: adopting reality\n",
                    g_array_index (tiler->current->placed,
                                   PlacedWindow, moved).xid);

      layout_changed = tileflip_reconcile_adopt (
          rects, n, moved, &actual[moved], &tiler->workarea,
          tiler->min_width, tiler->min_height, tiler->config->gap, changed);

      if (layout_changed)
        goto apply;

      goto out;
    }

  /* Classify: a size change is a resize, a position change is a move. */
  if (rects[moved].width != actual[moved].width
      || rects[moved].height != actual[moved].height)
    {
      if (g_getenv ("TILEFLIP_DEBUG") != NULL)
        {
          gchar *m = tileflip_rect_to_string (&rects[moved]);
          gchar *a = tileflip_rect_to_string (&actual[moved]);

          g_printerr ("TileFlip [debug]: gesture RESIZE 0x%lx: model %s, user %s\n",
                      g_array_index (tiler->current->placed, PlacedWindow, moved).xid, m, a);
          g_free (m);
          g_free (a);
        }

      layout_changed = tileflip_reconcile_resize (rects, n, moved, &actual[moved],
                                                   &tiler->workarea,
                                                   tiler->min_width,
                                                   tiler->min_height,
                                                   tiler->config->gap,
                                                   changed);
    }
  else
    {
      if (g_getenv ("TILEFLIP_DEBUG") != NULL)
        {
          gchar *m = tileflip_rect_to_string (&rects[moved]);
          gchar *a = tileflip_rect_to_string (&actual[moved]);

          g_printerr ("TileFlip [debug]: gesture MOVE 0x%lx: model %s, user %s\n",
                      g_array_index (tiler->current->placed, PlacedWindow, moved).xid, m, a);
          g_free (m);
          g_free (a);
        }

      layout_changed = tileflip_reconcile_move (rects, n, moved, &actual[moved],
                                                  changed);
    }

  if (!layout_changed)
    goto out;

apply:
  /* Apply the reconciled layout: only the windows that ended up somewhere
   * else than they actually are. */
  xdisplay = gdk_x11_get_default_xdisplay ();

  for (i = 0; i < n; i++)
    {
      WnckWindow *wnck_window;

      g_array_index (tiler->current->placed, PlacedWindow, i).rect = rects[i];

      if (!changed[i] || !valid[i])
        continue;

      if (model_rect_equal (&rects[i], &actual[i]))
        continue; /* already there: never fight reality */

      wnck_window = tileflip_window_list_find_wnck (tiler->list,
                     g_array_index (tiler->current->placed, PlacedWindow, i).xid);
      if (wnck_window == NULL)
        continue;

      set_visible_geometry (wnck_window,
                            g_array_index (tiler->current->placed, PlacedWindow, i).xid,
                            &rects[i]);
    }

  XFlush (xdisplay);

out:
  g_free (rects);
  g_free (actual);
  g_free (valid);
  g_free (changed);
  } /* end of the gesture reconciliation step */
}

static gboolean
monitor_tick (gpointer user_data)
{
  TileflipTiler *tiler = user_data;

  if (!tiler->current->tiled)
    return G_SOURCE_REMOVE;

  if (g_get_monotonic_time () - tiler->last_event_us < TILEFLIP_SETTLE_US)
    return G_SOURCE_CONTINUE;

  /*
   * Reconcile only when something new happened since the last pass — new
   * geometry/lifecycle events, or applies still waiting for the window
   * manager (their retries and landing checks need the passes). With
   * nothing pending and nothing new, the tick is a no-op: the layout is
   * settled and every change pokes last_event_us, so the next pass is
   * one settle window away. This keeps a tiled desktop from polling X
   * (geometry reads, _GTK_FRAME_EXTENTS property reads) ten times a
   * second while idle.
   */
  if (tiler->last_event_us <= tiler->last_reconcile_us
      && tiler->pending->len == 0)
    return G_SOURCE_CONTINUE;

  tiler->last_reconcile_us = g_get_monotonic_time ();

  if (g_getenv ("TILEFLIP_DEBUG") != NULL)
    g_printerr ("TileFlip [debug]: reconcile pass\n");

  reconcile_now (tiler);

  return G_SOURCE_CONTINUE;
}

static void
start_monitoring (TileflipTiler *tiler)
{
  tiler->last_event_us = g_get_monotonic_time ();

  tileflip_window_list_set_callback (tiler->list,
                                      on_window_list_changed, tiler);

  start_screen_watch (tiler);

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

  stop_screen_watch (tiler);

  tileflip_window_list_set_callback (tiler->list, NULL, NULL);
}

/* Frees one workspace state. */
static void
workspace_state_free (TileflipWorkspaceState *state)
{
  if (state == NULL)
    return;

  g_array_unref (state->saved);
  g_array_unref (state->placed);
  g_free (state);
}

/*
 * The tiling state of a workspace, created on first use: the workspace
 * keeps its own saved originals and live layout model, independent from
 * every other workspace.
 */
static TileflipWorkspaceState *
workspace_state_get (TileflipTiler *tiler,
                    gint           number)
{
  TileflipWorkspaceState *state;

  state = g_hash_table_lookup (tiler->workspaces,
                               GINT_TO_POINTER (number));

  if (state == NULL)
    {
      state = g_new0 (TileflipWorkspaceState, 1);
      state->number = number;
      state->saved = g_array_new (FALSE, FALSE, sizeof (SavedWindow));
      state->placed = g_array_new (FALSE, FALSE, sizeof (PlacedWindow));
      state->tiled = FALSE;
      state->strategy = tiler->config->strategy;
      state->orientation = tiler->config->orientation;
      state->gap = tiler->config->gap;
      state->margin = tiler->config->margin;

      g_hash_table_insert (tiler->workspaces,
                           GINT_TO_POINTER (number), state);
    }

  /* The tiler works on one workspace at a time. */
  tiler->current = state;

  return state;
}

TileflipTiler *
tileflip_tiler_new (TileflipWindowList *list)
{
  TileflipTiler *tiler;

  g_return_val_if_fail (list != NULL, NULL);

  tiler = g_new0 (TileflipTiler, 1);
  tiler->list = list;
  tiler->workspaces = g_hash_table_new_full (NULL, NULL, NULL, (GDestroyNotify) workspace_state_free);
  tiler->pending = g_array_new (FALSE, FALSE, sizeof (PendingApply));
  tiler->config = tileflip_config_new ();

  return tiler;
}

void
tileflip_tiler_set_config (TileflipTiler     *tiler,
                           const TileflipConfig *config)
{
  g_return_if_fail (tiler != NULL);
  g_return_if_fail (config != NULL);

  tileflip_config_free (tiler->config);
  tiler->config = tileflip_config_copy (config);
  tileflip_config_sanitize (tiler->config);

  /* The minimums are consulted at tile time: a change applies on the next
   * activation, never rearranging the current layout. */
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

  /*
   * Bind to the workspace we are tiling BEFORE anything else — even
   * before the "already tiled" check: that check must look at THIS
   * workspace's state, not at whichever workspace was tiled last.
   */
  {
    gint workspace = -1;

    {
      WnckScreen    *ws_screen = tileflip_window_list_get_screen (tiler->list);
      WnckWorkspace *active;

      wnck_screen_force_update (ws_screen);
      active = wnck_screen_get_active_workspace (ws_screen);

      if (active != NULL)
        workspace = wnck_workspace_get_number (active);
    }

    if (workspace < 0)
      {
        g_set_error (error, TILEFLIP_TILER_ERROR,
                     TILEFLIP_TILER_ERROR_NO_WORKAREA,
                     "no active workspace");
        return FALSE;
      }

    workspace_state_get (tiler, workspace);
  }

  /* NOW the check: is THIS workspace already tiled? Repeated activation
   * must not re-save the tiled geometry as original. */
  if (tiler->current->tiled)
    return TRUE;

  /*
   * Remember which window the user is working in BEFORE any geometry
   * change: restore() gives the keyboard focus back to it, so disabling
   * the tiling returns the user where they were — not to whatever window
   * the window manager happened to restack last.
   */
  {
    WnckScreen *ws_screen = tileflip_window_list_get_screen (tiler->list);
    WnckWindow *focused = wnck_screen_get_active_window (ws_screen);

    tiler->current->focus_xid = focused != NULL ? wnck_window_get_xid (focused) : 0;
  }

  /*
   * Capture the arrangement for THIS workspace: a later relayout (and the
   * fresh layout below) uses the workspace's own orientation, not whatever
   * another workspace was last tiled with. When the user changed the
   * arrangement — or the spacing, which changes every rectangle — since
   * this workspace was last tiled, the remembered layout belongs to the
   * old settings: discard it so the new ones take effect (an explicit
   * setting change outranks the layout memory).
   */
  if (tiler->current->placed->len > 0
      && (tiler->current->strategy != tiler->config->strategy
          || tiler->current->orientation != tiler->config->orientation
          || tiler->current->gap != tiler->config->gap
          || tiler->current->margin != tiler->config->margin))
    g_array_set_size (tiler->current->placed, 0);

  tiler->current->strategy = tiler->config->strategy;
  tiler->current->orientation = tiler->config->orientation;
  tiler->current->gap = tiler->config->gap;
  tiler->current->margin = tiler->config->margin;

  /*
   * The remembered layout is only reused when it still covers every window
   * that should be tiled. If one became eligible since it was last tiled
   * (a maximized window unmaximized under the TILE policy, a window opened
   * while the workspace was untiled, the maximized policy changed), reusing
   * the remembered rectangles would leave it out, and the live
   * reconciliation would then squeeze it in as a half-split — smaller than
   * its neighbours. Recompute a fresh, equal layout in that case.
   */
  if (tiler->current->placed->len > 0)
    {
      GArray  *candidates = collect_candidates (tiler->list,
                                                tiler->current->number);
      gboolean complete = TRUE;
      guint    i;

      for (i = 0; i < candidates->len; i++)
        {
          gulong xid = g_array_index (candidates, gulong, i);

          if (record_eligible (tiler, find_record (tiler, xid),
                               tiler->current->number)
              && !placed_contains (tiler, xid))
            {
              complete = FALSE;
              break;
            }
        }

      g_array_unref (candidates);

      if (!complete)
        g_array_set_size (tiler->current->placed, 0);
    }

  /*
   * Remembered layout: if this workspace was tiled before (and restored),
   * re-apply the previous arrangement — manual adjustments included —
   * instead of computing a new one. The preferences still apply: windows
   * that became ineligible leave the model, and maximized windows are
   * unmaximized under the TILE policy — a geometry request is a silent
   * no-op on a maximized window.
   */
  if (tiler->current->placed->len > 0)
    {
      Display *xdisplay = gdk_x11_get_default_xdisplay ();
      GArray  *maximized = g_array_new (FALSE, FALSE, sizeof (gulong));
      guint    i;

      /* 1. Drop the windows that are no longer eligible: closed, excluded,
       * minimized or maximized under RELEASE, moved to another workspace.
       * Their space goes to a neighbour, as during the live reconciliation.
       * MINIMIZED_KEEP windows stay in the model untouched. */
      {
        const gint active_workspace = tiler->current->number;

        for (i = tiler->current->placed->len; i-- > 0; )
          {
            gulong                xid = g_array_index (tiler->current->placed,
                                                        PlacedWindow, i).xid;
            const TileflipWindow *record = find_record (tiler, xid);

            if (record_eligible (tiler, record, active_workspace))
              continue;

            if (record != NULL && record->minimized
                && tiler->config->minimized_policy == TILEFLIP_MINIMIZED_KEEP)
              continue;

            remove_placed_window (tiler, i);
          }
      }

      /* 2. MAXIMIZED_TILE: unmaximize before applying the remembered
       * rectangles, and wait for the window manager to confirm. */
      if (tiler->config->maximized_policy == TILEFLIP_MAXIMIZED_TILE)
        {
          for (i = 0; i < tiler->current->placed->len; i++)
            {
              gulong      xid = g_array_index (tiler->current->placed,
                                                PlacedWindow, i).xid;
              WnckWindow *wnck_window;

              wnck_window = tileflip_window_list_find_wnck (tiler->list, xid);
              if (wnck_window != NULL && wnck_window_is_maximized (wnck_window))
                {
                  wnck_window_unmaximize (wnck_window);
                  g_array_append_val (maximized, xid);
                }
            }

          if (maximized->len > 0)
            wait_unmaximized (tiler->list, maximized);
        }

      /* 3. Save the current (original) geometries — now floating for the
       * windows just unmaximized — with their original maximized state. */
      g_array_set_size (tiler->current->saved, 0);

      for (i = 0; i < tiler->current->placed->len; i++)
        {
          PlacedWindow *placed = &g_array_index (tiler->current->placed,
                                                  PlacedWindow, i);
          SavedWindow  saved;
          WnckWindow   *wnck_window;
          guint         k;

          wnck_window = tileflip_window_list_find_wnck (tiler->list,
                                                          placed->xid);
          if (wnck_window == NULL)
            continue;

          saved.xid = placed->xid;
          saved.rect.x = saved.rect.y = 0;
          saved.rect.width = saved.rect.height = 0;
          saved.was_maximized = FALSE;

          for (k = 0; k < maximized->len; k++)
            {
              if (g_array_index (maximized, gulong, k) == saved.xid)
                saved.was_maximized = TRUE;
            }

          wnck_window_get_geometry (wnck_window,
                                    &saved.rect.x, &saved.rect.y,
                                    &saved.rect.width, &saved.rect.height);
          g_array_append_val (tiler->current->saved, saved);
        }

      /* 4. Apply the remembered arrangement. The CSD shadow may have
       * changed since this layout was last live (a window maximized then
       * unmaximized): mark the extents unset so the first reconcile
       * re-fills the slot. */
      for (i = 0; i < tiler->current->placed->len; i++)
        {
          PlacedWindow *placed = &g_array_index (tiler->current->placed,
                                                 PlacedWindow, i);
          placed->frame_ext[0] = G_MININT;
          apply_geometry (tiler, placed->xid, &placed->rect);
        }

      XFlush (xdisplay);

      g_array_unref (maximized);

      tiler->current->tiled = TRUE;
      start_monitoring (tiler);

      return TRUE;
    }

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

  /* The preferences apply at activation too, not only during the live
   * reconciliation: excluded classes, dialogs, and maximized windows under
   * the RELEASE policy never enter a fresh layout. */
  {
    GArray *eligible = g_array_new (FALSE, FALSE, sizeof (gulong));

    for (i = 0; i < candidates->len; i++)
      {
        gulong xid = g_array_index (candidates, gulong, i);

        if (record_eligible (tiler, find_record (tiler, xid), active_workspace))
          g_array_append_val (eligible, xid);
      }

    g_array_unref (candidates);
    candidates = eligible;
  }

  /* The layout must respect every window: use the largest minimum. */
  for (i = 0; i < candidates->len; i++)
    {
      gint w, h;

      window_min_size (xdisplay, g_array_index (candidates, gulong, i), &w, &h);
      min_width = MAX (min_width, w);
      min_height = MAX (min_height, h);
    }

  /* The minimums from the preferences are a floor; per-window WM hints
   * can only raise them. */
  min_width = MAX (min_width, tiler->config->min_width);
  min_height = MAX (min_height, tiler->config->min_height);
  tileflip_config_sanitize (tiler->config);

  /* Cache the bottleneck: interactive reconciliation clamps with it. */
  tiler->min_width = min_width;
  tiler->min_height = min_height;

  rects = g_new (TileflipRect, candidates->len);

  if (!compute_current_layout (tiler, candidates->len, min_width, min_height,
                               rects))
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
    g_array_set_size (tiler->current->saved, 0);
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

        g_array_append_val (tiler->current->saved, saved);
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

      set_visible_geometry (wnck_window,
                            g_array_index (candidates, gulong, i),
                            &rects[i]);
    }

  XFlush (xdisplay);

  /* The live layout model, and the interactive supervision. */
  g_array_set_size (tiler->current->placed, 0);
  for (i = 0; i < candidates->len; i++)
    {
      PlacedWindow placed;

      placed.xid = g_array_index (candidates, gulong, i);
      placed.rect = rects[i];
      placed.frame_ext[0] = G_MININT; /* unset: the first reconcile fills it */
      g_array_append_val (tiler->current->placed, placed);
    }

  tiler->current->tiled = TRUE;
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

  /* Bind to the workspace we are on: THAT workspace is the one whose
   * tiling gets disabled, leaving the others untouched. */
  {
    WnckScreen    *screen = tileflip_window_list_get_screen (tiler->list);
    WnckWorkspace *active;

    wnck_screen_force_update (screen);
    active = wnck_screen_get_active_workspace (screen);

    if (active != NULL)
      workspace_state_get (tiler, wnck_workspace_get_number (active));
  }

  /* Restoring when not tiled is a no-op, not an error. */
  if (tiler->current == NULL || !tiler->current->tiled)
    return TRUE;

  xdisplay = gdk_x11_get_default_xdisplay ();

  stop_monitoring (tiler);

  for (i = 0; i < tiler->current->saved->len; i++)
    {
      const SavedWindow *saved = &g_array_index (tiler->current->saved, SavedWindow, i);
      WnckWindow         *wnck_window;

      /* Windows closed while tiled are gone; skip them. */
      wnck_window = tileflip_window_list_find_wnck (tiler->list, saved->xid);
      if (wnck_window == NULL)
        continue;

      /* A window the user maximized while tiled is still maximized now;
      * the geometry request below would be a silent no-op on it.
      * Unmaximize first so the original floating geometry sticks. */
      if (!saved->was_maximized && wnck_window_is_maximized (wnck_window))
        wnck_window_unmaximize (wnck_window);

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

  /*
   * Give the keyboard focus back to the window the user was working in
   * when tiling was activated. A real server timestamp avoids the
   * focus-stealing prevention ignoring the request, and a window that
   * left for another workspace meanwhile is left alone — activating it
   * would pull the user away from the desktop they are restoring.
   */
  if (tiler->current->focus_xid != 0)
    {
      WnckWindow *focused = tileflip_window_list_find_wnck (tiler->list,
                                                            tiler->current->focus_xid);

      if (focused != NULL)
        {
          WnckWorkspace *ws = wnck_window_get_workspace (focused);

          if (ws != NULL
              && wnck_workspace_get_number (ws) == tiler->current->number)
            wnck_window_activate (
                focused,
                gdk_x11_get_server_time (gdk_get_default_root_window ()));
        }

      tiler->current->focus_xid = 0;
    }

  /*
   * Keep the placed model (the tiled layout) so the next tile() can
   * restore the exact same arrangement — manual adjustments included.
   * Only the originals and the pending applies are dropped.
   */
  g_array_set_size (tiler->current->saved, 0);
  g_array_set_size (tiler->pending, 0);
  tiler->current->tiled = FALSE;

  return TRUE;
}

/* Also drop the live model, in case we were tiled. */
void
tileflip_tiler_free (TileflipTiler *tiler)
{
  if (tiler == NULL)
    return;

  stop_monitoring (tiler);

  tileflip_config_free (tiler->config);
  g_hash_table_destroy (tiler->workspaces);
  g_array_unref (tiler->pending);
  g_free (tiler);
}

gboolean
tileflip_tiler_is_tiled (const TileflipTiler *tiler)
{
  g_return_val_if_fail (tiler != NULL, FALSE);

  if (tiler->current == NULL)
    return FALSE;

  return tiler->current->tiled;
}

gint
tileflip_tiler_workspace (const TileflipTiler *tiler)
{
  g_return_val_if_fail (tiler != NULL, -1);

  if (tiler->current == NULL)
    return -1;

  return tiler->current->number;
}

gboolean
tileflip_tiler_workspace_tiled (const TileflipTiler *tiler,
                               gint                workspace)
{
  TileflipWorkspaceState *state;

  g_return_val_if_fail (tiler != NULL, FALSE);

  if (workspace < 0)
    return FALSE;

  state = g_hash_table_lookup (tiler->workspaces,
                              GINT_TO_POINTER (workspace));

  return state != NULL && state->tiled;
}

guint
tileflip_tiler_n_saved (const TileflipTiler *tiler)
{
  g_return_val_if_fail (tiler != NULL, 0);

  return tiler->current->saved->len;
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

  return tiler->current->placed->len;
}

const TileflipRect *
tileflip_tiler_get_placed (const TileflipTiler *tiler,
                           guint                index,
                           gulong              *out_xid)
{
  const PlacedWindow *placed;

  g_return_val_if_fail (tiler != NULL, NULL);

  if (index >= tiler->current->placed->len)
    return NULL;

  placed = &g_array_index (tiler->current->placed, PlacedWindow, index);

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

  if (!tiler->current->tiled)
    {
      g_string_append (dump, "mode: not tiled\n");
      return g_string_free (dump, FALSE);
    }

  g_string_append_printf (dump, "mode: tiled, %ux%u grid, %u saved\n",
                          tiler->layout.cols, tiler->layout.rows,
                          tiler->current->saved->len);

  for (i = 0; i < tiler->current->saved->len; i++)
    {
      const SavedWindow *saved = &g_array_index (tiler->current->saved, SavedWindow, i);
      gchar             *rect = tileflip_rect_to_string (&saved->rect);

      g_string_append_printf (dump, "  saved 0x%lx %s%s\n",
                              saved->xid, rect,
                              saved->was_maximized ? " (was maximized)" : "");
      g_free (rect);
    }

  for (i = 0; i < tiler->current->placed->len; i++)
    {
      const PlacedWindow *placed = &g_array_index (tiler->current->placed, PlacedWindow, i);
      gchar              *rect = tileflip_rect_to_string (&placed->rect);

      g_string_append_printf (dump, "  tiled 0x%lx %s\n", placed->xid, rect);
      g_free (rect);
    }

  return g_string_free (dump, FALSE);
}
