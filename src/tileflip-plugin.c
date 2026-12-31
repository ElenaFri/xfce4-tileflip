/*
 * tileflip-plugin.c
 *
 * The XFCE panel plugin layer for TileFlip: a compact toggle button in the
 * panel, driven by the #TileflipState model, plus the preferences dialog
 * (tileflip-dialog.c) persisted through the plugin's own xfconf channel.
 *
 * Copyright (c) 2026 The TileFlip authors
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <gtk/gtk.h>
#include <libxfce4panel/libxfce4panel.h>
#include <xfconf/xfconf.h>
#include <glib/gi18n-lib.h>
#include <X11/Xlib.h>
#include <gdk/gdkx.h>

#define WNCK_I_KNOW_THIS_IS_UNSTABLE
#include <libwnck/libwnck.h>

#include "tileflip-state.h"
#include "tileflip-config.h"
#include "tileflip-dialog.h"
#include "tileflip-prefs.h"
#include "tileflip-tiler.h"
#include "tileflip-window-list.h"
#include "tileflip-window-list-private.h"

#define TILEFLIP_SHORTCUT_PROP "shortcut"

/**
 * TileflipPlugin:
 *
 * Per-instance runtime data, owned by the panel plugin and freed on
 * "free-data".
 */
typedef struct _TileflipPlugin
{
  XfcePanelPlugin    *panel_plugin;
  GtkWidget          *button;   /* GtkToggleButton */
  GtkWidget          *image;    /* GtkImage shown inside @button */
  TileflipState      *state;
  TileflipWindowList *windows;  /* created lazily on first activation */
  TileflipTiler      *tiler;

  /* Preferences (persisted in the plugin's xfconf channel). */
  XfconfChannel      *channel;
  TileflipConfig     *config;

  /* Per-workspace state: the button reflects the workspace it was
   * activated on, not a global position. */
  gint                active_workspace;  /* -1 = unknown yet */

  /* Global keyboard shortcut, grabbed on the root window. */
  guint               key_code;
  GdkModifierType     key_mods;
  GdkFilterReturn   (*key_filter) (GdkXEvent *xevent,
                                   GdkEvent  *event,
                                   gpointer   user_data);
} TileflipPlugin;

/* Forward declarations. */
static void     tileflip_plugin_construct    (XfcePanelPlugin *panel_plugin);
static void     tileflip_plugin_update_appearance (TileflipPlugin *tileflip);
static void     tileflip_plugin_toggled      (GtkToggleButton *button,
                                              TileflipPlugin  *tileflip);
static gboolean tileflip_plugin_size_changed (XfcePanelPlugin *panel_plugin,
                                              gint             size,
                                              TileflipPlugin  *tileflip);
static void     tileflip_plugin_free         (XfcePanelPlugin *panel_plugin,
                                              TileflipPlugin  *tileflip);
static void     tileflip_plugin_configure    (XfcePanelPlugin *panel_plugin,
                                              TileflipPlugin  *tileflip);

/*
 * Register the plugin with the panel. This expands to the module entry points
 * (xfce_panel_module_construct, ...) that the panel's module loader expects.
 */
XFCE_PANEL_PLUGIN_REGISTER (tileflip_plugin_construct)

/* ---------- keyboard shortcut ---------- */

