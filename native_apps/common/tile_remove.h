/* tile_remove.h - REMOVE for a tile whose files the launcher's user does not own (a Wine Cellar tile made from an
 * added program): the tile's manifest names removeverb=, and the launcher runs `arca_priv <verb> <stem>`.
 * The manifest sits in a folder the wine account writes, so the verb is not trusted: only the ones listed here run
 * (the helper checks the stem again and its own table decides what happens).  Add a verb here for a new tile source. */
#ifndef ARCA_TILE_REMOVE_H
#define ARCA_TILE_REMOVE_H
#include <string.h>
#include "priv_client.h"
#include "tile_set.h"

static inline bool tile_remove_verb_ok(const char *verb) {
    return verb && strcmp(verb, "wine-remove") == 0;
}

static inline int tile_remove_run(const char *verb, const char *stem) {
    if (!tile_remove_verb_ok(verb) || !stem || !stem[0]) return -1;
    const char *av[] = { verb, stem, NULL };   /* priv_run supplies the helper path */
    return priv_run(av, NULL, 0, NULL, NULL, 0) == 0 ? 0 : -1;
}

/* tile_set_remove through the helper for the tiles that need it. */
static inline int tile_set_remove_priv(TileSet *s, int i) { return tile_set_remove_with(s, i, tile_remove_run); }
#endif
