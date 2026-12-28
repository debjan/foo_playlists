#pragma once

namespace foo_playlists {

// Whether focusing or moving the cursor in a Playlists view makes its bound playlist the active playlist.
// Needed for foobar2000's "Playback follows cursor" to use the cursor in this view.
bool activate_playlist_on_view_focus();

} // namespace foo_playlists
