/* Launcher shortcuts for ScummVM games: the "Show in <product> launcher" checkbox of the Edit Game dialog.
 * The state is the pin's files in the current profile's launcher directory, not scummvm.ini.  The file formats
 * and the rules live in native_apps/common/scummvm_pin.h; this is the ScummVM-side glue only. */
#ifndef BACKENDS_PLATFORM_ARCA_PIN_H
#define BACKENDS_PLATFORM_ARCA_PIN_H

#include "common/str.h"
#include "common/ustr.h"

namespace ArcaPin {

/** True when the current profile has a launcher shortcut for the game target (domain name). */
bool exists(const Common::String &target);

/** Writes the shortcut (icon from ScummVM's icon set, else the generic one); true on success. */
bool add(const Common::String &target);

/** Removes the shortcut, best effort. */
void remove(const Common::String &target);

/** True once when the shortcut wrapper started this ScummVM (ARCA_SVM_DIRECT in the environment): the game's end, including
 *  Return to Launcher, then leaves ScummVM for the boot loop's launcher instead of showing ScummVM's own. */
bool directLaunchOnce();

/** The checkbox label, with the product name from the os-release file. */
Common::U32String checkboxLabel();

} // namespace ArcaPin

#endif
