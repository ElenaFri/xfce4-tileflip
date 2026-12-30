/*
 * tileflip-dialog.c
 *
 * The GTK 3 preferences dialog and the xfconf persistence for TileFlip.
 * Lives in the panel plugin layer: it reads and writes the plugin's own
 * xfconf channel (the native XFCE mechanism) and drives the pure
 * #TileflipConfig model. Instant apply, no OK/Cancel buttons — the XFCE
 * panel plugin convention.
 *
 * Property layout (under the plugin's property base):
 *   /general/layout            uint   #TileflipLayoutStrategy
 *   /general/gap               int    pixels between windows
 *   /general/margin            int    pixels around the workarea
 *   /general/min-width         int    floor, WM hints can raise it
 *   /general/min-height        int
 *   /general/auto-integrate    bool   tile windows opened while tiling
 *   /general/exclude-dialogs   bool   skip dialogs and transients
 *   /general/maximized-policy  uint   #TileflipMaximizedPolicy
 *   /general/minimized-policy  uint   #TileflipMinimizedPolicy
 *   /general/shortcut          string accelerator, e.g. "<Control><Alt>t"
 *   /general/excluded-classes  string[] WM_CLASS list
 *   /workspaces/<n>/enabled    bool   tiling on/off for workspace n
 *   /workspaces/<n>/layout      uint   override, 0 = follow general
 *
 * Copyright (c) 2026 The TileFlip authors
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <gtk/gtk.h>
#include <libxfce4panel/libxfce4panel.h>
#include <xfconf/xfconf.h>

#include "tileflip-config.h"
#include "tileflip-dialog.h"
#include "tileflip-prefs.h"

#include <string.h>

/* ---------- the dialog ---------- */

/* One "General" page of controls, compactly packed. */
typedef struct
{
  XfconfChannel *channel;
  TileflipConfig *config;
  GtkWidget    *grid;

  GtkWidget    *strategy;
  GtkWidget    *gap;
  GtkWidget    *margin;
  GtkWidget    *min_width;
  GtkWidget    *min_height;
  GtkWidget    *auto_integrate;
  GtkWidget    *exclude_dialogs;
  GtkWidget    *maximized;
  GtkWidget    *minimized;
  GtkWidget    *shortcut;
  GtkWidget    *excluded;
} GeneralPage;

/* A "Workspaces" page: one row per workspace. */
typedef struct
{
  XfconfChannel *channel;
  GtkWidget    *list_box;
  gint          n_workspaces;
} WorkspacePage;

