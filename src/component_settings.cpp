#include "component_settings.h"

#include <SDK/foobar2000-all.h>
#include <SDK/advconfig_impl.h>

namespace foo_playlists {

namespace {

const GUID kSettingsBranchGuid = {0x7c1b5e4a, 0x2d3f, 0x4a6b, {0x9c, 0x8d, 0x1e, 0x2f, 0x3a, 0x4b, 0x5c, 0x70}};
const GUID kActivateOnFocusGuid = {0x7c1b5e4a, 0x2d3f, 0x4a6b, {0x9c, 0x8d, 0x1e, 0x2f, 0x3a, 0x4b, 0x5c, 0x72}};

advconfig_branch_factory g_playlistsBranch("Playlists", kSettingsBranchGuid, advconfig_entry::guid_root, 0.0);

advconfig_checkbox_factory g_activatePlaylistOnFocus(
    "Make this view's playlist active when focused/cursor moves",
    "foo_playlists.activate_playlist_on_focus", kActivateOnFocusGuid, kSettingsBranchGuid, 0.0, false);

} // namespace

bool activate_playlist_on_view_focus() { return g_activatePlaylistOnFocus.get(); }

} // namespace foo_playlists
