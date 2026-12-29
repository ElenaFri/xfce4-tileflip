/*
 * tileflip-prefs.h
 *
 * The xfconf persistence for TileFlip (no GTK). See tileflip-prefs.c for
 * the property layout.
 *
 * Copyright (c) 2026 The TileFlip authors
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef TILEFLIP_PREFS_H
#define TILEFLIP_PREFS_H

#include <xfconf/xfconf.h>

#include "tileflip-config.h"

G_BEGIN_DECLS

/* Missing properties fall back to the defaults. */
void                     tileflip_prefs_load_config     (XfconfChannel       *channel,
                                                          TileflipConfig      *config);
void                     tileflip_prefs_save_config     (XfconfChannel       *channel,
                                                          const TileflipConfig *config);
TileflipWorkspaceConfig *tileflip_prefs_load_workspace  (XfconfChannel       *channel,
                                                          gint                 number);
void                     tileflip_prefs_save_workspace  (XfconfChannel               *channel,
                                                          gint                         number,
                                                          const TileflipWorkspaceConfig *workspace);

G_END_DECLS

#endif /* TILEFLIP_PREFS_H */