/* (Re)grabs the configured accelerator, releasing any previous grab. */
static void
tileflip_plugin_grab_shortcut (TileflipPlugin *tileflip)
{
  Display *xdisplay = gdk_x11_get_default_xdisplay ();
  Window    root = DefaultRootWindow (xdisplay);

  /* Release any previous grab. */
  if (tileflip->key_code != 0)
    {
      gdk_x11_display_error_trap_push (gdk_display_get_default ()) ;
      XUngrabKey (xdisplay, tileflip->key_code,
                  tileflip->key_mods | gtk_accelerator_get_default_mod_mask (),
                  root);
      XFlush (xdisplay);
      gdk_x11_display_error_trap_pop_ignored (gdk_display_get_default ()) ;
      tileflip->key_code = 0;
    }

  if (tileflip->config->shortcut == NULL
      || tileflip->config->shortcut[0] == '\0')
    return;

  {
    guint           keysym = 0;
    GdkModifierType mods = 0;

    gtk_accelerator_parse (tileflip->config->shortcut, &keysym, &mods);

    if (keysym == 0)
      return;

    tileflip->key_code = XKeysymToKeycode (xdisplay, keysym);
    tileflip->key_mods = mods;

    gdk_x11_display_error_trap_push (gdk_display_get_default ()) ;
    XGrabKey (xdisplay, tileflip->key_code,
              mods | gtk_accelerator_get_default_mod_mask (),
              root, False, GrabModeAsync, GrabModeAsync);
    XFlush (xdisplay);
    gdk_x11_display_error_trap_pop_ignored (gdk_display_get_default ()) ;
  }
}

/* Root event filter: fires the toggle when the grab matches. */
static GdkFilterReturn
tileflip_plugin_key_filter (GdkXEvent *xevent,
                            GdkEvent  *event,
                            gpointer   user_data)
{
  TileflipPlugin *tileflip = user_data;
  XEvent         *xev = (XEvent *) xevent;

  (void) event;

  if (xev->type != KeyPress)
    return GDK_FILTER_CONTINUE;

  if (xev->xkey.keycode == tileflip->key_code
      && (xev->xkey.state & gtk_accelerator_get_default_mod_mask ())
           == (tileflip->key_mods
               & gtk_accelerator_get_default_mod_mask ()))
    {
      gtk_toggle_button_set_active (
          GTK_TOGGLE_BUTTON (tileflip->button),
          !gtk_toggle_button_get_active (GTK_TOGGLE_BUTTON (tileflip->button)));
      return GDK_FILTER_REMOVE;
    }

  return GDK_FILTER_CONTINUE;
}

/* ---------- preferences application ---------- */

/* Applies the preferences that take effect immediately:
 *  - the keyboard shortcut grab,
 *  - the engine policies (exclusions, window handling),
 * Visual preferences (layout, gap, margin) apply on the next activation:
 * changing them while tiled must not rearrange windows. */
static void
tileflip_plugin_apply_config (TileflipPlugin *tileflip)
{
  tileflip_plugin_grab_shortcut (tileflip);

  if (tileflip->tiler != NULL)
    tileflip_tiler_set_config (tileflip->tiler, tileflip->config);
}

/*
 * Builds the effective engine config for the workspace the user is on:
 * the global preferences, but with the per-workspace arrangement (both
 * its type and its direction) so each workspace can tile independently.
 * Applied right before tiling that workspace.
 */
static void
tileflip_plugin_apply_workspace_strategy (TileflipPlugin *tileflip)
{
  TileflipWorkspaceConfig *workspace;
  TileflipConfig          *effective;

  if (tileflip->tiler == NULL || tileflip->active_workspace < 0)
    return;

  workspace = tileflip_prefs_load_workspace (tileflip->channel,
                                             tileflip->active_workspace);
  effective = tileflip_config_copy (tileflip->config);
  effective->strategy = tileflip_workspace_strategy (tileflip->config,
                                                     workspace);
  effective->orientation = tileflip_workspace_orientation (tileflip->config,
                                                           workspace);

  tileflip_tiler_set_config (tileflip->tiler, effective);

  tileflip_config_free (effective);
  tileflip_workspace_config_free (workspace);
}

/* Reacts to any change of the preferences in xfconf (the dialog, another
 * instance, or xfconf-query from a terminal). */
