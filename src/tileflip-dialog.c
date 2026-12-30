/*
 * tileflip-dialog.c
 *
 * The GTK 3 preferences dialog for TileFlip. Instant apply — the XFCE
 * panel plugin convention. The dialog is deliberately compact: every
 * control changes behaviour the user can feel. Advanced knobs that the
 * overwhelming majority of users never need (minimum window dimensions,
 * for instance) stay in xfconf but not in the UI.
 *
 * Copyright (c) 2026 The TileFlip authors
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <gtk/gtk.h>
#include <libxfce4panel/libxfce4panel.h>
#include <xfconf/xfconf.h>
#include <glib/gi18n-lib.h>

#include "tileflip-config.h"
#include "tileflip-dialog.h"
#include "tileflip-prefs.h"

#include <string.h>

/*
 * GPtrArray free func for GValue* entries: g_value_unset() alone clears the
 * contents but leaves the struct itself allocated — free both.
 */
static void
value_free (gpointer data)
{
  GValue *value = data;

  g_value_unset (value);
  g_free (value);
}

/* ---------- the dialog ---------- */

typedef struct
{
  XfconfChannel *channel;
  gint          workspace;   /* the workspace the arrangement edits, or -1 */
  GtkWidget    *strategy;
  GtkWidget    *orientation;
  GtkWidget    *gap;
  GtkWidget    *auto_integrate;
  GtkWidget    *maximized;
  GtkWidget    *shortcut;
  GtkWidget    *excluded;
} GeneralPage;

/*
 * The arrangement-type combo is a flat list the user understands; its
 * order is independent from the #TileflipLayoutStrategy enum values (the
 * internal "automatic" baseline is deliberately not offered here). The
 * direction is a SEPARATE setting (the orientation combo below), never
 * mixed into this one.
 */
static const TileflipLayoutStrategy strategy_order[] = {
  TILEFLIP_LAYOUT_SPLIT,         /* Equal split */
  TILEFLIP_LAYOUT_MASTER_STACK,  /* Master + stack */
  TILEFLIP_LAYOUT_GRID           /* Grid */
};

static gint
strategy_to_position (TileflipLayoutStrategy strategy)
{
  gsize i;

  for (i = 0; i < G_N_ELEMENTS (strategy_order); i++)
    if (strategy_order[i] == strategy)
      return (gint) i;

  return 0; /* unknown / internal ADAPTIVE: show the first entry */
}

/* The direction only steers the split and the master side; a balanced
 * grid has no orientation, so the control is greyed out for it. */
static gboolean
orientation_applies (TileflipLayoutStrategy strategy)
{
  return strategy != TILEFLIP_LAYOUT_GRID;
}

/* Both the arrangement type and the direction are per-workspace: stored
 * under the workspace the user is on, or under /general with no workspace. */
static void
set_arrangement_prop (GeneralPage *page,
                      const gchar *leaf,
                      gint         value)
{
  const gchar *prop = page->workspace >= 0
      ? tileflip_workspace_prop_name (page->workspace, leaf)
      : tileflip_config_prop_name (leaf);

  xfconf_channel_set_int (page->channel, prop, value);
}

static void
strategy_changed (GtkComboBox *combo,
                   GeneralPage *page)
{
  gint position = gtk_combo_box_get_active (combo);

  if (position < 0 || position >= (gint) G_N_ELEMENTS (strategy_order))
    return;

  set_arrangement_prop (page, "layout", strategy_order[position]);

  /* The direction is meaningless for a grid: grey it out there. */
  if (page->orientation != NULL)
    gtk_widget_set_sensitive (page->orientation,
                              orientation_applies (strategy_order[position]));
}

/* The orientation combo: position 0 horizontal, 1 vertical (matching the
 * #TileflipOrientation enum order). */
static void
orientation_changed (GtkComboBox *combo,
                     GeneralPage *page)
{
  gint position = gtk_combo_box_get_active (combo);

  if (position < 0 || position > 1)
    return;

  set_arrangement_prop (page, "orientation", position);
}

