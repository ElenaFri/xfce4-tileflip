/*
 * tileflip-window-list-private.h
 *
 * Private bridge between the discovery layer and the tiling engine. Not
 * part of the public facade: consumers outside src/ must not use it.
 *
 * Copyright (c) 2026 The TileFlip authors
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef TILEFLIP_WINDOW_LIST_PRIVATE_H
#define TILEFLIP_WINDOW_LIST_PRIVATE_H

#include <libwnck/libwnck.h>

#include "tileflip-window-list.h"

G_BEGIN_DECLS

/* The WnckScreen the list observes. */
WnckScreen *tileflip_window_list_get_screen (const TileflipWindowList *list);

/* The WnckWindow tracked for @xid, or NULL when not tracked. */
WnckWindow *tileflip_window_list_find_wnck  (const TileflipWindowList *list,
                                             gulong                    xid);

G_END_DECLS

#endif /* TILEFLIP_WINDOW_LIST_PRIVATE_H */