static void
strategy_changed (GtkComboBox *combo,
                  GeneralPage *page)
{
  xfconf_channel_set_int (page->channel,
                          tileflip_config_prop_name ("layout"),
                          gtk_combo_box_get_active (combo));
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
switch_changed (GtkSwitch *sw,
                GParamSpec *pspec,
                GeneralPage *page)
{
  (void) pspec;
  const gchar *prop = g_object_get_data (G_OBJECT (sw), "prop");

  xfconf_channel_set_bool (page->channel, prop,
                           gtk_switch_get_active (sw));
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
minimized_changed (GtkComboBox *combo,
                   GeneralPage *page)
{
  xfconf_channel_set_int (page->channel,
                          tileflip_config_prop_name ("minimized-policy"),
                          gtk_combo_box_get_active (combo));
}

static void
shortcut_changed (GtkEntry *entry,
                  GeneralPage *page)
{
  const gchar *accel = gtk_entry_get_text (entry);

  /* Validate: empty clears, anything else must parse as an accelerator. */
  if (accel[0] == '\0')
    {
      xfconf_channel_reset_property (page->channel,
                                     tileflip_config_prop_name ("shortcut"),
                                     FALSE);
      return;
    }

  {
    guint keysym = 0;
    GdkModifierType mods = 0;

    gtk_accelerator_parse (accel, &keysym, &mods);

    if (keysym != 0)
      xfconf_channel_set_string (page->channel,
                                 tileflip_config_prop_name ("shortcut"),
                                 accel);
  }
}

static void
excluded_changed (GtkEntry *entry,
                  GeneralPage *page)
{
  const gchar *text = gtk_entry_get_text (entry);
  gchar **parts = g_strsplit (text, ",", -1);
  GPtrArray *classes = g_ptr_array_new_with_free_func ((GDestroyNotify) g_value_unset);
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

static GtkWidget *
labelled_row (GtkGrid  *grid,
              gint      row,
              const gchar *text,
              GtkWidget *control)
{
  GtkWidget *label = gtk_label_new (text);

  gtk_label_set_xalign (GTK_LABEL (label), 0.0);
  gtk_widget_set_halign (label, GTK_ALIGN_START);
  gtk_grid_attach (grid, label, 0, row, 1, 1);
  gtk_widget_set_hexpand (control, TRUE);
  gtk_grid_attach (grid, control, 1, row, 1, 1);

  return label;
}

static GtkWidget *
build_general_page (XfconfChannel *channel,
                    TileflipConfig *config)
{
  GeneralPage *page = g_new0 (GeneralPage, 1);
  GtkWidget *box = gtk_box_new (GTK_ORIENTATION_VERTICAL, 6);
  gint row = 0;

  page->channel = channel;
  page->config = config;
  page->grid = gtk_grid_new ();
  gtk_grid_set_row_spacing (GTK_GRID (page->grid), 6);
  gtk_grid_set_column_spacing (GTK_GRID (page->grid), 12);
  gtk_container_set_border_width (GTK_CONTAINER (page->grid), 12);
  gtk_box_pack_start (GTK_BOX (box), page->grid, FALSE, TRUE, 0);

  /* Layout strategy. */
  page->strategy = gtk_combo_box_text_new ();
  gtk_combo_box_text_append_text (GTK_COMBO_BOX_TEXT (page->strategy),
                                  "Adaptive (default)");
  gtk_combo_box_text_append_text (GTK_COMBO_BOX_TEXT (page->strategy),
                                  "Master-stack");
  gtk_combo_box_text_append_text (GTK_COMBO_BOX_TEXT (page->strategy),
                                  "Grid");
  gtk_combo_box_set_active (GTK_COMBO_BOX (page->strategy), config->strategy);
  g_signal_connect (page->strategy, "changed",
                    G_CALLBACK (strategy_changed), page);
  labelled_row (GTK_GRID (page->grid), row++, "Layout", page->strategy);

  /* Gap and margin. */
  page->gap = gtk_spin_button_new_with_range (0, 200, 1);
  gtk_spin_button_set_value (GTK_SPIN_BUTTON (page->gap), config->gap);
  g_object_set_data_full (G_OBJECT (page->gap), "prop",
                          g_strdup (tileflip_config_prop_name ("gap")), g_free);
  g_signal_connect (page->gap, "value-changed",
                    G_CALLBACK (spin_changed), page);
  labelled_row (GTK_GRID (page->grid), row++, "Gap between windows (px)",
                page->gap);

  page->margin = gtk_spin_button_new_with_range (0, 200, 1);
  gtk_spin_button_set_value (GTK_SPIN_BUTTON (page->margin), config->margin);
  g_object_set_data_full (G_OBJECT (page->margin), "prop",
                          g_strdup (tileflip_config_prop_name ("margin")), g_free);
  g_signal_connect (page->margin, "value-changed",
                    G_CALLBACK (spin_changed), page);
  labelled_row (GTK_GRID (page->grid), row++, "Outer margin (px)",
                page->margin);

  /* Minimum dimensions. */
  page->min_width = gtk_spin_button_new_with_range (100, 2000, 10);
  gtk_spin_button_set_value (GTK_SPIN_BUTTON (page->min_width),
                             config->min_width);
  g_object_set_data_full (G_OBJECT (page->min_width), "prop",
                          g_strdup (tileflip_config_prop_name ("min-width")), g_free);
  g_signal_connect (page->min_width, "value-changed",
                    G_CALLBACK (spin_changed), page);
  labelled_row (GTK_GRID (page->grid), row++, "Minimum width (px)",
                page->min_width);

  page->min_height = gtk_spin_button_new_with_range (100, 2000, 10);
  gtk_spin_button_set_value (GTK_SPIN_BUTTON (page->min_height),
                             config->min_height);
  g_object_set_data_full (G_OBJECT (page->min_height), "prop",
                          g_strdup (tileflip_config_prop_name ("min-height")), g_free);
  g_signal_connect (page->min_height, "value-changed",
                    G_CALLBACK (spin_changed), page);
  labelled_row (GTK_GRID (page->grid), row++, "Minimum height (px)",
                page->min_height);

  /* Behaviour switches. */
  page->auto_integrate = gtk_switch_new ();
  gtk_switch_set_active (GTK_SWITCH (page->auto_integrate),
                        config->auto_integrate);
  g_object_set_data_full (G_OBJECT (page->auto_integrate), "prop",
                          g_strdup (tileflip_config_prop_name ("auto-integrate")), g_free);
  g_signal_connect (page->auto_integrate, "notify::active",
                    G_CALLBACK (switch_changed), page);
  labelled_row (GTK_GRID (page->grid), row++,
                "Integrate windows opened while tiling",
                page->auto_integrate);

  page->exclude_dialogs = gtk_switch_new ();
  gtk_switch_set_active (GTK_SWITCH (page->exclude_dialogs),
                        config->exclude_dialogs);
  g_object_set_data_full (G_OBJECT (page->exclude_dialogs), "prop",
                          g_strdup (tileflip_config_prop_name ("exclude-dialogs")), g_free);
  g_signal_connect (page->exclude_dialogs, "notify::active",
                    G_CALLBACK (switch_changed), page);
  labelled_row (GTK_GRID (page->grid), row++,
                "Exclude dialogs and transients",
                page->exclude_dialogs);

  /* Window handling policies. */
  page->maximized = gtk_combo_box_text_new ();
  gtk_combo_box_text_append_text (GTK_COMBO_BOX_TEXT (page->maximized),
                                  "Release from layout (default)");
  gtk_combo_box_text_append_text (GTK_COMBO_BOX_TEXT (page->maximized),
                                  "Unmaximize and tile");
  gtk_combo_box_set_active (GTK_COMBO_BOX (page->maximized),
                            config->maximized_policy);
  g_signal_connect (page->maximized, "changed",
                    G_CALLBACK (maximized_changed), page);
  labelled_row (GTK_GRID (page->grid), row++, "Maximized windows",
                page->maximized);

  page->minimized = gtk_combo_box_text_new ();
  gtk_combo_box_text_append_text (GTK_COMBO_BOX_TEXT (page->minimized),
                                  "Release space to neighbours (default)");
  gtk_combo_box_text_append_text (GTK_COMBO_BOX_TEXT (page->minimized),
                                  "Keep space reserved");
  gtk_combo_box_set_active (GTK_COMBO_BOX (page->minimized),
                            config->minimized_policy);
  g_signal_connect (page->minimized, "changed",
                    G_CALLBACK (minimized_changed), page);
  labelled_row (GTK_GRID (page->grid), row++, "Minimized windows",
                page->minimized);

  /* Keyboard shortcut. */
  page->shortcut = gtk_entry_new ();
  gtk_entry_set_placeholder_text (GTK_ENTRY (page->shortcut),
                                   "<Control><Alt>t");
  if (config->shortcut != NULL)
    gtk_entry_set_text (GTK_ENTRY (page->shortcut), config->shortcut);
  g_signal_connect (page->shortcut, "changed",
                    G_CALLBACK (shortcut_changed), page);
  labelled_row (GTK_GRID (page->grid), row++, "Toggle shortcut",
                page->shortcut);

  /* Excluded classes. */
  page->excluded = gtk_entry_new ();
  gtk_entry_set_placeholder_text (GTK_ENTRY (page->excluded),
                                  "Gimp, Steam");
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
  labelled_row (GTK_GRID (page->grid), row++,
                "Excluded applications (WM_CLASS, comma-separated)",
                page->excluded);

  gtk_widget_show_all (box);
  return box;
}

/* One row of the workspace list: name, enable switch, layout override. */
typedef struct
{
  XfconfChannel *channel;
  gint          number;
  GtkWidget    *switcher;
  GtkWidget    *strategy;
} WorkspaceRow;

static void
workspace_enabled_changed (GtkSwitch    *sw,
                           GParamSpec   *pspec,
                           WorkspaceRow *row)
{
  (void) pspec;
  xfconf_channel_set_bool (
      row->channel, tileflip_workspace_prop_name (row->number, "enabled"),
      gtk_switch_get_active (sw));
}

static void
workspace_strategy_changed (GtkComboBox  *combo,
                           WorkspaceRow *row)
{
  xfconf_channel_set_int (
      row->channel, tileflip_workspace_prop_name (row->number, "layout"),
      gtk_combo_box_get_active (combo));
}

static GtkWidget *
build_workspace_page (XfconfChannel *channel,
                      gint           n_workspaces)
{
  WorkspacePage *page = g_new0 (WorkspacePage, 1);
  GtkWidget *scroll = gtk_scrolled_window_new (NULL, NULL);
  GtkWidget *hint;

  page->channel = channel;
  page->n_workspaces = MAX (n_workspaces, 1);
  page->list_box = gtk_list_box_new ();
  gtk_list_box_set_selection_mode (GTK_LIST_BOX (page->list_box),
                                   GTK_SELECTION_NONE);

  gtk_scrolled_window_set_policy (GTK_SCROLLED_WINDOW (scroll),
                                  GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
  gtk_scrolled_window_set_min_content_height (GTK_SCROLLED_WINDOW (scroll),
                                              200);
  gtk_container_set_border_width (GTK_CONTAINER (scroll), 12);
  gtk_container_add (GTK_CONTAINER (scroll), page->list_box);

  {
    gint n;

    for (n = 0; n < page->n_workspaces; n++)
      {
        WorkspaceRow *row = g_new0 (WorkspaceRow, 1);
        GtkWidget *hbox = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 12);
        gchar *name = g_strdup_printf ("Workspace %d", n + 1);
        GtkWidget *label = gtk_label_new (name);
        TileflipWorkspaceConfig *workspace;

        row->channel = channel;
        row->number = n;

        workspace = tileflip_prefs_load_workspace (channel, n);

        gtk_widget_set_hexpand (label, TRUE);
        gtk_widget_set_halign (label, GTK_ALIGN_START);
        gtk_box_pack_start (GTK_BOX (hbox), label, TRUE, TRUE, 0);

        row->switcher = gtk_switch_new ();
        gtk_switch_set_active (GTK_SWITCH (row->switcher),
                              workspace->enabled);
        g_signal_connect (row->switcher, "notify::active",
                          G_CALLBACK (workspace_enabled_changed), row);
        gtk_box_pack_start (GTK_BOX (hbox), row->switcher, FALSE, FALSE, 0);

        row->strategy = gtk_combo_box_text_new ();
        gtk_combo_box_text_append_text (GTK_COMBO_BOX_TEXT (row->strategy),
                                        "Follow general layout");
        gtk_combo_box_text_append_text (GTK_COMBO_BOX_TEXT (row->strategy),
                                        "Adaptive");
        gtk_combo_box_text_append_text (GTK_COMBO_BOX_TEXT (row->strategy),
                                        "Master-stack");
        gtk_combo_box_text_append_text (GTK_COMBO_BOX_TEXT (row->strategy),
                                        "Grid");
        /* The per-workspace override: 0 = follow general. */
        gtk_combo_box_set_active (GTK_COMBO_BOX (row->strategy),
                                  workspace->strategy == TILEFLIP_LAYOUT_ADAPTIVE
                                    ? 0
                                    : workspace->strategy + 1);
        g_signal_connect (row->strategy, "changed",
                          G_CALLBACK (workspace_strategy_changed), row);
        gtk_box_pack_start (GTK_BOX (hbox), row->strategy, FALSE, FALSE, 0);

        gtk_widget_show_all (hbox);
        gtk_container_add (GTK_CONTAINER (page->list_box), hbox);

        tileflip_workspace_config_free (workspace);
        g_free (name);
      }
  }

  hint = gtk_label_new ("Switches that were never touched are not saved yet: "
                       "untouched workspaces fall back to enabled. "
                       "Disable every workspace you do not want tiled.");
  gtk_widget_set_halign (hint, GTK_ALIGN_START);
  gtk_widget_set_margin_start (hint, 12);
  gtk_widget_set_margin_bottom (hint, 12);
  gtk_widget_show (hint);

  {
    GtkWidget *box = gtk_box_new (GTK_ORIENTATION_VERTICAL, 0);

    gtk_box_pack_start (GTK_BOX (box), scroll, TRUE, TRUE, 0);
    gtk_box_pack_start (GTK_BOX (box), hint, FALSE, FALSE, 0);
    gtk_widget_show (box);
    return box;
  }
}

/* Builds the preferences dialog. Instant apply: no OK/Cancel. */
GtkWidget *
tileflip_dialog_new (gpointer        panel_plugin,
                     gpointer        channel,
                     TileflipConfig *config,
                     gint            n_workspaces)
{
  (void) panel_plugin;

  GtkWidget *dialog = gtk_dialog_new ();
  GtkWidget *notebook = gtk_notebook_new ();

  gtk_window_set_title (GTK_WINDOW (dialog), "TileFlip Preferences");
  gtk_window_set_default_size (GTK_WINDOW (dialog), 460, 380);
  gtk_window_set_destroy_with_parent (GTK_WINDOW (dialog), TRUE);

  gtk_notebook_append_page (GTK_NOTEBOOK (notebook),
                             build_general_page (channel, config),
                             gtk_label_new ("General"));
  gtk_notebook_append_page (GTK_NOTEBOOK (notebook),
                             build_workspace_page (channel, n_workspaces),
                             gtk_label_new ("Workspaces"));

  gtk_container_set_border_width (GTK_CONTAINER (notebook), 0);
  gtk_widget_show_all (notebook);
  gtk_box_pack_start (GTK_BOX (gtk_dialog_get_content_area (GTK_DIALOG (dialog))),
                      notebook, TRUE, TRUE, 0);

  return dialog;
}
