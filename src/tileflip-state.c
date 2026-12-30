/*
 * tileflip-state.c
 *
 * Implementation of the GTK-free TileFlip state model. See tileflip-state.h.
 *
 * Copyright (c) 2026 The TileFlip authors
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#define WNCK_I_KNOW_THIS_IS_UNSTABLE
#include <glib/gi18n-lib.h>

#include "tileflip-state.h"

struct _TileflipState
{
  TileflipMode mode;
};

/**
 * tileflip_state_new:
 *
 * Creates a new state object in %TILEFLIP_MODE_NORMAL (tiling OFF).
 *
 * Returns: (transfer full): a new #TileflipState, free with
 * tileflip_state_free().
 */
TileflipState *
tileflip_state_new (void)
{
  TileflipState *state = g_new0 (TileflipState, 1);

  state->mode = TILEFLIP_MODE_NORMAL;

  return state;
}

/**
 * tileflip_state_free:
 * @state: (nullable) (transfer full): a #TileflipState, or %NULL.
 *
 * Releases all resources held by @state.
 */
void
tileflip_state_free (TileflipState *state)
{
  g_free (state);
}

TileflipMode
tileflip_state_get_mode (const TileflipState *state)
{
  g_return_val_if_fail (state != NULL, TILEFLIP_MODE_NORMAL);

  return state->mode;
}

void
tileflip_state_set_mode (TileflipState *state,
                         TileflipMode   mode)
{
  g_return_if_fail (state != NULL);

  state->mode = mode;
}

/**
 * tileflip_state_toggle:
 * @state: a #TileflipState.
 *
 * Switches between %TILEFLIP_MODE_NORMAL and %TILEFLIP_MODE_TILING.
 *
 * Returns: the mode @state is in after toggling.
 */
TileflipMode
tileflip_state_toggle (TileflipState *state)
{
  g_return_val_if_fail (state != NULL, TILEFLIP_MODE_NORMAL);

  state->mode = (state->mode == TILEFLIP_MODE_TILING)
                  ? TILEFLIP_MODE_NORMAL
                  : TILEFLIP_MODE_TILING;

  return state->mode;
}

gboolean
tileflip_state_is_active (const TileflipState *state)
{
  g_return_val_if_fail (state != NULL, FALSE);

  return state->mode == TILEFLIP_MODE_TILING;
}

/**
 * tileflip_mode_icon_name:
 * @mode: a #TileflipMode.
 *
 * Returns: (transfer none): the themed icon name representing @mode.
 */
const gchar *
tileflip_mode_icon_name (TileflipMode mode)
{
  return (mode == TILEFLIP_MODE_TILING)
           ? "view-grid-symbolic"      /* tiling ON  : a grid of tiles */
           : "view-restore-symbolic";  /* tiling OFF : windows normal */
}

/**
 * tileflip_mode_label:
 * @mode: a #TileflipMode.
 *
 * Returns: (transfer none): a short human-readable name for @mode.
 */
const gchar *
tileflip_mode_label (TileflipMode mode)
{
  return (mode == TILEFLIP_MODE_TILING) ? "Tiling" : "Normal";
}

/**
 * tileflip_mode_tooltip:
 * @mode: a #TileflipMode.
 *
 * Returns: (transfer full): a newly-allocated tooltip describing @mode and the
 * action a click will perform. Free with g_free().
 */
gchar *
tileflip_mode_tooltip (TileflipMode mode)
{
  if (mode == TILEFLIP_MODE_TILING)
    return g_strdup (_("TileFlip: tiling enabled - click to restore normal windows"));

  return g_strdup (_("TileFlip: tiling disabled - click to tile windows"));
}
