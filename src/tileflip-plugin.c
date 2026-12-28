/*
 * tileflip-plugin.c
 *
 * The XFCE panel plugin layer for TileFlip. This is intentionally thin: it
 * creates a compact toggle button in the panel and keeps its icon and tooltip
 * in sync with the GTK-free #TileflipState model. No window management happens
 * here yet; this is the first-milestone skeleton.
 *
 * Copyright (c) 2026 The TileFlip authors
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <gtk/gtk.h>
#include <libxfce4panel/libxfce4panel.h>

#include "tileflip-state.h"
#include "tileflip-tiler.h"
#include "tileflip-window-list.h"

/**
 * TileflipPlugin:
 *
 * Per-instance runtime data, owned by the panel plugin and freed on
 * "free-data".
 */
typedef struct _TileflipPlugin
{
  XfcePanelPlugin   *panel_plugin;
  GtkWidget         *button; /* GtkToggleButton */
  GtkWidget         *image;  /* GtkImage shown inside @button */
  TileflipState     *state;
  TileflipWindowList *windows; /* created lazily on first activation */
  TileflipTiler     *tiler;
} TileflipPlugin;

/* Forward declarations. */
static void     tileflip_plugin_construct    (XfcePanelPlugin *panel_plugin);
static void     tileflip_plugin_toggled      (GtkToggleButton *button,
                                              TileflipPlugin  *tileflip);
static gboolean tileflip_plugin_size_changed (XfcePanelPlugin *panel_plugin,
                                              gint             size,
                                              TileflipPlugin  *tileflip);
static void     tileflip_plugin_free         (XfcePanelPlugin *panel_plugin,
                                              TileflipPlugin  *tileflip);

/*
 * Register the plugin with the panel. This expands to the module entry points
 * (xfce_panel_module_construct, ...) that the panel's module loader expects.
 */
XFCE_PANEL_PLUGIN_REGISTER (tileflip_plugin_construct)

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

/* The button was toggled (mouse or keyboard): sync the model, refresh visuals. */
static void
tileflip_plugin_toggled (GtkToggleButton *button,
                         TileflipPlugin  *tileflip)
{
  TileflipMode mode = gtk_toggle_button_get_active (button)
                        ? TILEFLIP_MODE_TILING
                        : TILEFLIP_MODE_NORMAL;

  tileflip_state_set_mode (tileflip->state, mode);
  tileflip_plugin_update_appearance (tileflip);

  /* Drive the tiling engine. */
  if (mode == TILEFLIP_MODE_TILING)
    {
      GError *error = NULL;

      /* Lazy creation: no window monitoring until the first activation. */
      if (tileflip->windows == NULL)
        {
          tileflip->windows = tileflip_window_list_new ();
          tileflip->tiler = tileflip_tiler_new (tileflip->windows);
        }

      if (!tileflip_tiler_tile (tileflip->tiler, &error))
        {
          g_warning ("TileFlip: tiling failed: %s", error->message);
          g_error_free (error);
        }
    }
  else if (tileflip->tiler != NULL)
    {
      GError *error = NULL;

      if (!tileflip_tiler_restore (tileflip->tiler, &error))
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

/* Release per-instance resources when the plugin is removed. */
static void
tileflip_plugin_free (XfcePanelPlugin *panel_plugin,
                      TileflipPlugin  *tileflip)
{
  (void) panel_plugin;

  /* Leaving windows tiled behind would be rude: restore first. */
  if (tileflip->tiler != NULL)
    tileflip_tiler_restore (tileflip->tiler, NULL);

  tileflip_tiler_free (tileflip->tiler);
  tileflip_window_list_free (tileflip->windows);
  tileflip_state_free (tileflip->state);
  g_free (tileflip);
}

/* Build the widget tree and wire everything together. */
static void
tileflip_plugin_construct (XfcePanelPlugin *panel_plugin)
{
  TileflipPlugin *tileflip = g_new0 (TileflipPlugin, 1);

  tileflip->panel_plugin = panel_plugin;
  tileflip->state        = tileflip_state_new ();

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

  g_signal_connect (tileflip->button, "toggled",
                    G_CALLBACK (tileflip_plugin_toggled), tileflip);
  g_signal_connect (panel_plugin, "size-changed",
                    G_CALLBACK (tileflip_plugin_size_changed), tileflip);
  g_signal_connect (panel_plugin, "free-data",
                    G_CALLBACK (tileflip_plugin_free), tileflip);

  /* Reflect the initial OFF state before the plugin is shown. */
  gtk_toggle_button_set_active (GTK_TOGGLE_BUTTON (tileflip->button),
                                tileflip_state_is_active (tileflip->state));
  tileflip_plugin_update_appearance (tileflip);

  gtk_widget_show_all (tileflip->button);
}
