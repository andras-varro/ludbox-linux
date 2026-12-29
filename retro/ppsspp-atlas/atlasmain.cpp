// MIT (see LICENSE.md). Wrapper main: upstream atlastool never registers a VFS, so its Image::LoadPNG (g_VFS.ReadFile) fails for every
// image. Register the current directory as the VFS root, then run the real main.
#include "Common/File/VFS/VFS.h"
#undef main
#include "Common/File/VFS/DirectoryReader.h"
#include "Common/File/Path.h"
int atlastool_main(int argc, char **argv);
int main(int argc, char **argv) {
	g_VFS.Register("", new DirectoryReader(Path(".")));
	return atlastool_main(argc, argv);
}
