/*
 * tileflip-window.c
 *
 * Implementation of the pure window record. See tileflip-window.h.
 *
 * Copyright (c) 2026 The TileFlip authors
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "tileflip-window.h"

/**
 * tileflip_window_new:
 *
 * Creates a zero-initialised window record.
 *
 * Returns: (transfer full): a new #TileflipWindow, free with
 * tileflip_window_free().
 */
TileflipWindow *
tileflip_window_new (void)
{
  return g_new0 (TileflipWindow, 1);
}

/**
 * tileflip_window_copy:
 * @window: (nullable) (transfer none): a #TileflipWindow, or %NULL.
 *
 * Deep-copies @window (including the title). The copy is fully detached
 * from the original.
 *
 * Returns: (transfer full) (nullable): a copy of @window, or %NULL.
 */
TileflipWindow *
tileflip_window_copy (const TileflipWindow *window)
{
  TileflipWindow *copy;

  if (window == NULL)
    return NULL;

  copy = g_new (TileflipWindow, 1);
  *copy = *window;
  copy->title = g_strdup (window->title);
  copy->wm_class = g_strdup (window->wm_class);

  return copy;
}

/**
 * tileflip_window_free:
 * @window: (nullable) (transfer full): a #TileflipWindow, or %NULL.
 *
 * Frees @window and its title.
 */
void
tileflip_window_free (TileflipWindow *window)
{
  if (window == NULL)
    return;

  g_free (window->title);
  g_free (window->wm_class);
  g_free (window);
}

/**
 * tileflip_window_type_to_string:
 * @type: a #TileflipWindowType.
 *
 * Returns: (transfer none): a short lowercase label for @type, suitable for
 * one-line diagnostic dumps.
 */
const gchar *
tileflip_window_type_to_string (TileflipWindowType type)
{
  switch (type)
    {
    case TILEFLIP_WINDOW_DESKTOP:  return "desktop";
    case TILEFLIP_WINDOW_DOCK:     return "dock";
    case TILEFLIP_WINDOW_TOOLBAR:  return "toolbar";
    case TILEFLIP_WINDOW_MENU:     return "menu";
    case TILEFLIP_WINDOW_UTILITY: return "utility";
    case TILEFLIP_WINDOW_SPLASH:   return "splash";
    case TILEFLIP_WINDOW_DIALOG:   return "dialog";
    case TILEFLIP_WINDOW_NORMAL:   return "normal";
    case TILEFLIP_WINDOW_UNKNOWN:
    default:                       return "unknown";
    }
}

/**
 * tileflip_window_to_string:
 * @window: (nullable): a #TileflipWindow, or %NULL.
 *
 * Builds a one-line diagnostic description of @window.
 *
 * Returns: (transfer full): a newly-allocated string. Free with g_free().
 */
gchar *
tileflip_window_to_string (const TileflipWindow *window)
{
  if (window == NULL)
    return g_strdup ("(null)");

  return g_strdup_printf ("0x%lx \"%s\" type=%s pos=(%d,%d) size=%dx%d "
                          "minimized=%s maximized=%s workspace=%d",
                          window->xid,
                          window->title != NULL ? window->title : "",
                          tileflip_window_type_to_string (window->type),
                          window->x, window->y,
                          window->width, window->height,
                          window->minimized ? "yes" : "no",
                          window->maximized ? "yes" : "no",
                          window->workspace);
}
