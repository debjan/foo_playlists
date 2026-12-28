# Playlists (`foo_playlists`)

A foobar2000 2.x (x64, Default UI) component that lets you put multiple independent playlist views in your layout and lock each one to a different playlist.

Unlike the built-in playlist view-where every instance follows the currently active playlist-each **Playlists** view stays pinned to the playlist you choose, even when you switch tabs or playlists elsewhere.

![screenshot](img/screenshot.png)

## Key Features

- **Multiple independent views:** Add as many **Playlists** panels as you like (for example, side by side in a splitter).
- **Persistent locks:** Each view remembers its locked playlist, columns, and column widths across restarts. You can also set a view to **Follow Active Playlist**.
- **Built-in header picker:** Shows the locked playlist name and track count, with a quick `▾` menu to switch playlists, follow the active playlist, or configure columns.
- **Safe handling of deleted playlists:** If a locked playlist is removed, the view shows a placeholder message and automatically reconnects if you restore it.
- **Customizable columns:** Add, remove, reorder (including by dragging column headers), resize, hide, or edit title-format columns per view (defaults: Playing, `#`, Artist, Title, Album, Duration). Newly created columns are remembered in a global column library, so **Add** in any other view can reuse them without retyping. Mark columns with **Default** to choose which columns appear in newly created views.
- **Playlist set operations:** Right-click a view and choose **Set Operations** to combine it with another playlist into a new one:
  - **Union** (tracks in either playlist)
  - **Intersection** (tracks in both)
  - **Difference** (tracks only in this playlist)
  - **Symmetric Difference** (tracks in one or the other, not both)
  - Source playlists are never modified, and duplicates are collapsed.
- **Drag and drop:** Reorder within a view, drag selected tracks between locked views (move by default, Ctrl to copy), and drop files/folders from Explorer directly into a locked playlist at the drop position. Playlist locks are respected.
- **Native integration:** Supports dark mode, Default UI colors and fonts, standard right-click track commands, playback/keyboard shortcuts, Undo/Redo, and Delete.

## Requirements

- foobar2000 2.x (64-bit)
- Default UIs

## Installation

1. Open `foo_playlists.fb2k-component` (double-click it, or use **Preferences > Components > Install…** in foobar2000) and confirm the installation.
2. Restart foobar2000.

It appears as **Playlists** in **Preferences > Components** and in **Add New UI Element**.
