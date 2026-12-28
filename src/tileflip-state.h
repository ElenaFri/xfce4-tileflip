/*
 * tileflip-state.h
 *
 * Pure, GTK-free model for the TileFlip plugin.
 *
 * This module owns the plugin's ON/OFF state and the presentation data
 * (icon name, label, tooltip) derived from it. It depends on GLib only, so it
 * can be unit-tested without a display server or the panel. The actual window
 * tiling will later be driven from this same state object.
 *
 * Copyright (c) 2026 The TileFlip authors
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef TILEFLIP_STATE_H
#define TILEFLIP_STATE_H

#include <glib.h>

G_BEGIN_DECLS

/**
 * TileflipMode:
 * @TILEFLIP_MODE_NORMAL: tiling is OFF; window management is left untouched.
 * @TILEFLIP_MODE_TILING: tiling is ON; windows will be arranged dynamically.
 *
 * The two mutually exclusive modes the plugin can be in.
 */
typedef enum
{
  TILEFLIP_MODE_NORMAL = 0,
  TILEFLIP_MODE_TILING = 1
} TileflipMode;

/**
 * TileflipState:
 *
 * Opaque handle holding the current mode. Create it with
 * tileflip_state_new() and release it with tileflip_state_free().
 */
typedef struct _TileflipState TileflipState;

TileflipState *tileflip_state_new       (void);
void           tileflip_state_free      (TileflipState *state);

TileflipMode   tileflip_state_get_mode  (const TileflipState *state);
void           tileflip_state_set_mode  (TileflipState       *state,
                                         TileflipMode         mode);
TileflipMode   tileflip_state_toggle    (TileflipState       *state);
gboolean       tileflip_state_is_active (const TileflipState *state);

/* Presentation helpers. Pure functions of @mode, usable without a state. */
const gchar   *tileflip_mode_icon_name  (TileflipMode mode);
const gchar   *tileflip_mode_label      (TileflipMode mode);
gchar         *tileflip_mode_tooltip    (TileflipMode mode) G_GNUC_WARN_UNUSED_RESULT;

G_END_DECLS

#endif /* TILEFLIP_STATE_H */