static void
spin_changed (GtkSpinButton *spin,
              GeneralPage  *page)
{
  const gchar *prop = g_object_get_data (G_OBJECT (spin), "prop");

  xfconf_channel_set_int (page->channel, prop,
                          gtk_spin_button_get_value_as_int (spin));
}

static void
switch_changed (GtkSwitch    *sw,
                GParamSpec   *pspec,
                GeneralPage  *page)
{
  (void) pspec;

  {
    const gchar *prop = g_object_get_data (G_OBJECT (sw), "prop");

    xfconf_channel_set_bool (page->channel, prop,
                             gtk_switch_get_active (sw));
  }
}

static void
maximized_changed (GtkComboBox *combo,
                   GeneralPage *page)
{
  xfconf_channel_set_int (page->channel,
                          tileflip_config_prop_name ("maximized-policy"),
                          gtk_combo_box_get_active (combo));
}

static void
shortcut_changed (GtkEntry    *entry,
                   GeneralPage *page)
{
  const gchar *accel = gtk_entry_get_text (entry);

  if (accel[0] == '\0')
    {
      xfconf_channel_reset_property (page->channel,
                                     tileflip_config_prop_name ("shortcut"),
                                     FALSE);
      return;
    }

  {
    guint           keysym = 0;
    GdkModifierType mods = 0;

    gtk_accelerator_parse (accel, &keysym, &mods);

    if (keysym != 0)
      xfconf_channel_set_string (page->channel,
                                 tileflip_config_prop_name ("shortcut"),
                                 accel);
  }
}

static void
excluded_changed (GtkEntry    *entry,
                   GeneralPage *page)
{
  const gchar *text = gtk_entry_get_text (entry);
  gchar **parts = g_strsplit (text, ",", -1);
  GPtrArray *classes = g_ptr_array_new_with_free_func (value_free);
  gchar **klass;

  for (klass = parts; *klass != NULL; klass++)
    {
      gchar *trimmed = g_strstrip (*klass);
      GValue *value;

      if (trimmed[0] == '\0')
        continue;

      value = g_new0 (GValue, 1);
      g_value_init (value, G_TYPE_STRING);
      g_value_set_string (value, trimmed);
      g_ptr_array_add (classes, value);
    }

  xfconf_channel_set_arrayv (
      page->channel, tileflip_config_prop_name ("excluded-classes"), classes);

  g_ptr_array_unref (classes);
  g_strfreev (parts);
}

/* A bold section header, for visual grouping. */
static GtkWidget *
section_header (const gchar *text)
{
  GtkWidget *label = gtk_label_new (NULL);
  gchar     *markup = g_strdup_printf ("<b>%s</b>", text);

  gtk_label_set_markup (GTK_LABEL (label), markup);
  gtk_widget_set_halign (label, GTK_ALIGN_START);
  gtk_widget_set_margin_top (label, 12);
  g_free (markup);

  return label;
}

/* A labelled control row. */
static void
labelled_row (GtkGrid      *grid,
              gint          row,
              const gchar  *text,
              GtkWidget    *control)
{
  GtkWidget *label = gtk_label_new (text);

  gtk_label_set_xalign (GTK_LABEL (label), 0.0);
  gtk_widget_set_halign (label, GTK_ALIGN_START);
  gtk_grid_attach (grid, label, 0, row, 1, 1);
  gtk_widget_set_hexpand (control, TRUE);
  gtk_grid_attach (grid, control, 1, row, 1, 1);
}

