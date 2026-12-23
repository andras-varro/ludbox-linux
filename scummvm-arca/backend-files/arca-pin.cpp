/* Launcher shortcuts for ScummVM games.  See arca-pin.h. */

#define FORBIDDEN_SYMBOL_ALLOW_ALL

#include "backends/platform/arca/arca-pin.h"

#include "common/config-manager.h"
#include "common/path.h"
#include "common/stream.h"
#include "common/translation.h"
#include "graphics/surface.h"
#include "gui/gui-manager.h"
#include "image/png.h"

extern "C" {
#include "product.h"
}
#include "arca_user.h"
#include "scummvm_pin.h"

namespace ArcaPin {

static const char *const kScummvmPath = "/opt/games/scummvm";
static const char *const kGenericIcon = "/opt/arca/icons/scummvm.ppm";

// The launcher dir of the current profile (created when missing, so a pin never lands in the account's dir);
// "" when it cannot be named.
static Common::String launcherDir() {
	char d[512];
	return scummvm_pin_dir(d, sizeof d) == 0 ? Common::String(d) : Common::String();
}

bool exists(const Common::String &target) {
	Common::String dir = launcherDir();
	return !dir.empty() && scummvm_pin_exists(dir.c_str(), target.c_str());
}

// ScummVM's own icon for the game, scaled to the tile size and blended over the launcher's tile
// background.  false when the icon set has none (or PNG decoding is not built in).
static bool gameIcon(const Common::String &target, Common::Array<unsigned char> &rgb) {
#ifdef USE_PNG
	const int px = SCUMMVM_PIN_ICON_PX;
	Common::String engineId = ConfMan.get("engineid", target);
	Common::String gameId = ConfMan.get("gameid", target);
	if (engineId.empty())
		return false;

	Common::Path paths[2] = {
		Common::Path(Common::String::format("icons/%s-%s.png", engineId.c_str(), gameId.c_str())),
		Common::Path(Common::String::format("icons/%s.png", engineId.c_str()))
	};
	bool ok = false;
	g_gui.lockIconsSet();
	for (int i = 0; i < 2 && !ok; i++) {
		if (!g_gui.getIconsSet().hasFile(paths[i]))
			continue;
		Common::SeekableReadStream *stream = g_gui.getIconsSet().createReadStreamForMember(paths[i]);
		if (!stream)
			continue;
		Image::PNGDecoder decoder;
		const Graphics::Surface *src = decoder.loadStream(*stream) ? decoder.getSurface() : nullptr;
		delete stream;
		if (!src || src->w <= 0 || src->h <= 0 || src->format.bytesPerPixel < 2)
			continue;

		rgb.resize(px * px * 3);
		for (int y = 0; y < px; y++) {
			for (int x = 0; x < px; x++) {
				// nearest neighbour, centred in the tile keeping the aspect ratio
				int side = MAX(src->w, src->h);
				int sx = (x * side) / px - (side - src->w) / 2;
				int sy = (y * side) / px - (side - src->h) / 2;
				uint8 r = 24, g = 24, b = 24;
				if (sx >= 0 && sy >= 0 && sx < src->w && sy < src->h) {
					uint32 v = src->format.bytesPerPixel == 4 ? *(const uint32 *)src->getBasePtr(sx, sy)
					                                           : *(const uint16 *)src->getBasePtr(sx, sy);
					uint8 pr, pg, pb, pa;
					src->format.colorToARGB(v, pa, pr, pg, pb);
					r = (uint8)((pr * pa + 24 * (255 - pa)) / 255);
					g = (uint8)((pg * pa + 24 * (255 - pa)) / 255);
					b = (uint8)((pb * pa + 24 * (255 - pa)) / 255);
				}
				rgb[(y * px + x) * 3 + 0] = r;
				rgb[(y * px + x) * 3 + 1] = g;
				rgb[(y * px + x) * 3 + 2] = b;
			}
		}
		ok = true;
	}
	g_gui.unlockIconsSet();
	return ok;
#else
	(void)target;
	(void)rgb;
	return false;
#endif
}

bool add(const Common::String &target) {
	Common::String dir = launcherDir();
	if (dir.empty() || !scummvm_pin_target_ok(target.c_str()))
		return false;

	Common::String title = ConfMan.get("description", target);
	if (title.empty() || title.contains('\n') || title.contains('\r'))
		title = target;

	Common::Array<unsigned char> rgb;
	bool haveIcon = gameIcon(target, rgb);
	const int px = SCUMMVM_PIN_ICON_PX;
	return scummvm_pin_write(dir.c_str(), target.c_str(), title.c_str(), kScummvmPath,
	                         haveIcon ? &rgb[0] : nullptr, haveIcon ? px : 0, haveIcon ? px : 0, kGenericIcon) == 0;
}

void remove(const Common::String &target) {
	Common::String dir = launcherDir();
	if (!dir.empty() && scummvm_pin_target_ok(target.c_str()))
		scummvm_pin_remove(dir.c_str(), target.c_str());
}

Common::U32String checkboxLabel() {
	return Common::U32String::format(_("Show in %s launcher"), product_name());
}

} // namespace ArcaPin

namespace ArcaPin {

bool directLaunchOnce() {
	const char *v = getenv("ARCA_SVM_DIRECT");
	bool on = v && v[0] == '1';
	unsetenv("ARCA_SVM_DIRECT");   // only the game the wrapper named; a game picked later in the GUI is not affected
	return on;
}

} // namespace ArcaPin
