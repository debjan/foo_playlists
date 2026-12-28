#pragma once

// Collects columns offered by other components through fb2k::playlistColumnProvider for the
// Configure Columns dialog.

#include "playlist_config.h"

#include <string>
#include <vector>

namespace foo_playlists {

struct ProvidedColumn {
	std::string name;
	std::string format;
	ColumnAlignment alignment = ColumnAlignment::Left;
};

// Columns offered by registered fb2k::playlistColumnProvider services.
std::vector<ProvidedColumn> load_external_provider_columns();

} // namespace foo_playlists
