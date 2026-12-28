#include <SDK/foobar2000-all.h>
#include <SDK/initquit.h>

#include "locked_playlist_element.h"

#include <helpers/BumpableElem.h>

namespace {

class ui_element_locked_playlist_impl : public ui_element_impl_withpopup<foo_playlists::CLockedPlaylistElement> {};

service_factory_single_t<ui_element_locked_playlist_impl> g_ui_element_locked_playlist_factory;

} // namespace

DECLARE_COMPONENT_VERSION(
    "Playlists",
    "1.3.0",
    "Playlists: place multiple independent playlist views in the Default UI layout, each locked to a specific "
    "playlist by GUID (or following the active playlist) with configurable title-format columns and track-path "
    "set operations (union, intersection, difference, symmetric difference) between playlists.\n"
    "Targets foobar2000 2.x x64 Default UI (SDK 20261203, Target API 81).");

VALIDATE_COMPONENT_FILENAME("foo_playlists.dll");