static void
tileflip_plugin_channel_changed (XfconfChannel *channel,
                                 const gchar   *property,
                                 const GValue  *value,
                                 TileflipPlugin *tileflip)
{
  (void) channel;
  (void) property;
  (void) value;

  /* The full reload is cheap and idempotent. */
  tileflip_prefs_load_config (tileflip->channel, tileflip->config);
  tileflip_plugin_apply_config (tileflip);
}

/* ---------- per-workspace gating ---------- */

/*
 * Whether the toggle is allowed on the workspace the user is on: a
 * workspace with tiling disabled in the preferences refuses to be tiled,
 * which keeps the reserved workspace's saved originals safe.
 */
static gboolean
tileflip_plugin_workspace_allows_tiling (TileflipPlugin *tileflip)
{
  TileflipWorkspaceConfig *workspace;
  gboolean                 enabled;

  if (tileflip->active_workspace < 0)
    return FALSE;

  workspace = tileflip_prefs_load_workspace (tileflip->channel,
                                              tileflip->active_workspace);
  enabled = workspace->enabled;
  tileflip_workspace_config_free (workspace);

  return enabled;
}

/* The workspace the user is currently on, refreshed from the window
 * manager. -1 when it cannot be determined yet. */
static gint
tileflip_plugin_current_workspace (TileflipPlugin *tileflip)
{
  /* Lazy creation: reading the active workspace needs the discovery. */
  if (tileflip->windows == NULL)
    {
      tileflip->windows = tileflip_window_list_new ();
      tileflip->tiler = tileflip_tiler_new (tileflip->windows);
      tileflip_tiler_set_config (tileflip->tiler, tileflip->config);
    }

  {
    WnckScreen    *screen = tileflip_window_list_get_screen (tileflip->windows);
    WnckWorkspace *active = wnck_screen_get_active_workspace (screen);

    return active != NULL ? wnck_workspace_get_number (active) : -1;
  }
}

/*
 * Syncs the button with the workspace the user is on: pressed when the
 * tiling is active on THIS workspace, released otherwise. The engine's
 * per-workspace state is consulted directly — the button always reflects
 * the workspace the user is currently viewing, whatever the engine's
 * internal binding is.
 */
static void
tileflip_plugin_sync_button (TileflipPlugin *tileflip)
{
  gboolean is_tiled_here;

  tileflip->active_workspace = tileflip_plugin_current_workspace (tileflip);

  is_tiled_here = tileflip->tiler != NULL
                    && tileflip_tiler_workspace_tiled (tileflip->tiler,
                                                     tileflip->active_workspace);

  /* gtk_toggle_button_set_active fires "toggled"; block it — this is a
   * visual refresh, not a user action. */
  g_signal_handlers_block_by_func (tileflip->button,
                                    G_CALLBACK (tileflip_plugin_toggled),
                                    tileflip);
  gtk_toggle_button_set_active (GTK_TOGGLE_BUTTON (tileflip->button),
                                is_tiled_here);
  g_signal_handlers_unblock_by_func (tileflip->button,
                                      G_CALLBACK (tileflip_plugin_toggled),
                                      tileflip);

  tileflip_state_set_mode (
      tileflip->state,
      is_tiled_here ? TILEFLIP_MODE_TILING : TILEFLIP_MODE_NORMAL);
  tileflip_plugin_update_appearance (tileflip);
}

/* wnck fires this on every workspace switch. */
static void
tileflip_plugin_workspace_changed (WnckScreen    *screen,
                                   WnckWorkspace *previously_active_space,
                                   TileflipPlugin *tileflip)
{
  (void) screen;
  (void) previously_active_space;

  /* Never touch the layout: the tiling stays on the workspace it was
   * activated on; the button only *reflects* where we are. */
  tileflip_plugin_sync_button (tileflip);
}

/* ---------- toggle & lifecycle ---------- */

