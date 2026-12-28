#pragma once

// Default UI element: a playlist view locked to a specific playlist (by GUID) or following the active playlist.
// Hosts an embedded owner-drawn header bar and a CListControlFb2kColorsUIElem<CListControlOwnerData> list.

#include <SDK/foobar2000-all.h>
#include <SDK/contextmenu_manager.h>
#include <SDK/play_callback.h>
#include <SDK/playlist.h>
#include <SDK/ui.h>
#include <SDK/ui_edit_context.h>
#include <helpers/foobar2000+atl.h>
#include <helpers/CListControlFb2kColors.h>
#include <helpers/DarkMode.h>
#include <libPPUI/CListControlOwnerData.h>
#include <libPPUI/PaintUtils.h>
#include <libPPUI/win32_op.h>
#include <libPPUI/win32_utility.h>

#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "playlist_binding.h"
#include "playlist_config.h"
#include "playlist_setops.h"

namespace foo_playlists {

class CLockedPlaylistElement;

// Child list control. Handles WM_CONTEXTMENU (CListControl does not) and reports focus changes to the element.
class CLockedPlaylistList : public CListControlFb2kColorsUIElem<CListControlOwnerData> {
public:
	using Base = CListControlFb2kColorsUIElem<CListControlOwnerData>;

	CLockedPlaylistList(ui_element_instance_callback::ptr callback, IListControlOwnerDataSource* source)
		: Base(callback, source) {}

	CLockedPlaylistElement* m_owner = nullptr;

