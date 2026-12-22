/* The picker's "Please unzip" rule: 1 when a file is an archive (.zip, .7z or .rar) whose extension is not in the
 * system's exts= list.  exts= is what the frontend can play, archives retro unpacks itself included (NES lists zip
 * because retro_main extracts it for a core that cannot read one), so an archive listed there is listed as today. */
#ifndef UNPACK_HINT_H
#define UNPACK_HINT_H

int unpack_hint(const char *exts, const char *name);

#endif