/* Refresh the icon and tooltip from the current mode. */
static void
tileflip_plugin_update_appearance (TileflipPlugin *tileflip)
{
  TileflipMode mode = tileflip_state_get_mode (tileflip->state);
  gchar       *tooltip;

  gtk_image_set_from_icon_name (GTK_IMAGE (tileflip->image),
                                tileflip_mode_icon_name (mode),
                                GTK_ICON_SIZE_BUTTON);

  tooltip = tileflip_mode_tooltip (mode);
  gtk_widget_set_tooltip_text (tileflip->button, tooltip);
  g_free (tooltip);
}

/*
 * Refuses an activation: the button springs back out, the state returns to
 * normal (the icon follows), and the tooltip explains why. @reason is
 * already translated by the caller.
 */
static void
tileflip_plugin_refuse_tiling (TileflipPlugin *tileflip,
                                const gchar    *reason)
{
  /* gtk_toggle_button_set_active fires "toggled"; block it — this is a
   * correction, not a user action. */
  g_signal_handlers_block_by_func (tileflip->button,
                                    G_CALLBACK (tileflip_plugin_toggled),
                                    tileflip);
  gtk_toggle_button_set_active (GTK_TOGGLE_BUTTON (tileflip->button), FALSE);
  g_signal_handlers_unblock_by_func (tileflip->button,
                                    G_CALLBACK (tileflip_plugin_toggled),
                                    tileflip);

  tileflip_state_set_mode (tileflip->state, TILEFLIP_MODE_NORMAL);
  tileflip_plugin_update_appearance (tileflip);
  gtk_widget_set_tooltip_text (tileflip->button, reason);
}

/* The button was toggled (mouse or keyboard). Tiling is per-workspace:
 * the activation is refused on a workspace the preferences disabled, and
 * the engine's saved originals always belong to one workspace only. */
static void
tileflip_plugin_toggled (GtkToggleButton *button,
                         TileflipPlugin  *tileflip)
{
  TileflipMode mode = gtk_toggle_button_get_active (button)
                        ? TILEFLIP_MODE_TILING
                        : TILEFLIP_MODE_NORMAL;

  tileflip->active_workspace = tileflip_plugin_current_workspace (tileflip);

  if (mode == TILEFLIP_MODE_TILING)
    {
      GError *error = NULL;

      /* A workspace the user did not reserve refuses tiling: no risk of
       * overwriting the reserved workspace's saved originals. */
      if (!tileflip_plugin_workspace_allows_tiling (tileflip))
        {
          gchar *tooltip;

          tooltip = g_strdup_printf (
              _("TileFlip: tiling is disabled for workspace %d"),
              tileflip->active_workspace + 1);
          tileflip_plugin_refuse_tiling (tileflip, tooltip);
          g_free (tooltip);

          return;
        }

      /* The engine manages per-workspace state: activating here tiles
       * THIS workspace, leaving any previously tiled workspace untouched. */

      tileflip_state_set_mode (tileflip->state, TILEFLIP_MODE_TILING);
      tileflip_plugin_update_appearance (tileflip);

      /* This workspace's own arrangement (horizontal/vertical/...). */
      tileflip_plugin_apply_workspace_strategy (tileflip);

      if (!tileflip_tiler_tile (tileflip->tiler, &error))
        {
          /* The engine moved nothing — either no arrangement can respect
           * the windows' minimum sizes (their dimensions leave no feasible
           * layout), or the X session is not usable. The button must not
           * stay pressed claiming a tiling that did not happen: spring it
           * back and say why. */
          if (g_error_matches (error, TILEFLIP_TILER_ERROR,
                               TILEFLIP_TILER_ERROR_INFEASIBLE))
            tileflip_plugin_refuse_tiling (
                tileflip,
                _("TileFlip: no arrangement fits these windows' minimum sizes"));
          else
            tileflip_plugin_refuse_tiling (
                tileflip,
                _("TileFlip: tiling is not available right now"));

          g_warning ("TileFlip: tiling failed: %s", error->message);
          g_error_free (error);
        }
    }
  else
    {
      GError *error = NULL;

      tileflip_state_set_mode (tileflip->state, TILEFLIP_MODE_NORMAL);
      tileflip_plugin_update_appearance (tileflip);

      /* restore() binds to the active workspace: it only disables the
       * tiling of the workspace the user is on, leaving the others
       * untouched (a no-op when this workspace is not tiled). */
      if (tileflip->tiler != NULL
          && !tileflip_tiler_restore (tileflip->tiler, &error))
        {
          g_warning ("TileFlip: restore failed: %s", error->message);
          g_error_free (error);
        }
    }
}