static GtkWidget *
build_general_page (XfconfChannel *channel,
                    TileflipConfig *config,
                    gint            workspace)
{
  GeneralPage *page = g_new0 (GeneralPage, 1);
  GtkWidget *box = gtk_box_new (GTK_ORIENTATION_VERTICAL, 0);
  GtkWidget *grid = gtk_grid_new ();
  TileflipLayoutStrategy shown_strategy = config->strategy;
  TileflipOrientation    shown_orientation = config->orientation;
  gint row = 0;

  page->channel = channel;
  page->workspace = workspace;

  /* The page is the user_data of every handler below and outlives them all
   * (children dispose — disconnecting — before the box finalizes): tie its
   * lifetime to the box so closing the preferences dialog does not leak
   * it. */
  g_object_set_data_full (G_OBJECT (box), "tileflip-page", page, g_free);

  gtk_grid_set_row_spacing (GTK_GRID (grid), 6);
  gtk_grid_set_column_spacing (GTK_GRID (grid), 12);
  gtk_container_set_border_width (GTK_CONTAINER (grid), 12);
  gtk_box_pack_start (GTK_BOX (box), grid, FALSE, TRUE, 0);

  /* ---- Layout ---- */
  gtk_grid_attach (GTK_GRID (grid), section_header (_("Layout")),
                   0, row++, 2, 1);

  /* The arrangement reflects the workspace the user is on: its own
   * settings when known, the general defaults otherwise. The arrangement
   * TYPE and its DIRECTION are two independent controls. */
  if (workspace >= 0)
    {
      TileflipWorkspaceConfig *ws =
          tileflip_prefs_load_workspace (channel, workspace);

      shown_strategy = tileflip_workspace_strategy (config, ws);
      shown_orientation = tileflip_workspace_orientation (config, ws);
      tileflip_workspace_config_free (ws);
    }

  /* Arrangement type: what the layout is. */
  page->strategy = gtk_combo_box_text_new ();
  gtk_combo_box_text_append_text (GTK_COMBO_BOX_TEXT (page->strategy),
                                  _("Equal split"));
  gtk_combo_box_text_append_text (GTK_COMBO_BOX_TEXT (page->strategy),
                                  _("Master + stack"));
  gtk_combo_box_text_append_text (GTK_COMBO_BOX_TEXT (page->strategy),
                                  _("Grid"));
  gtk_combo_box_set_active (GTK_COMBO_BOX (page->strategy),
                            strategy_to_position (shown_strategy));
  g_signal_connect (page->strategy, "changed",
                    G_CALLBACK (strategy_changed), page);
  labelled_row (GTK_GRID (grid), row++,
                workspace >= 0 ? _("Arrangement (this workspace)")
                               : _("Arrangement"),
                page->strategy);

  /* Direction: a separate setting from the arrangement type. */
  page->orientation = gtk_combo_box_text_new ();
  gtk_combo_box_text_append_text (GTK_COMBO_BOX_TEXT (page->orientation),
                                  _("Horizontal (side by side)"));
  gtk_combo_box_text_append_text (GTK_COMBO_BOX_TEXT (page->orientation),
                                  _("Vertical (stacked)"));
  gtk_combo_box_set_active (GTK_COMBO_BOX (page->orientation),
                            shown_orientation == TILEFLIP_ORIENTATION_VERTICAL
                              ? 1 : 0);
  gtk_widget_set_tooltip_text (page->orientation,
      _("The direction the windows run: it sets the split direction and the "
        "master side. The grid ignores it."));
  /* Greyed out when the current arrangement is a grid (no direction). */
  gtk_widget_set_sensitive (page->orientation,
                            orientation_applies (shown_strategy));
  g_signal_connect (page->orientation, "changed",
                    G_CALLBACK (orientation_changed), page);
  labelled_row (GTK_GRID (grid), row++, _("Direction"), page->orientation);

  page->gap = gtk_spin_button_new_with_range (0, 200, 1);
  gtk_spin_button_set_value (GTK_SPIN_BUTTON (page->gap), config->gap);
  g_object_set_data_full (G_OBJECT (page->gap), "prop",
                          g_strdup (tileflip_config_prop_name ("gap")), g_free);
  g_signal_connect (page->gap, "value-changed",
                    G_CALLBACK (spin_changed), page);
  labelled_row (GTK_GRID (grid), row++, _("Spacing (px)"), page->gap);

  /* ---- Behaviour ---- */
  gtk_grid_attach (GTK_GRID (grid), section_header (_("Behaviour")),
                   0, row++, 2, 1);

  page->auto_integrate = gtk_switch_new ();
  gtk_switch_set_active (GTK_SWITCH (page->auto_integrate),
                        config->auto_integrate);
  g_object_set_data_full (G_OBJECT (page->auto_integrate), "prop",
                          g_strdup (tileflip_config_prop_name ("auto-integrate")), g_free);
  g_signal_connect (page->auto_integrate, "notify::active",
                    G_CALLBACK (switch_changed), page);
  labelled_row (GTK_GRID (grid), row++,
                _("Tile new windows automatically"),
                page->auto_integrate);

  page->maximized = gtk_combo_box_text_new ();
  gtk_combo_box_text_append_text (GTK_COMBO_BOX_TEXT (page->maximized),
                                  _("Leave untiled"));
  gtk_combo_box_text_append_text (GTK_COMBO_BOX_TEXT (page->maximized),
                                  _("Tile them too"));
  gtk_combo_box_set_active (GTK_COMBO_BOX (page->maximized),
                            config->maximized_policy);
  g_signal_connect (page->maximized, "changed",
                    G_CALLBACK (maximized_changed), page);
  labelled_row (GTK_GRID (grid), row++, _("Maximized windows"), page->maximized);

  /* ---- Applications ---- */
  gtk_grid_attach (GTK_GRID (grid), section_header (_("Applications")),
                   0, row++, 2, 1);

  page->excluded = gtk_entry_new ();
  gtk_entry_set_placeholder_text (GTK_ENTRY (page->excluded),
                                  _("e.g. Gimp, Steam"));
  gtk_widget_set_tooltip_text (page->excluded,
      _("Windows of these applications are never tiled. Enter the application "
        "name (case doesn't matter), separated by commas. Example: gimp, steam"));
  {
    GString *text = g_string_new ("");
    guint    i;

    for (i = 0; i < config->excluded_classes->len; i++)
      {
        if (i > 0)
          g_string_append (text, ", ");
        g_string_append (text, g_ptr_array_index (config->excluded_classes, i));
      }

    gtk_entry_set_text (GTK_ENTRY (page->excluded), text->str);
    g_string_free (text, TRUE);
  }
  g_signal_connect (page->excluded, "changed",
                    G_CALLBACK (excluded_changed), page);
  labelled_row (GTK_GRID (grid), row++, _("Never tile"), page->excluded);

  /* ---- Shortcut ---- */
  gtk_grid_attach (GTK_GRID (grid), section_header (_("Shortcut")),
                   0, row++, 2, 1);

  page->shortcut = gtk_entry_new ();
  gtk_entry_set_placeholder_text (GTK_ENTRY (page->shortcut),
                                   "<Control><Alt>t");
  gtk_widget_set_tooltip_text (page->shortcut,
      _("Global keyboard shortcut to toggle tiling, e.g. \"<Control><Alt>t\". "
        "Leave empty to disable."));
  if (config->shortcut != NULL)
    gtk_entry_set_text (GTK_ENTRY (page->shortcut), config->shortcut);
  g_signal_connect (page->shortcut, "changed",
                    G_CALLBACK (shortcut_changed), page);
  labelled_row (GTK_GRID (grid), row++, _("Toggle shortcut"), page->shortcut);

  gtk_widget_show_all (box);
  return box;
}

/* Builds the preferences dialog. Instant apply: no OK/Cancel, no tabs —
 * a single compact page. @workspace is the workspace the arrangement
 * edits (so each workspace keeps its own orientation), or -1 to edit the
 * general default. */
GtkWidget *
tileflip_dialog_new (gpointer        panel_plugin,
                     gpointer        channel,
                     TileflipConfig *config,
                     gint            workspace)
{
  (void) panel_plugin;

  GtkWidget *dialog = gtk_dialog_new_with_buttons (_("TileFlip Preferences"),
                                                      NULL,
                                                      GTK_DIALOG_DESTROY_WITH_PARENT,
                                                      _("_Close"),
                                                      GTK_RESPONSE_CLOSE,
                                                      NULL);

  gtk_box_pack_start (GTK_BOX (gtk_dialog_get_content_area (GTK_DIALOG (dialog))),
                      build_general_page (channel, config, workspace),
                      TRUE, TRUE, 0);

  /* Close button dismisses the dialog (settings are already applied). */
  g_signal_connect (dialog, "response",
                    G_CALLBACK (gtk_widget_destroy), NULL);

  return dialog;
}