	BEGIN_MSG_MAP_EX(CLockedPlaylistList)
		MESSAGE_HANDLER(WM_CONTEXTMENU, OnContextMenuMsg)
		MESSAGE_HANDLER(WM_SETFOCUS, OnFocusMsg)
		MESSAGE_HANDLER(WM_KILLFOCUS, OnFocusMsg)
		CHAIN_MSG_MAP(Base)
	END_MSG_MAP()

protected:
	void RenderBackground(CDCHandle dc, CRect const& rc) override;
	bool OnColumnHeaderDrag(t_size index, t_size newPos) override;
	cellType_t GetCellType(size_t item, size_t subItem) const override;
	bool GetSubItemText(size_t item, size_t subItem, pfc::string_base& out) const override;
	size_t EvalTypeFind() override;
	LRESULT OnContextMenuMsg(UINT, WPARAM, LPARAM, BOOL& bHandled);
	LRESULT OnFocusMsg(UINT, WPARAM, LPARAM, BOOL& bHandled);

private:
	mutable bool m_stripColorCodes = false;
};

class CLockedPlaylistElement : public ui_element_instance,
                               public CWindowImpl<CLockedPlaylistElement>,
                               private IListControlOwnerDataSource {
public:
	DECLARE_WND_CLASS_EX(TEXT("{7C1B5E4A-2D3F-4A6B-9C8D-1E2F3A4B5C6D}"), CS_VREDRAW | CS_HREDRAW, (HBRUSH)-1);

	static GUID g_get_guid();
	static GUID g_get_subclass() { return ui_element_subclass_playlist_renderers; }
	static void g_get_name(pfc::string_base& out) { out = "Playlists"; }
	static ui_element_config::ptr g_get_default_configuration();
	static const char* g_get_description();

	CLockedPlaylistElement(ui_element_config::ptr config, ui_element_instance_callback::ptr callback);
	~CLockedPlaylistElement() override;

	void initialize_window(HWND parent) { WIN32_OP(Create(parent) != NULL); }

	// ui_element_instance
	HWND get_wnd() override { return m_hWnd; }
	void set_configuration(ui_element_config::ptr config) override;
	ui_element_config::ptr get_configuration() override;
	GUID get_guid() override { return g_get_guid(); }
	GUID get_subclass() override { return g_get_subclass(); }
	double get_focus_priority() override;
	void set_default_focus() override;
	void notify(const GUID& what, t_size param1, const void* param2, t_size param2size) override;

	bool edit_mode_context_menu_test(const POINT&, bool) override { return true; }
	void edit_mode_context_menu_build(const POINT& pt, bool fromKeyboard, HMENU menu, unsigned idBase) override;
	void edit_mode_context_menu_command(const POINT& pt, bool fromKeyboard, unsigned id, unsigned idBase) override;
	bool edit_mode_context_menu_get_description(unsigned id, unsigned idBase, pfc::string_base& out) override;

	BEGIN_MSG_MAP_EX(CLockedPlaylistElement)
		MESSAGE_HANDLER(WM_CREATE, OnCreate)
		MESSAGE_HANDLER(WM_DESTROY, OnDestroy)
		MESSAGE_HANDLER(WM_SIZE, OnSize)
		MESSAGE_HANDLER(WM_PAINT, OnPaint)
		MESSAGE_HANDLER(WM_ERASEBKGND, OnEraseBkgnd)
		MESSAGE_HANDLER(WM_LBUTTONDOWN, OnLButtonDown)
		MESSAGE_HANDLER(WM_LBUTTONUP, OnLButtonUp)
		MESSAGE_HANDLER(WM_MOUSEMOVE, OnMouseMove)
		MESSAGE_HANDLER(WM_MOUSELEAVE, OnMouseLeave)
		MESSAGE_HANDLER(WM_CAPTURECHANGED, OnCaptureChanged)
		MESSAGE_HANDLER(WM_SETFOCUS, OnSetFocus)
		MESSAGE_HANDLER(kMsgDeferredRefresh, OnDeferredRefresh)
		MESSAGE_HANDLER(kMsgCommitColumnOrder, OnCommitColumnOrder)
	END_MSG_MAP()

	friend class CLockedPlaylistList;

private:
	static constexpr UINT kMsgDeferredRefresh = WM_APP + 17;
	static constexpr UINT kMsgCommitColumnOrder = WM_APP + 18;

	// Context menu command ids (also used by the edit-mode menu).
	enum : unsigned {
		kIdFollowActive = 0x4100,
		kIdConfigureColumns = 0x4101,
		kIdPlaylistLockBase = 0x5000,
		kIdPlaylistLockMax = 2000,
		kContextMenuBase = 1,
		kContextMenuMax = 2000,
		kIdSetOpBase = 0x7000,      // + op * kIdSetOpStride + playlist index
		kIdSetOpStride = 1000,
		kIdSetOpMaxPlaylists = 1000,
	};

	struct CompiledColumn {
		ColumnSpec spec;
		titleformat_object::ptr script;
	};

	// Snapshot of the source selection taken when a drag starts, used to honor DROPEFFECT_MOVE on completion.
	struct DragSourceInfo {
		PlaylistGuid playlist_guid;
		std::vector<size_t> indices;
		size_t item_count = 0;
		bool valid = false;
	};

	// Lets async drop-processing callbacks reach this element only while it is alive.
	struct LifetimeState {
		CLockedPlaylistElement* owner = nullptr;
	};

	// --- window messages -------------------------------------------------------------------------
	LRESULT OnCreate(UINT, WPARAM, LPARAM, BOOL& bHandled);
	LRESULT OnDestroy(UINT, WPARAM, LPARAM, BOOL& bHandled);
	LRESULT OnSize(UINT, WPARAM, LPARAM, BOOL& bHandled);
	LRESULT OnPaint(UINT, WPARAM, LPARAM, BOOL& bHandled);
	LRESULT OnEraseBkgnd(UINT, WPARAM, LPARAM, BOOL& bHandled);
	LRESULT OnLButtonDown(UINT, WPARAM, LPARAM, BOOL& bHandled);
	LRESULT OnLButtonUp(UINT, WPARAM, LPARAM, BOOL& bHandled);
	LRESULT OnMouseMove(UINT, WPARAM, LPARAM, BOOL& bHandled);
	LRESULT OnMouseLeave(UINT, WPARAM, LPARAM, BOOL& bHandled);
	LRESULT OnCaptureChanged(UINT, WPARAM, LPARAM, BOOL& bHandled);
	LRESULT OnSetFocus(UINT, WPARAM, LPARAM, BOOL& bHandled);
	LRESULT OnDeferredRefresh(UINT, WPARAM, LPARAM, BOOL& bHandled);
	LRESULT OnCommitColumnOrder(UINT, WPARAM, LPARAM, BOOL& bHandled);

	// --- list hooks (called by CLockedPlaylistList / IListControlOwnerDataSource) ----------------
	size_t listGetItemCount(ctx_t) override;
	pfc::string8 listGetSubItemText(ctx_t, size_t item, size_t subItem) override;
	pfc::string8 listGetAccText(ctx_t, size_t item) override;
	bool listCanReorderItems(ctx_t) override;
	bool listReorderItems(ctx_t, const size_t* order, size_t count) override;
	bool listRemoveItems(ctx_t, pfc::bit_array const& mask) override;
	void listItemAction(ctx_t, size_t item) override;
	void listSelChanged(ctx_t) override;
	void listFocusChanged(ctx_t) override;
	void listColumnsChanged(ctx_t) override;
	bool listKeyDown(ctx_t, UINT nChar, UINT nRepCnt, UINT nFlags) override;
	uint32_t listQueryDragDropTypes(ctx_t) const override;
	DWORD listDragDropAccept(ctx_t, IDataObject* obj, bool& showDropMark) override;
	pfc::com_ptr_t<IDataObject> listMakeDataObject(ctx_t) override;
	void listOnDrop(ctx_t, IDataObject* obj, CPoint pt) override;
	DWORD listDragDropSourceEffects(ctx_t) override;
	void listDragDropSourceSucceeded(ctx_t, DWORD effect) override;

	void on_list_context_menu(CPoint screenPoint);
	void on_list_focus_changed(bool focused);

	// --- playlist / playback callbacks ------------------------------------------------------------
	void handle_items_added(size_t playlist, size_t start, size_t count);
	void handle_items_reordered(size_t playlist, const size_t* order, size_t count);
	void handle_items_removed(size_t playlist, const pfc::bit_array& mask, size_t oldCount, size_t newCount);
	void handle_selection_change(size_t playlist, const pfc::bit_array& affected, const pfc::bit_array& state);
	void handle_focus_change(size_t playlist, size_t to);
	void handle_items_modified(size_t playlist, const pfc::bit_array& mask);
	void handle_items_replaced(size_t playlist, const pfc::bit_array& mask);
	void handle_item_ensure_visible(size_t playlist, size_t idx);
	void handle_playlist_activate(size_t oldIndex, size_t newIndex);
	void handle_playlist_created(size_t index);
	void handle_playlists_reorder(const size_t* order, size_t count);
	void handle_playlists_removing(const pfc::bit_array& mask, size_t oldCount, size_t newCount);
	void handle_playlists_removed();
	void handle_playlist_renamed(size_t index, const char* name, size_t len);
	void handle_default_format_changed();
	void handle_playback_changed();

	// --- binding / playlist state ----------------------------------------------------------------
	size_t playlist_count() const;
	bool has_playlist() const;
	void reconcile_binding_from_core();
	void reconcile_and_reload_if_changed();
	void persist_binding_to_config();
	void reload_after_binding_change();
	void sync_selection_from_playlist();
	void push_selection_to_playlist();
	void activate_bound_playlist();
	void push_focus_to_playlist();
	void refresh_selection_holder();
	void refresh_edit_context_for_focus();
	void release_edit_context();
	void schedule_deferred_refresh();
	void refresh_playing_rows();
	void lock_to_playlist(size_t index);
	void set_follow_active(bool follow);
	void insert_dropped_items(const PlaylistGuid& target_guid, size_t insert_index, metadb_handle_list_cref items);
	void remove_dragged_source_items(const DragSourceInfo& info);

	// --- columns / formatting --------------------------------------------------------------------
	void compile_columns();
	void apply_columns_to_list();
	void on_column_order_dragged();
	void commit_pending_column_order();
	void commit_columns(const std::vector<ColumnSpec>& columns);
	void open_columns_dialog();
	pfc::string8 format_cell(size_t item, size_t subItem);
	void apply_fonts();

	// --- header bar ------------------------------------------------------------------------------
	int header_height() const;
	CRect header_rect() const;
	CRect picker_rect() const;
	std::string build_header_label() const;
	void paint(HDC dc);
	void layout_children();
	bool is_ready() const;
	void render_placeholder(CDCHandle dc, const CRect& rc) const;
	void update_header_label();
	void invalidate_header();
	void show_header_menu();
	void show_context_menu(CPoint screenPoint);
	void append_playlist_entries(HMENU menu, unsigned baseId, size_t maxItems);
	void append_lock_submenu(HMENU parentMenu, unsigned baseId);
	void append_setop_submenu(HMENU parentMenu);
	void append_setop_entries(HMENU menu, size_t opOffset);
	void run_set_operation(SetOperation op, size_t otherPlaylist);
	bool handle_own_menu_command(unsigned cmd);

	// --- members ---------------------------------------------------------------------------------
protected:
	// Must be protected for ui_element_impl_withpopup<> (ImplementBumpableElem) to work.
	const ui_element_instance_callback_ptr m_callback;

private:
	PlaylistConfig m_cfg;
	PlaylistBinding m_binding;
	FormatCache m_cache;
	std::vector<CompiledColumn> m_columns;
	std::vector<size_t> m_visibleCols; // list subitem index -> m_cfg.columns index
	CLockedPlaylistList m_list;

	size_t m_playlistIndex = kInvalidIndex;
	PlaylistGuid m_loadedGuid; // GUID of the playlist currently loaded in the list (null when none)
	size_t m_playingPlaylist = kInvalidIndex;
	size_t m_playingItem = kInvalidIndex;
	std::string m_lastElemLabel;
	bool m_syncingSelection = false;
	bool m_syncingFocus = false;
	bool m_internalReorder = false;
	bool m_internalRemove = false;
	bool m_suppressColumnSync = false;
	bool m_columnOrderCommitPending = false;
	bool m_hasEditContext = false;
	t_uint32 m_editContextId = 0;
	size_t m_editContextPlaylist = kInvalidIndex;
	bool m_pickerHover = false;
	bool m_headerPressed = false;
	bool m_trackingMouse = false;
	bool m_deferredRefreshPending = false;
	bool m_destroying = false;
	HWND m_columnsDialog = NULL;
	ui_selection_holder::ptr m_selectionHolder;
	DragSourceInfo m_dragSource;
	std::shared_ptr<LifetimeState> m_lifetime = std::make_shared<LifetimeState>();

	// Callbacks are declared last so they are destroyed before the list and other state they use.
	class PlaylistCallbackImpl : public playlist_callback_impl_base {
	public:
		explicit PlaylistCallbackImpl(CLockedPlaylistElement* owner);
		void on_items_added(t_size p_playlist, t_size p_start, metadb_handle_list_cref p_data, const bit_array&) override;
		void on_items_reordered(t_size p_playlist, const t_size* p_order, t_size p_count) override;
		void on_items_removed(t_size p_playlist, const bit_array& p_mask, t_size p_old_count, t_size p_new_count) override;
		void on_items_selection_change(t_size p_playlist, const bit_array& p_affected, const bit_array& p_state) override;
		void on_item_focus_change(t_size p_playlist, t_size, t_size p_to) override;
		void on_items_modified(t_size p_playlist, const bit_array& p_mask) override;
		void on_items_modified_fromplayback(t_size p_playlist, const bit_array& p_mask, play_control::t_display_level) override;
		void on_items_replaced(t_size p_playlist, const bit_array& p_mask, const pfc::list_base_const_t<t_on_items_replaced_entry>&) override;
		void on_item_ensure_visible(t_size p_playlist, t_size p_idx) override;
		void on_playlist_activate(t_size p_old, t_size p_new) override;
		void on_playlist_created(t_size p_index, const char*, t_size) override;
		void on_playlists_reorder(const t_size* p_order, t_size p_count) override;
		void on_playlists_removing(const bit_array& p_mask, t_size p_old_count, t_size p_new_count) override;
		void on_playlists_removed(const bit_array&, t_size, t_size) override;
		void on_playlist_renamed(t_size p_index, const char* p_new_name, t_size p_new_name_len) override;
		void on_default_format_changed() override;

	private:
		CLockedPlaylistElement* m_owner;
	};

	class PlaybackCallbackImpl : public play_callback_impl_base {
	public:
		explicit PlaybackCallbackImpl(CLockedPlaylistElement* owner);
		void on_playback_starting(play_control::t_track_command, bool) override;
		void on_playback_new_track(metadb_handle_ptr) override;
		void on_playback_stop(play_control::t_stop_reason) override;
		void on_playback_pause(bool) override;
		void on_playback_edited(metadb_handle_ptr) override;
		void on_playback_dynamic_info(const file_info&) override;
		void on_playback_dynamic_info_track(const file_info&) override;

	private:
		CLockedPlaylistElement* m_owner;
	};

	PlaylistCallbackImpl m_playlistCallback;
	PlaybackCallbackImpl m_playbackCallback;
};

} // namespace foo_playlists