/* Keep the button square and scale the icon with the panel. */
static gboolean
tileflip_plugin_size_changed (XfcePanelPlugin *panel_plugin,
                              gint             size,
                              TileflipPlugin  *tileflip)
{
  gint nrows = xfce_panel_plugin_get_nrows (panel_plugin);

  gtk_widget_set_size_request (GTK_WIDGET (panel_plugin),
                               size / nrows, size / nrows);

  gtk_image_set_pixel_size (GTK_IMAGE (tileflip->image),
                            xfce_panel_plugin_get_icon_size (panel_plugin));

  /* We handled the size, so the panel should not fall back to a default. */
  return TRUE;
}

/* The preferences dialog: closed when the plugin is removed. */
static void
tileflip_plugin_configure (XfcePanelPlugin *panel_plugin,
                           TileflipPlugin  *tileflip)
{
  GtkWidget *dialog;

  /* Refresh from xfconf: the dialog must reflect the persisted state,
   * not whatever in-memory copy might be stale. */
  if (tileflip->channel != NULL)
    tileflip_prefs_load_config (tileflip->channel, tileflip->config);

  /* The arrangement is per-workspace: the dialog edits the orientation of
   * the workspace the user is currently on. */
  tileflip->active_workspace = tileflip_plugin_current_workspace (tileflip);

  dialog = tileflip_dialog_new (panel_plugin, tileflip->channel,
                                tileflip->config, tileflip->active_workspace);

  g_signal_connect_swapped (dialog, "delete-event",
                            G_CALLBACK (gtk_widget_destroy), dialog);
  gtk_widget_show (dialog);
}

/* Release per-instance resources when the plugin is removed. */
static void
tileflip_plugin_free (XfcePanelPlugin *panel_plugin,
                      TileflipPlugin  *tileflip)
{
  Display *xdisplay;

  (void) panel_plugin;

  /* Leaving windows tiled behind would be rude: restore first. */
  if (tileflip->tiler != NULL)
    tileflip_tiler_restore (tileflip->tiler, NULL);

  /* Release the global key grab, then the root event filter: a filter left
   * behind would call back into freed memory on the next key press, and
   * the grab would keep consuming the shortcut forever. */
  xdisplay = gdk_x11_get_default_xdisplay ();

  if (tileflip->key_code != 0)
    {
      gdk_x11_display_error_trap_push (gdk_display_get_default ());
      XUngrabKey (xdisplay, tileflip->key_code,
                  tileflip->key_mods | gtk_accelerator_get_default_mod_mask (),
                  DefaultRootWindow (xdisplay));
      XFlush (xdisplay);
      gdk_x11_display_error_trap_pop_ignored (gdk_display_get_default ());
      tileflip->key_code = 0;
    }

  if (tileflip->key_filter != NULL)
    gdk_window_remove_filter (NULL, tileflip->key_filter, tileflip);

  tileflip_tiler_free (tileflip->tiler);
  tileflip_window_list_free (tileflip->windows);
  tileflip_state_free (tileflip->state);
  tileflip_config_free (tileflip->config);

  if (tileflip->channel != NULL)
    g_object_unref (tileflip->channel);

  /* Match the xfconf_init() in the constructor. */
  xfconf_shutdown ();

  g_free (tileflip);
}

