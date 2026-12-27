#pragma once

// Global persistence for the shared column library (foobar2000 profile config).

#include "column_library.h"

namespace foo_playlists {

ColumnLibrary load_column_library();
void save_column_library(const ColumnLibrary& library);

} // namespace foo_playlists