/* Build the widget tree and wire everything together. */
static void
tileflip_plugin_construct (XfcePanelPlugin *panel_plugin)
{
  TileflipPlugin *tileflip = g_new0 (TileflipPlugin, 1);

  tileflip->panel_plugin = panel_plugin;
  tileflip->state        = tileflip_state_new ();

  /* Internationalization: bind the plugin's translation domain. */
  bindtextdomain (GETTEXT_PACKAGE, LOCALEDIR);
  bind_textdomain_codeset (GETTEXT_PACKAGE, "UTF-8");
  textdomain (GETTEXT_PACKAGE);

  /* Preferences: the plugin's own xfconf channel (native XFCE mechanism).
   * In an external plugin the channel lives in the wrapper process, where
   * libxfconf is not initialized yet: without xfconf_init() every read
   * returns the default and every write silently fails. */
  {
    GError *error = NULL;

    if (!xfconf_init (&error))
      {
        /* Degraded mode: no persistence, but the toggle keeps working. */
        g_warning ("TileFlip: xfconf initialization failed: %s",
                   error != NULL ? error->message : "unknown error");
        g_clear_error (&error);
      }
  }

  tileflip->channel = xfce_panel_plugin_xfconf_channel_new (panel_plugin);
  tileflip->config  = tileflip_config_new ();

  if (tileflip->channel != NULL)
    tileflip_prefs_load_config (tileflip->channel, tileflip->config);

  if (tileflip->channel != NULL)
    g_signal_connect (tileflip->channel, "property-changed",
                      G_CALLBACK (tileflip_plugin_channel_changed), tileflip);

  /* A panel-styled, borderless toggle button hosting a single icon. */
  tileflip->button = xfce_panel_create_toggle_button ();
  gtk_widget_set_name (tileflip->button, "tileflip-button");

  tileflip->image = gtk_image_new ();
  gtk_container_add (GTK_CONTAINER (tileflip->button), tileflip->image);
  gtk_container_add (GTK_CONTAINER (panel_plugin), tileflip->button);

  /* Behave like other single-icon plugins when the panel is deskbar/compact. */
  xfce_panel_plugin_set_small (panel_plugin, TRUE);

  /* Keep the right-click panel menu reachable from the button. */
  xfce_panel_plugin_add_action_widget (panel_plugin, tileflip->button);

  /* The context-menu entry for the preferences dialog. */
  xfce_panel_plugin_menu_show_configure (panel_plugin);
  g_signal_connect (panel_plugin, "configure-plugin",
                    G_CALLBACK (tileflip_plugin_configure), tileflip);

  g_signal_connect (tileflip->button, "toggled",
                    G_CALLBACK (tileflip_plugin_toggled), tileflip);
  g_signal_connect (panel_plugin, "size-changed",
                    G_CALLBACK (tileflip_plugin_size_changed), tileflip);
  g_signal_connect (panel_plugin, "free-data",
                    G_CALLBACK (tileflip_plugin_free), tileflip);

  /* Per-workspace state: the discovery layer is created eagerly to
   * observe the active workspace, and the button follows it. */
  tileflip->active_workspace = -1;
  tileflip->active_workspace = tileflip_plugin_current_workspace (tileflip);
  g_signal_connect (tileflip_window_list_get_screen (tileflip->windows),
                    "active-workspace-changed",
                    G_CALLBACK (tileflip_plugin_workspace_changed), tileflip);

  /* The global keyboard shortcut: grab on the root window. */
  tileflip->key_filter = tileflip_plugin_key_filter;
  gdk_window_add_filter (NULL, tileflip->key_filter, tileflip);
  tileflip_plugin_grab_shortcut (tileflip);

  /* Reflect the initial OFF state before the plugin is shown. */
  gtk_toggle_button_set_active (GTK_TOGGLE_BUTTON (tileflip->button),
                                tileflip_state_is_active (tileflip->state));
  tileflip_plugin_update_appearance (tileflip);

  gtk_widget_show_all (tileflip->button);
}
