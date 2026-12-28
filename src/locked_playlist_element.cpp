#include "locked_playlist_element.h"

#include "column_library_store.h"
#include "columns_dialog.h"
#include "component_settings.h"

#include <helpers/atl-misc.h>
#include <libPPUI/CListControl-Cells.h>
#include <libPPUI/IDataObjectUtils.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <string>

namespace foo_playlists {

namespace {

const GUID kElementGuid = {0x7c1b5e4a, 0x2d3f, 0x4a6b, {0x9c, 0x8d, 0x1e, 0x2f, 0x3a, 0x4b, 0x5c, 0x6d}};

constexpr unsigned kPlaylistCallbackFlags =
    playlist_callback::flag_on_items_added | playlist_callback::flag_on_items_reordered |
    playlist_callback::flag_on_items_removed | playlist_callback::flag_on_items_selection_change |
    playlist_callback::flag_on_item_focus_change | playlist_callback::flag_on_items_modified |
    playlist_callback::flag_on_items_modified_fromplayback | playlist_callback::flag_on_items_replaced |
    playlist_callback::flag_on_item_ensure_visible | playlist_callback::flag_on_playlist_activate |
    playlist_callback::flag_on_playlist_created | playlist_callback::flag_on_playlists_reorder |
    playlist_callback::flag_on_playlists_removing | playlist_callback::flag_on_playlists_removed |
    playlist_callback::flag_on_playlist_renamed | playlist_callback::flag_on_playlist_locked |
    playlist_callback::flag_on_default_format_changed;

constexpr unsigned kPlaybackCallbackFlags =
    play_callback::flag_on_playback_starting | play_callback::flag_on_playback_new_track |
    play_callback::flag_on_playback_stop | play_callback::flag_on_playback_pause |
    play_callback::flag_on_playback_edited | play_callback::flag_on_playback_dynamic_info |
    play_callback::flag_on_playback_dynamic_info_track;

GUID to_guid(const PlaylistGuid& source) {
    static_assert(sizeof(GUID) == sizeof(PlaylistGuid), "GUID layout mismatch");
    GUID out;
    std::memcpy(&out, &source, sizeof(out));
    return out;
}

PlaylistGuid to_playlist_guid(const GUID& source) {
    PlaylistGuid out;
    std::memcpy(&out, &source, sizeof(out));
    return out;
}

COLORREF blend_color(COLORREF a, COLORREF b, double t) {
    auto mix = [t](int x, int y) -> int {
        const int v = static_cast<int>(std::lround(x + (y - x) * t));
        return (std::clamp)(v, 0, 255);
    };
    return RGB(mix(GetRValue(a), GetRValue(b)), mix(GetGValue(a), GetGValue(b)), mix(GetBValue(a), GetBValue(b)));
}

IndexMask to_index_mask(const pfc::bit_array& mask, size_t count) {
    IndexMask out(count, 0);
    for (size_t i = 0; i < count; ++i) {
        out[i] = mask.get(i) ? 1 : 0;
    }
    return out;
}

std::wstring utf8_to_wide(const std::string& text) {
    pfc::stringcvt::string_wide_from_utf8 converted(text.c_str(), text.size());
    return std::wstring(converted.get_ptr(), converted.length());
}

std::string playlist_name_of(size_t index) {
    pfc::string8 name;
    if (playlist_manager::get()->playlist_get_name(index, name)) return std::string(name.c_str());
    return std::string();
}

std::string display_playlist_name(size_t index) {
    const std::string name = playlist_name_of(index);
    return name.empty() ? std::string("(untitled)") : name;
}

const char* setop_symbol(SetOperation op) {
    switch (op) {
    case SetOperation::Union:
        return "\xE2\x88\xAA"; // U+222A ∪
    case SetOperation::Intersection:
        return "\xE2\x88\xA9"; // U+2229 ∩
    case SetOperation::Difference:
        return "\\";
    case SetOperation::SymmetricDifference:
        return "\xE2\x96\xB3"; // U+25B3 △
    }
    return "";
}

const char* setop_label(SetOperation op) {
    switch (op) {
    case SetOperation::Union:
        return "Union";
    case SetOperation::Intersection:
        return "Intersection";
    case SetOperation::Difference:
        return "Difference";
    case SetOperation::SymmetricDifference:
        return "Symmetric Difference";
    }
    return "";
}

// e.g. "Favorites ∪ Rock (Union)"
std::string build_setop_playlist_name(SetOperation op, const std::string& nameA, const std::string& nameB) {
    return nameA + " " + setop_symbol(op) + " " + nameB + " (" + setop_label(op) + ")";
}

std::string make_unique_playlist_name(const std::string& base) {
    auto pm = playlist_manager_v5::get();
    const size_t count = pm->get_playlist_count();
    const auto exists = [pm, count](const std::string& candidate) {
        for (size_t i = 0; i < count; ++i) {
            pfc::string8 name;
            if (pm->playlist_get_name(i, name) && candidate == name.c_str()) return true;
        }
        return false;
    };
    if (!exists(base)) return base;
    for (unsigned n = 2; n < 100000; ++n) {
        const std::string candidate = base + " (" + std::to_string(n) + ")";
        if (!exists(candidate)) return candidate;
    }
    return base + " (copy)";
}

// Private clipboard payload attached to our own drag data objects so a drop onto another view locked to the
// same playlist can turn into a reorder instead of an insert followed by a removal.
constexpr uint8_t kDragSourceFormatVersion = 1;
constexpr uint32_t kMaxDragSourceIndices = 1000000;

struct DragSourcePayload {
    PlaylistGuid playlist_guid;
    std::vector<size_t> indices;
};

UINT drag_source_clipboard_format() {
    static const UINT format = static_cast<UINT>(::RegisterClipboardFormatW(L"foo_playlists.drag_source.v1"));
    return format;
}

void append_u32_le(std::vector<uint8_t>& out, uint32_t value) {
    out.push_back(static_cast<uint8_t>(value & 0xFF));
    out.push_back(static_cast<uint8_t>((value >> 8) & 0xFF));
    out.push_back(static_cast<uint8_t>((value >> 16) & 0xFF));
    out.push_back(static_cast<uint8_t>((value >> 24) & 0xFF));
}

bool read_u32_le(const uint8_t* data, size_t size, size_t& offset, uint32_t& out) {
    if (offset > size || size - offset < 4) return false;
    out = static_cast<uint32_t>(data[offset]) | (static_cast<uint32_t>(data[offset + 1]) << 8) |
          (static_cast<uint32_t>(data[offset + 2]) << 16) | (static_cast<uint32_t>(data[offset + 3]) << 24);
    offset += 4;
    return true;
}

std::vector<uint8_t> encode_drag_source(const PlaylistGuid& guid, const std::vector<size_t>& indices) {
    static_assert(sizeof(PlaylistGuid) == 16, "PlaylistGuid must stay 16 bytes");
    if (indices.size() > kMaxDragSourceIndices) return {};
    for (size_t index : indices) {
        if (index > 0xFFFFFFFFu) return {};
    }
    std::vector<uint8_t> out;
    out.reserve(1 + sizeof(PlaylistGuid) + 4 + indices.size() * 4);
    out.push_back(kDragSourceFormatVersion);
    const size_t guidOffset = out.size();
    out.resize(guidOffset + sizeof(PlaylistGuid));
    std::memcpy(out.data() + guidOffset, &guid, sizeof(guid));
    append_u32_le(out, static_cast<uint32_t>(indices.size()));
    for (size_t index : indices) append_u32_le(out, static_cast<uint32_t>(index));
    return out;
}

bool decode_drag_source(const uint8_t* data, size_t size, DragSourcePayload& out) {
    if (data == nullptr || size < 1 + sizeof(PlaylistGuid) + 4) return false;
    if (data[0] != kDragSourceFormatVersion) return false;

    DragSourcePayload result;
    size_t offset = 1;
    std::memcpy(&result.playlist_guid, data + offset, sizeof(result.playlist_guid));
    offset += sizeof(result.playlist_guid);

    uint32_t count = 0;
    if (!read_u32_le(data, size, offset, count)) return false;
    if (count > kMaxDragSourceIndices) return false;
    if (static_cast<size_t>(count) > (size - offset) / 4) return false;
    result.indices.reserve(count);
    for (uint32_t i = 0; i < count; ++i) {
        uint32_t index = 0;
        if (!read_u32_le(data, size, offset, index)) return false;
        result.indices.push_back(index);
    }
    out = std::move(result);
    return true;
}

bool extract_drag_source(IDataObject* obj, DragSourcePayload& out) {
    if (obj == nullptr) return false;
    const UINT format = drag_source_clipboard_format();
    if (format == 0) return false;
    pfc::com_ptr_t<IDataObject> ptr(obj);
    pfc::array_t<t_uint8> blob;
    if (FAILED(IDataObjectUtils::ExtractDataObjectContent(ptr, format, blob))) return false;
    return decode_drag_source(blob.get_ptr(), blob.get_size(), out);
}

} // namespace

// ================================================================================================
// CLockedPlaylistList
// ================================================================================================

void CLockedPlaylistList::RenderBackground(CDCHandle dc, CRect const& rc) {
    Base::RenderBackground(dc, rc);
    if (GetItemCount() == 0 && m_owner != nullptr) {
        m_owner->render_placeholder(dc, rc);
    }
}

LRESULT CLockedPlaylistList::OnContextMenuMsg(UINT, WPARAM, LPARAM lParam, BOOL& bHandled) {
    bHandled = TRUE;
    CPoint pt(GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam));
    pt = GetContextMenuPoint(pt);
    if (m_owner != nullptr) m_owner->on_list_context_menu(pt);
    return 0;
}

LRESULT CLockedPlaylistList::OnFocusMsg(UINT msg, WPARAM, LPARAM, BOOL& bHandled) {
    if (m_owner != nullptr) m_owner->on_list_focus_changed(msg == WM_SETFOCUS);
    bHandled = FALSE; // let CListControlWithSelectionBase handle the focus redraw
    return 0;
}

bool CLockedPlaylistList::OnColumnHeaderDrag(t_size index, t_size newPos) {
    const size_t count = GetColumnCount();
    // Returning TRUE prevents the header control from applying its own automatic placement; we apply
    // the explicit order ourselves (or reject an invalid drop).
    if (count == 0 || index >= count || newPos >= count) return true;
    if (GetSubItemOrder(index) == newPos) return true;
    if (Base::OnColumnHeaderDrag(index, newPos) && m_owner != nullptr) {
        m_owner->on_column_order_dragged();
    }
    return true;
}

CListControl::cellType_t CLockedPlaylistList::GetCellType(size_t, size_t) const {
    return &PFC_SINGLETON(CListCell_TextColors);
}

bool CLockedPlaylistList::GetSubItemText(size_t item, size_t subItem, pfc::string_base& out) const {
    if (!Base::GetSubItemText(item, subItem, out)) return false;
    if (m_stripColorCodes) {
        pfc::string_formatter stripped;
        PaintUtils::TextOutColors_StripCodes(stripped, out);
        out = stripped;
    }
    return true;
}

size_t CLockedPlaylistList::EvalTypeFind() {
    pfc::vartoggle_t<bool> scope(m_stripColorCodes, true);
    return Base::EvalTypeFind();
}

// ================================================================================================
// Factory metadata
// ================================================================================================

GUID CLockedPlaylistElement::g_get_guid() { return kElementGuid; }

ui_element_config::ptr CLockedPlaylistElement::g_get_default_configuration() {
    PlaylistConfig config = make_default_config();
    config.columns = make_default_columns_from_library(load_column_library());
    const std::vector<uint8_t> blob = serialize_config(config);
    return ui_element_config::g_create(kElementGuid, blob.data(), static_cast<t_size>(blob.size()));
}

const char* CLockedPlaylistElement::g_get_description() {
    return "Playlist view locked to a specific playlist (persisted by GUID) or following the active playlist, "
           "with configurable title-format columns.";
}

// ================================================================================================
// Construction / destruction
// ================================================================================================

CLockedPlaylistElement::CLockedPlaylistElement(ui_element_config::ptr config, ui_element_instance_callback::ptr callback)
    : m_callback(callback),
      m_cfg(deserialize_config(config.is_valid() ? static_cast<const uint8_t*>(config->get_data()) : nullptr,
                               config.is_valid() ? config->get_data_size() : 0)),
      m_list(callback, static_cast<IListControlOwnerDataSource*>(this)),
      m_playlistCallback(this),
      m_playbackCallback(this) {
    m_lifetime->owner = this;
    if (m_cfg.columns.empty()) m_cfg.columns = make_default_columns();
    if (m_cfg.follow_active) {
        m_binding.enable_follow(kInvalidIndex);
    } else {
        m_binding.lock_to(m_cfg.locked_guid, m_cfg.locked_name_hint, kInvalidIndex);
    }
}

CLockedPlaylistElement::~CLockedPlaylistElement() {
    if (m_lifetime) m_lifetime->owner = nullptr;
    if (m_hWnd != NULL) {
        DestroyWindow();
    } else if (m_list.IsWindow()) {
        m_list.DestroyWindow();
    }
}

bool CLockedPlaylistElement::is_ready() const {
    return m_hWnd != NULL && !m_destroying && m_list.IsWindow();
}

size_t CLockedPlaylistElement::playlist_count() const {
    return playlist_manager::get()->get_playlist_count();
}

bool CLockedPlaylistElement::has_playlist() const {
    return m_playlistIndex != kInvalidIndex && m_playlistIndex < playlist_count();
}

int CLockedPlaylistElement::header_height() const {
    const int dpiY = m_list.IsWindow() ? static_cast<int>(m_list.GetDPI().cy) : 96;
    return (std::max)(MulDiv(24, dpiY, 96), 1);
}

CRect CLockedPlaylistElement::header_rect() const {
    CRect rc;
    GetClientRect(&rc);
    rc.bottom = (std::min)(static_cast<int>(rc.bottom), header_height());
    if (rc.bottom < rc.top) rc.bottom = rc.top;
    return rc;
}

CRect CLockedPlaylistElement::picker_rect() const {
    const CRect header = header_rect();
    const int w = (std::min)(header.Height() > 1 ? header.Height() - 1 : header.Height(), header.Width());
    return CRect(header.right - w, header.top, header.right, header.bottom - 1);
}

// ================================================================================================
// Window messages
// ================================================================================================

LRESULT CLockedPlaylistElement::OnCreate(UINT, WPARAM, LPARAM, BOOL& bHandled) {
    bHandled = TRUE;
    m_destroying = false;
    m_columnOrderCommitPending = false;

    CRect rcClient;
    GetClientRect(&rcClient);
    m_list.m_owner = this;
    CRect rcList(0, 0, (std::max)(rcClient.Width(), 1), (std::max)(rcClient.Height(), 1));
    // No WS_EX_STATICEDGE: the list must be seamless with the element like the built-in playlist view.
    if (!m_list.Create(m_hWnd, &rcList, nullptr, WS_CHILD | WS_VISIBLE | WS_CLIPSIBLINGS, 0)) {
        m_list.m_owner = nullptr;
        return -1;
    }
    m_list.SetPlaylistStyle();
    apply_fonts();

    m_selectionHolder = ui_selection_manager::get()->acquire();

    reconcile_binding_from_core();
    compile_columns();
    apply_columns_to_list();
    layout_children();
    reload_after_binding_change();

    // Seed the playing-row cache; does not repaint anything yet.
    {
        size_t pl = kInvalidIndex, idx = kInvalidIndex;
        if (playlist_manager::get()->get_playing_item_location(&pl, &idx)) {
            m_playingPlaylist = pl;
            m_playingItem = idx;
        }
    }
    return 0;
}

LRESULT CLockedPlaylistElement::OnDestroy(UINT, WPARAM, LPARAM, BOOL& bHandled) {
    bHandled = TRUE;
    if (m_lifetime) m_lifetime->owner = nullptr;
    m_destroying = true;
    m_dragSource = DragSourceInfo();
    m_columnOrderCommitPending = false;
    m_headerPressed = false;
    if (m_columnsDialog != NULL) {
        const HWND dialog = m_columnsDialog;
        m_columnsDialog = NULL;
        if (::IsWindow(dialog)) ::DestroyWindow(dialog);
    }
    release_edit_context();
    if (m_selectionHolder.is_valid()) m_selectionHolder.release();
    m_list.m_owner = nullptr;
    return 0;
}

LRESULT CLockedPlaylistElement::OnSize(UINT, WPARAM, LPARAM, BOOL& bHandled) {
    bHandled = TRUE;
    layout_children();
    Invalidate(FALSE);
    return 0;
}

LRESULT CLockedPlaylistElement::OnPaint(UINT, WPARAM, LPARAM, BOOL& bHandled) {
    bHandled = TRUE;
    PAINTSTRUCT ps;
    HDC hdc = ::BeginPaint(m_hWnd, &ps);
    if (hdc != NULL) {
        paint(hdc);
        ::EndPaint(m_hWnd, &ps);
    }
    return 0;
}

LRESULT CLockedPlaylistElement::OnEraseBkgnd(UINT, WPARAM, LPARAM, BOOL& bHandled) {
    bHandled = TRUE;
    return 1;
}

LRESULT CLockedPlaylistElement::OnLButtonDown(UINT, WPARAM, LPARAM lParam, BOOL& bHandled) {
    bHandled = TRUE;
    const CPoint pt(GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam));
    if (pt.y >= 0 && pt.y < header_height()) {
        m_headerPressed = true;
        SetCapture();
        if (m_list.IsWindow()) m_list.SetFocus();
    }
    return 0;
}

LRESULT CLockedPlaylistElement::OnLButtonUp(UINT, WPARAM, LPARAM lParam, BOOL& bHandled) {
    bHandled = TRUE;
    if (m_headerPressed) {
        m_headerPressed = false;
        if (GetCapture() == m_hWnd) ReleaseCapture();
        const CPoint pt(GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam));
        if (header_rect().PtInRect(pt)) {
            show_header_menu();
            if (m_list.IsWindow()) m_list.SetFocus();
        }
    }
    return 0;
}

LRESULT CLockedPlaylistElement::OnCaptureChanged(UINT, WPARAM, LPARAM, BOOL& bHandled) {
    bHandled = TRUE;
    m_headerPressed = false;
    return 0;
}

LRESULT CLockedPlaylistElement::OnMouseMove(UINT, WPARAM, LPARAM lParam, BOOL& bHandled) {
    bHandled = TRUE;
    const CPoint pt(GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam));
    const bool hover = picker_rect().PtInRect(pt) != FALSE;
    if (hover != m_pickerHover) {
        m_pickerHover = hover;
        CRect pr = picker_rect();
        pr.InflateRect(1, 1);
        InvalidateRect(&pr, FALSE);
    }
    if (!m_trackingMouse) {
        TRACKMOUSEEVENT tme = {};
        tme.cbSize = sizeof(tme);
        tme.dwFlags = TME_LEAVE;
        tme.hwndTrack = m_hWnd;
        if (::TrackMouseEvent(&tme)) m_trackingMouse = true;
    }
    return 0;
}

LRESULT CLockedPlaylistElement::OnMouseLeave(UINT, WPARAM, LPARAM, BOOL& bHandled) {
    bHandled = TRUE;
    m_trackingMouse = false;
    if (m_pickerHover) {
        m_pickerHover = false;
        CRect pr = picker_rect();
        pr.InflateRect(1, 1);
        InvalidateRect(&pr, FALSE);
    }
    return 0;
}

LRESULT CLockedPlaylistElement::OnSetFocus(UINT, WPARAM, LPARAM, BOOL& bHandled) {
    bHandled = TRUE;
    if (m_list.IsWindow()) m_list.SetFocus();
    return 0;
}

LRESULT CLockedPlaylistElement::OnDeferredRefresh(UINT, WPARAM, LPARAM, BOOL& bHandled) {
    bHandled = TRUE;
    m_deferredRefreshPending = false;
    if (is_ready()) {
        // Runs after CListControlOwnerData::RequestReorder/RequestRemoveSelection have applied the structural change
        // to the list; make the list selection/focus match the playlist state core settled on.
        sync_selection_from_playlist();
        refresh_selection_holder();
    }
    return 0;
}

LRESULT CLockedPlaylistElement::OnCommitColumnOrder(UINT, WPARAM, LPARAM, BOOL& bHandled) {
    bHandled = TRUE;
    commit_pending_column_order();
    return 0;
}

void CLockedPlaylistElement::layout_children() {
    if (!m_list.IsWindow()) return;
    CRect rc;
    GetClientRect(&rc);
    const int hh = header_height();
    const int width = (std::max)(0, rc.Width());
    const int height = (std::max)(0, rc.Height() - hh);
    m_list.SetWindowPos(nullptr, 0, hh, width, height, SWP_NOZORDER | SWP_NOACTIVATE);
}

void CLockedPlaylistElement::apply_fonts() {
    if (!m_list.IsWindow()) return;
    HFONT font = m_callback->query_font_ex(ui_font_playlists);
    if (font == NULL) font = m_callback->query_font_ex(ui_font_default);
    if (font != NULL) m_list.SetFont(font, true);
}

// ================================================================================================
// ui_element_instance plumbing
// ================================================================================================

void CLockedPlaylistElement::set_configuration(ui_element_config::ptr config) {
    m_columnOrderCommitPending = false;
    m_cfg = deserialize_config(config.is_valid() ? static_cast<const uint8_t*>(config->get_data()) : nullptr,
                               config.is_valid() ? config->get_data_size() : 0);
    if (m_cfg.columns.empty()) m_cfg.columns = make_default_columns();

    m_binding = PlaylistBinding();
    if (m_cfg.follow_active) {
        m_binding.enable_follow(kInvalidIndex);
    } else {
        m_binding.lock_to(m_cfg.locked_guid, m_cfg.locked_name_hint, kInvalidIndex);
    }
    reconcile_binding_from_core();
    compile_columns();
    apply_columns_to_list();
    reload_after_binding_change();
}

ui_element_config::ptr CLockedPlaylistElement::get_configuration() {
    commit_pending_column_order();
    persist_binding_to_config();
    const std::vector<uint8_t> blob = serialize_config(m_cfg);
    return ui_element_config::g_create(kElementGuid, blob.data(), static_cast<t_size>(blob.size()));
}

double CLockedPlaylistElement::get_focus_priority() { return 1.0; }

void CLockedPlaylistElement::set_default_focus() {
    if (m_list.IsWindow()) {
        m_list.SetFocus();
    } else {
        set_default_focus_fallback();
    }
}

void CLockedPlaylistElement::notify(const GUID& what, t_size, const void*, t_size) {
    if (what == ui_element_notify_colors_changed) {
        if (m_list.IsWindow()) {
            m_list.ui_colors_changed();
            m_list.Invalidate();
        }
        Invalidate(FALSE);
    } else if (what == ui_element_notify_font_changed) {
        apply_fonts();
        Invalidate(FALSE);
    } else if (what == ui_element_notify_edit_mode_changed) {
        Invalidate(FALSE);
    }
}

// ================================================================================================
// Edit-mode context menu
// ================================================================================================

namespace {

constexpr unsigned kEditIdFollow = 1;
constexpr unsigned kEditIdConfigure = 2;
constexpr unsigned kEditIdLockBase = 100;
constexpr unsigned kEditIdLockMax = 1000;

} // namespace

void CLockedPlaylistElement::edit_mode_context_menu_build(const POINT&, bool, HMENU menu, unsigned idBase) {
    if (menu == NULL) return;
    HMENU lockMenu = ::CreatePopupMenu();
    if (lockMenu != NULL) {
        // Keep the edit-mode id footprint small so it cannot collide with other elements' id ranges.
        append_playlist_entries(lockMenu, idBase + kEditIdLockBase, kEditIdLockMax);
        uAppendMenu(menu, MF_POPUP | MF_STRING, reinterpret_cast<UINT_PTR>(lockMenu), "Lock to Playlist");
    }
    const UINT followFlags = MF_STRING | (m_binding.follow_active() ? MF_CHECKED : 0);
    uAppendMenu(menu, followFlags, idBase + kEditIdFollow, "Follow Active Playlist");
    uAppendMenu(menu, MF_STRING, idBase + kEditIdConfigure, "Configure Columns\xE2\x80\xA6");
}

void CLockedPlaylistElement::edit_mode_context_menu_command(const POINT&, bool, unsigned id, unsigned idBase) {
    if (id < idBase) return;
    const unsigned offset = id - idBase;
    if (offset == kEditIdFollow) {
        set_follow_active(!m_binding.follow_active());
    } else if (offset == kEditIdConfigure) {
        open_columns_dialog();
    } else if (offset >= kEditIdLockBase && offset < kEditIdLockBase + kEditIdLockMax) {
        lock_to_playlist(offset - kEditIdLockBase);
    }
}

bool CLockedPlaylistElement::edit_mode_context_menu_get_description(unsigned id, unsigned idBase, pfc::string_base& out) {
    if (id < idBase) return false;
    const unsigned offset = id - idBase;
    if (offset == kEditIdFollow) {
        out = "Make this view follow the active playlist.";
        return true;
    }
    if (offset == kEditIdConfigure) {
        out = "Edit the columns shown by this view.";
        return true;
    }
    if (offset >= kEditIdLockBase && offset < kEditIdLockBase + kEditIdLockMax) {
        out = "Lock this view to the selected playlist.";
        return true;
    }
    return false;
}

// ================================================================================================
// Binding / playlist state
// ================================================================================================

void CLockedPlaylistElement::reconcile_binding_from_core() {
    auto pm = playlist_manager_v5::get();
    const size_t count = pm->get_playlist_count();
    if (m_binding.follow_active()) {
        size_t active = pm->get_active_playlist();
        if (active >= count) active = kInvalidIndex;
        m_binding.enable_follow(active);
    } else {
        const PlaylistGuid guid = m_binding.locked_guid();
        std::string hint = m_binding.name_hint();
        size_t found = kInvalidIndex;
        if (!guid.is_null()) {
            const size_t f = pm->find_playlist_by_guid(to_guid(guid));
            if (f != kInvalidIndex && f < count) {
                found = f;
                pfc::string8 name;
                if (pm->playlist_get_name(f, name)) hint = std::string(name.c_str());
            }
        }
        PlaylistBinding fresh;
        fresh.lock_to(guid, hint, found);
        m_binding = fresh;
    }
    persist_binding_to_config();
    m_playlistIndex = m_binding.playlist_index();
}

void CLockedPlaylistElement::reconcile_and_reload_if_changed() {
    const size_t oldIndex = m_playlistIndex;
    reconcile_binding_from_core();
    PlaylistGuid newGuid;
    if (has_playlist()) {
        newGuid = to_playlist_guid(playlist_manager_v5::get()->playlist_get_guid(m_playlistIndex));
    }
    if (newGuid == m_loadedGuid) {
        // Still bound to the same playlist (or to none), e.g. an unrelated playlist was created, moved or
        // removed; keep selection, focus, cache and scroll position untouched. Only the edit context (which is
        // keyed by playlist index) may need to follow an index shift.
        if (m_playlistIndex != oldIndex) refresh_edit_context_for_focus();
        return;
    }
    reload_after_binding_change();
}

void CLockedPlaylistElement::persist_binding_to_config() {
    m_cfg.follow_active = m_binding.follow_active();
    m_cfg.locked_guid = m_binding.locked_guid();
    m_cfg.locked_name_hint = m_binding.name_hint();
}

void CLockedPlaylistElement::reload_after_binding_change() {
    m_cache.clear();
    if (has_playlist()) {
        m_loadedGuid = to_playlist_guid(playlist_manager_v5::get()->playlist_get_guid(m_playlistIndex));
    } else {
        m_loadedGuid = PlaylistGuid{};
    }
    if (is_ready()) {
        {
            const bool prev = m_syncingSelection;
            m_syncingSelection = true;
            m_list.SetSelection(pfc::bit_array_true(), pfc::bit_array_val(false));
            m_syncingSelection = prev;
        }
        {
            const bool prev = m_syncingFocus;
            m_syncingFocus = true;
            m_list.SetFocusItem(SIZE_MAX);
            m_syncingFocus = prev;
        }
        m_list.ReloadData();
        sync_selection_from_playlist();
        m_list.Invalidate();
    }
    refresh_edit_context_for_focus();
    update_header_label();
    if (is_ready() && ::GetFocus() == m_list.m_hWnd) refresh_selection_holder();
}

void CLockedPlaylistElement::lock_to_playlist(size_t index) {
    auto pm = playlist_manager_v5::get();
    if (index >= pm->get_playlist_count()) return;
    const GUID guid = pm->playlist_get_guid(index);
    pfc::string8 name;
    pm->playlist_get_name(index, name);
    m_binding.lock_to(to_playlist_guid(guid), std::string(name.c_str()), index);
    persist_binding_to_config();
    m_playlistIndex = index;
    reload_after_binding_change();
    if (is_ready() && ::GetFocus() == m_list.m_hWnd) activate_bound_playlist();
}

void CLockedPlaylistElement::set_follow_active(bool follow) {
    auto pm = playlist_manager_v5::get();
    size_t active = pm->get_active_playlist();
    PlaylistGuid activeGuid;
    std::string activeName;
    if (active < pm->get_playlist_count()) {
        activeGuid = to_playlist_guid(pm->playlist_get_guid(active));
        activeName = playlist_name_of(active);
    } else {
        active = kInvalidIndex;
    }
    m_binding.set_follow_active(follow, activeGuid, activeName, active);
    persist_binding_to_config();
    m_playlistIndex = m_binding.playlist_index();
    reload_after_binding_change();
}

void CLockedPlaylistElement::insert_dropped_items(const PlaylistGuid& target_guid, size_t insert_index,
                                                  metadb_handle_list_cref items) {
    if (items.get_count() == 0 || target_guid.is_null()) return;
    auto pm = playlist_manager_v5::get();
    const size_t playlistCount = pm->get_playlist_count();
    const size_t target = pm->find_playlist_by_guid(to_guid(target_guid));
    if (target == kInvalidIndex || target >= playlistCount) return;
    if ((pm->playlist_lock_get_filter_mask(target) & playlist_lock::filter_add) != 0) return;

    const size_t itemCount = pm->playlist_get_item_count(target);
    if (insert_index == kInvalidIndex || insert_index > itemCount) insert_index = itemCount;
    pm->playlist_undo_backup(target);
    pm->playlist_insert_items(target, insert_index, items, pfc::bit_array_val(true));
}

void CLockedPlaylistElement::remove_dragged_source_items(const DragSourceInfo& info) {
    if (!info.valid || info.indices.empty() || info.item_count == 0 || info.playlist_guid.is_null()) return;
    auto pm = playlist_manager_v5::get();
    const size_t playlist = pm->find_playlist_by_guid(to_guid(info.playlist_guid));
    if (playlist == kInvalidIndex || playlist >= pm->get_playlist_count()) return;
    if ((pm->playlist_lock_get_filter_mask(playlist) & playlist_lock::filter_remove) != 0) return;
    // If the source playlist changed while the drag was in flight (e.g. another view of the same playlist
    // inserted something), the captured indices are stale; keep the source untouched rather than remove the
    // wrong rows.
    if (pm->playlist_get_item_count(playlist) != info.item_count) return;

    pfc::bit_array_bittable mask(info.item_count);
    bool any = false;
    for (size_t item : info.indices) {
        if (item < info.item_count) {
            mask.set(item, true);
            any = true;
        }
    }
    if (!any) return;

    pm->playlist_undo_backup(playlist);
    const bool prevSel = m_syncingSelection;
    const bool prevFocus = m_syncingFocus;
    m_syncingSelection = true;
    m_syncingFocus = true;
    const bool ok = pm->playlist_remove_items(playlist, mask);
    m_syncingSelection = prevSel;
    m_syncingFocus = prevFocus;
    if (ok && is_ready()) schedule_deferred_refresh();
}

void CLockedPlaylistElement::sync_selection_from_playlist() {
    if (!is_ready() || !has_playlist()) return;
    auto pm = playlist_manager::get();
    const size_t count = pm->playlist_get_item_count(m_playlistIndex);
    if (count != m_list.GetItemCount()) return;

    pfc::bit_array_bittable status(count);
    for (size_t i = 0; i < count; ++i) {
        status.set(i, pm->playlist_is_item_selected(m_playlistIndex, i));
    }

    const bool prevSel = m_syncingSelection;
    m_syncingSelection = true;
    m_list.SetSelection(pfc::bit_array_range(0, count), status);

    const size_t focus = pm->playlist_get_focus_item(m_playlistIndex);
    const size_t listFocus = m_list.GetFocusItem();
    if (listFocus != focus) {
        const bool prevFocus = m_syncingFocus;
        m_syncingFocus = true;
        m_list.SetFocusItem(focus);
        m_syncingFocus = prevFocus;
    }
    m_syncingSelection = prevSel;

    if (::GetFocus() == m_list.m_hWnd) refresh_selection_holder();
}

void CLockedPlaylistElement::push_selection_to_playlist() {
    if (!has_playlist()) return;
    auto pm = playlist_manager::get();
    const size_t count = pm->playlist_get_item_count(m_playlistIndex);
    if (count == 0) return;

    pfc::bit_array_bittable status(count);
    for (size_t i = 0; i < count; ++i) {
        status.set(i, m_list.IsItemSelected(i));
    }

    const bool prev = m_syncingSelection;
    m_syncingSelection = true;
    pm->playlist_set_selection(m_playlistIndex, pfc::bit_array_true(), status);
    m_syncingSelection = prev;
}

void CLockedPlaylistElement::activate_bound_playlist() {
    if (!activate_playlist_on_view_focus() || !has_playlist()) return;
    auto pm = playlist_manager::get();
    if (pm->get_active_playlist() == m_playlistIndex) return;
    pm->set_active_playlist(m_playlistIndex);
}

void CLockedPlaylistElement::push_focus_to_playlist() {
    if (!has_playlist()) return;
    auto pm = playlist_manager::get();
    // Playback follows cursor uses the active playlist's focus item; make the view's playlist active when
    // the user moves the cursor in it, as the built-in playlist view does.
    activate_bound_playlist();
    const size_t listFocus = m_list.GetFocusItem(); // SIZE_MAX when no item has focus, same sentinel as playlist_manager
    const size_t plFocus = pm->playlist_get_focus_item(m_playlistIndex);
    if (listFocus == plFocus) return;

    const bool prev = m_syncingFocus;
    m_syncingFocus = true;
    pm->playlist_set_focus_item(m_playlistIndex, listFocus);
    m_syncingFocus = prev;
}

void CLockedPlaylistElement::refresh_selection_holder() {
    if (!is_ready() || !m_selectionHolder.is_valid()) return;
    if (::GetFocus() != m_list.m_hWnd) return;

    metadb_handle_list items;
    if (has_playlist()) {
        playlist_manager::get()->playlist_get_selected_items(m_playlistIndex, items);
    }
    m_selectionHolder->set_selection_ex(items, contextmenu_item::caller_active_playlist_selection);
}

void CLockedPlaylistElement::refresh_edit_context_for_focus() {
    if (!m_list.IsWindow() || ::GetFocus() != m_list.m_hWnd) return;
    if (m_hasEditContext && m_editContextPlaylist == m_playlistIndex) return;
    release_edit_context();
    if (!has_playlist()) return;

    auto manager = ui_edit_context_manager::get();
    auto context = manager->create_playlist_context(m_playlistIndex);
    if (context.is_empty()) return;
    m_editContextId = manager->set_context(context);
    m_hasEditContext = true;
    m_editContextPlaylist = m_playlistIndex;
}

void CLockedPlaylistElement::release_edit_context() {
    if (m_hasEditContext) {
        ui_edit_context_manager::get()->unset_context(m_editContextId);
        m_hasEditContext = false;
        m_editContextId = 0;
    }
    m_editContextPlaylist = kInvalidIndex;
}

void CLockedPlaylistElement::schedule_deferred_refresh() {
    if (m_deferredRefreshPending || m_hWnd == NULL) return;
    m_deferredRefreshPending = true;
    PostMessage(kMsgDeferredRefresh);
}

void CLockedPlaylistElement::refresh_playing_rows() {
    if (!is_ready()) return;
    auto pm = playlist_manager::get();
    size_t pl = kInvalidIndex, idx = kInvalidIndex;
    if (!pm->get_playing_item_location(&pl, &idx)) {
        pl = kInvalidIndex;
        idx = kInvalidIndex;
    }
    auto touch = [this](size_t playlistIndex, size_t itemIndex) {
        if (playlistIndex == m_playlistIndex && playlistIndex != kInvalidIndex && itemIndex != kInvalidIndex &&
            itemIndex < m_list.GetItemCount()) {
            m_cache.invalidate_item(itemIndex);
            m_list.UpdateItem(itemIndex);
        }
    };
    touch(m_playingPlaylist, m_playingItem);
    touch(pl, idx);
    m_playingPlaylist = pl;
    m_playingItem = idx;
}

// ================================================================================================
// IListControlOwnerDataSource
// ================================================================================================

size_t CLockedPlaylistElement::listGetItemCount(ctx_t) {
    if (!has_playlist()) return 0;
    return playlist_manager::get()->playlist_get_item_count(m_playlistIndex);
}

pfc::string8 CLockedPlaylistElement::format_cell(size_t item, size_t subItem) {
    if (!has_playlist() || subItem >= m_visibleCols.size()) return pfc::string8();
    auto pm = playlist_manager::get();
    const size_t count = pm->playlist_get_item_count(m_playlistIndex);
    if (item >= count) return pfc::string8();

    const size_t columnIndex = m_visibleCols[subItem];
    if (columnIndex >= m_columns.size()) return pfc::string8();
    const CompiledColumn& column = m_columns[columnIndex];

    size_t playingPlaylist = kInvalidIndex, playingItem = kInvalidIndex;
    const bool isPlayingRow = pm->get_playing_item_location(&playingPlaylist, &playingItem) &&
                              playingPlaylist == m_playlistIndex && playingItem == item;

    if (column.spec.kind == ColumnKind::PlayingIndicator) {
        if (!isPlayingRow) return pfc::string8();
        return playback_control::get()->is_paused() ? "\xE2\x97\x8F" : "\xE2\x96\xB6"; // paused: U+25CF, playing: U+25B6
    }

    if (const std::string* cached = m_cache.find(item, subItem)) {
        return pfc::string8(cached->c_str());
    }

    pfc::string8 out;
    if (column.script.is_valid()) {
        titleformat_hook_impl_list hook(item, count);
        const playback_control::t_display_level level =
            isPlayingRow ? playback_control::display_level_all : playback_control::display_level_basic;
        pm->playlist_item_format_title(m_playlistIndex, item, &hook, out, column.script, nullptr, level);
    }
    // The playing row uses dynamic display level; do not cache it so timing/title updates stay live.
    if (!isPlayingRow) {
        m_cache.put(item, subItem, std::string(out.c_str(), out.length()));
    }
    return out;
}

pfc::string8 CLockedPlaylistElement::listGetSubItemText(ctx_t, size_t item, size_t subItem) {
    return format_cell(item, subItem);
}

pfc::string8 CLockedPlaylistElement::listGetAccText(ctx_t, size_t item) {
    pfc::string8 raw;
    bool found = false;
    for (size_t sub = 0; sub < m_visibleCols.size(); ++sub) {
        const size_t columnIndex = m_visibleCols[sub];
        if (columnIndex < m_columns.size() && m_columns[columnIndex].spec.kind == ColumnKind::TitleFormat) {
            raw = format_cell(item, sub);
            found = true;
            break;
        }
    }
    if (!found && !m_visibleCols.empty()) {
        raw = format_cell(item, 0);
    }
    pfc::string_formatter clean;
    PaintUtils::TextOutColors_StripCodes(clean, raw);
    return pfc::string8(clean.c_str(), clean.length());
}

bool CLockedPlaylistElement::listCanReorderItems(ctx_t) {
    if (!has_playlist()) return false;
    auto pm = playlist_manager::get();
    return (pm->playlist_lock_get_filter_mask(m_playlistIndex) & playlist_lock::filter_reorder) == 0;
}

bool CLockedPlaylistElement::listReorderItems(ctx_t, const size_t* order, size_t count) {
    if (!has_playlist() || order == nullptr || count != m_list.GetItemCount()) return false;
    if (!listCanReorderItems(nullptr)) return false;
    auto pm = playlist_manager::get();
    pm->playlist_undo_backup(m_playlistIndex);
    const bool prevSel = m_syncingSelection;
    const bool prevFocus = m_syncingFocus;
    m_syncingSelection = true;
    m_syncingFocus = true;
    m_internalReorder = true;
    const bool ok = pm->playlist_reorder_items(m_playlistIndex, order, count);
    m_internalReorder = false;
    m_syncingSelection = prevSel;
    m_syncingFocus = prevFocus;
    if (ok) schedule_deferred_refresh();
    return ok;
}

bool CLockedPlaylistElement::listRemoveItems(ctx_t, pfc::bit_array const& mask) {
    if (!has_playlist()) return false;
    auto pm = playlist_manager::get();
    if (pm->playlist_lock_get_filter_mask(m_playlistIndex) & playlist_lock::filter_remove) return false;
    pm->playlist_undo_backup(m_playlistIndex);
    const bool prevSel = m_syncingSelection;
    const bool prevFocus = m_syncingFocus;
    m_syncingSelection = true;
    m_syncingFocus = true;
    m_internalRemove = true;
    const bool ok = pm->playlist_remove_items(m_playlistIndex, mask);
    m_internalRemove = false;
    m_syncingSelection = prevSel;
    m_syncingFocus = prevFocus;
    if (ok) schedule_deferred_refresh();
    return ok;
}

void CLockedPlaylistElement::listItemAction(ctx_t, size_t item) {
    if (!has_playlist() || item >= m_list.GetItemCount()) return;
    activate_bound_playlist();
    playlist_manager::get()->playlist_execute_default_action(m_playlistIndex, item);
}

void CLockedPlaylistElement::listSelChanged(ctx_t) {
    if (!is_ready()) return;
    if (m_syncingSelection) {
        if (::GetFocus() == m_list.m_hWnd) refresh_selection_holder();
        return;
    }
    push_selection_to_playlist();
    if (::GetFocus() == m_list.m_hWnd) refresh_selection_holder();
}

void CLockedPlaylistElement::listFocusChanged(ctx_t) {
    if (!is_ready() || m_syncingFocus) return;
    push_focus_to_playlist();
}

void CLockedPlaylistElement::listColumnsChanged(ctx_t) {
    if (m_suppressColumnSync || !m_list.IsWindow()) return;
    const size_t visibleCount = (std::min)(m_visibleCols.size(), m_list.GetColumnCount());
    for (size_t sub = 0; sub < visibleCount; ++sub) {
        const size_t columnIndex = m_visibleCols[sub];
        if (columnIndex >= m_cfg.columns.size()) continue;
        const float widthF = m_list.GetColumnWidthF(sub);
        const long rounded = std::lround(widthF);
        const uint32_t clamped = clamp_column_width(static_cast<uint32_t>((std::max)(rounded, 0L)));
        m_cfg.columns[columnIndex].width_dpi96 = clamped;
    }
}

bool CLockedPlaylistElement::listKeyDown(ctx_t, UINT nChar, UINT nRepCnt, UINT nFlags) {
    (void)nRepCnt;
    (void)nFlags;
    if (!is_ready()) return false;

    const unsigned mods = GetHotkeyModifierFlags();
    if (nChar == VK_APPS && mods == 0) {
        const CPoint pt = m_list.GetContextMenuPoint(CPoint(-1, -1));
        show_context_menu(pt);
        return true;
    }
    switch (nChar) {
    case VK_UP:
    case VK_DOWN:
    case VK_LEFT:
    case VK_RIGHT:
    case VK_HOME:
    case VK_END:
    case VK_PRIOR:
    case VK_NEXT:
    case VK_RETURN:
    case VK_SPACE:
    case VK_DELETE:
        if (mods == 0) return false; // handled natively by the list control
        break;
    case 'A':
        if (mods == MOD_CONTROL) return false; // Select All is handled by the list control
        break;
    default:
        break;
    }

    t_uint32 keycode = static_cast<t_uint32>(nChar & 0xFF);
    if (mods & MOD_CONTROL) keycode |= (HOTKEYF_CONTROL << 8);
    if (mods & MOD_SHIFT) keycode |= (HOTKEYF_SHIFT << 8);
    if (mods & MOD_ALT) keycode |= (HOTKEYF_ALT << 8);
    if (mods & MOD_WIN) keycode |= (HOTKEYF_EXT << 8);

    auto shortcuts = keyboard_shortcut_manager_v2::get();
    if (shortcuts.is_empty()) return false;
    return shortcuts->process_keydown_simple(keycode);
}

void CLockedPlaylistElement::on_list_focus_changed(bool focused) {
    if (!is_ready()) return;
    if (focused) {
        activate_bound_playlist();
        refresh_edit_context_for_focus();
        refresh_selection_holder();
    } else {
        release_edit_context();
    }
}

// ================================================================================================
// Drag and drop
// ================================================================================================

uint32_t CLockedPlaylistElement::listQueryDragDropTypes(ctx_t) const {
    // Registered once when the list window is created; accept/drop handlers decide per drag whether the
    // current playlist state and the data object allow the drop.
    return CListControlWithSelectionBase::dragDrop_external;
}

DWORD CLockedPlaylistElement::listDragDropAccept(ctx_t, IDataObject* obj, bool& showDropMark) {
    showDropMark = false;
    if (obj == nullptr || !has_playlist()) return DROPEFFECT_NONE;

    auto pm = playlist_manager_v5::get();
    const uint32_t lockMask = pm->playlist_lock_get_filter_mask(m_playlistIndex);
    const PlaylistGuid currentGuid = to_playlist_guid(pm->playlist_get_guid(m_playlistIndex));

    DragSourcePayload payload;
    if (extract_drag_source(obj, payload) && payload.playlist_guid == currentGuid) {
        if ((lockMask & playlist_lock::filter_reorder) != 0) return DROPEFFECT_NONE;
        showDropMark = true;
        // Another view locked to the same playlist: the target handles the reorder itself, and the source
        // must not remove its rows afterwards.
        return DROPEFFECT_COPY;
    }

    if ((lockMask & playlist_lock::filter_add) != 0) return DROPEFFECT_NONE;

    auto ole = ole_interaction::get();
    if (ole.is_empty()) return DROPEFFECT_NONE;
    pfc::com_ptr_t<IDataObject> objPtr(obj);
    DWORD effect = DROPEFFECT_NONE;
    bool isNative = false;
    if (FAILED(ole->check_dataobject(objPtr, effect, isNative))) return DROPEFFECT_NONE;

    // Internal track drags may move rows out of the source playlist; external file/URL drags only copy.
    const DWORD allowed =
        isNative ? (DROPEFFECT_COPY | DROPEFFECT_MOVE) : (DROPEFFECT_COPY | DROPEFFECT_LINK);
    effect &= allowed;
    if (effect == DROPEFFECT_NONE) return DROPEFFECT_NONE;
    showDropMark = true;
    return effect;
}

pfc::com_ptr_t<IDataObject> CLockedPlaylistElement::listMakeDataObject(ctx_t) {
    m_dragSource = DragSourceInfo();
    if (!has_playlist()) return nullptr;

    auto pm = playlist_manager_v5::get();
    const size_t playlistCount = pm->playlist_get_item_count(m_playlistIndex);
    const size_t count = (std::min)(m_list.GetItemCount(), playlistCount);
    if (count == 0) return nullptr;

    pfc::bit_array_bittable selection(count);
    std::vector<size_t> indices;
    for (size_t i = 0; i < count; ++i) {
        if (m_list.IsItemSelected(i)) {
            selection.set(i, true);
            indices.push_back(i);
        }
    }
    if (indices.empty()) return nullptr;

    metadb_handle_list items;
    pm->playlist_get_items(m_playlistIndex, items, selection);
    if (items.get_count() == 0) return nullptr;

    auto ole = ole_interaction::get();
    if (ole.is_empty()) return nullptr;
    pfc::com_ptr_t<IDataObject> obj = ole->create_dataobject(items);
    if (obj.is_empty()) return nullptr;

    m_dragSource.playlist_guid = to_playlist_guid(pm->playlist_get_guid(m_playlistIndex));
    m_dragSource.indices = indices;
    m_dragSource.item_count = playlistCount;
    m_dragSource.valid = true;

    const std::vector<uint8_t> blob = encode_drag_source(m_dragSource.playlist_guid, m_dragSource.indices);
    if (!blob.empty()) {
        const UINT format = drag_source_clipboard_format();
        if (format != 0) {
            IDataObjectUtils::SetDataObjectContent(obj, format, DVASPECT_CONTENT, -1, blob.data(), blob.size());
        }
    }
    return obj;
}

void CLockedPlaylistElement::listOnDrop(ctx_t ctx, IDataObject* obj, CPoint pt) {
    if (ctx == nullptr || obj == nullptr || !has_playlist()) return;

    auto pm = playlist_manager_v5::get();
    const uint32_t lockMask = pm->playlist_lock_get_filter_mask(m_playlistIndex);
    const PlaylistGuid targetGuid = to_playlist_guid(pm->playlist_get_guid(m_playlistIndex));

    CPoint clientPt = pt;
    ::ScreenToClient(ctx->m_hWnd, &clientPt);
    size_t insertIndex = ctx->InsertIndexFromPoint(clientPt);
    const size_t listCount = ctx->GetItemCount();
    if (insertIndex == SIZE_MAX || insertIndex > listCount) insertIndex = listCount;

    DragSourcePayload payload;
    if (extract_drag_source(obj, payload) && payload.playlist_guid == targetGuid) {
        if ((lockMask & playlist_lock::filter_reorder) != 0) return;
        const size_t itemCount = pm->playlist_get_item_count(m_playlistIndex);
        if (itemCount != m_list.GetItemCount()) return;
        const std::vector<size_t> order = compute_drop_move_order(itemCount, payload.indices, insertIndex);
        if (order.empty()) return;

        pm->playlist_undo_backup(m_playlistIndex);
        const bool prevSel = m_syncingSelection;
        const bool prevFocus = m_syncingFocus;
        m_syncingSelection = true;
        m_syncingFocus = true;
        const bool ok = pm->playlist_reorder_items(m_playlistIndex, order.data(), order.size());
        m_syncingSelection = prevSel;
        m_syncingFocus = prevFocus;
        if (ok) schedule_deferred_refresh();
        return;
    }

    if ((lockMask & playlist_lock::filter_add) != 0) return;

    pfc::com_ptr_t<IDataObject> objPtr(obj);
    auto ole = ole_interaction::get();
    if (ole.is_empty()) return;

    // Internal foobar2000 payloads (tracks dragged from another playlist view) can be inserted synchronously
    // and in their original order, without incoming-item filtering.
    metadb_handle_list immediate;
    if (SUCCEEDED(ole->parse_dataobject_immediate(objPtr, immediate))) {
        if (immediate.get_count() > 0) insert_dropped_items(targetGuid, insertIndex, immediate);
        return;
    }

    // External files/URLs (Explorer, browser links, ...) are resolved on a worker thread; the callback comes
    // back on the main thread and inserts into the playlist that was dropped onto (looked up by GUID, since
    // indices may have shifted in the meantime).
    auto filter = playlist_incoming_item_filter_v2::get();
    if (filter.is_empty()) return;
    const t_uint32 flags =
        playlist_incoming_item_filter_v2::op_flag_background | playlist_incoming_item_filter_v2::op_flag_delay_ui;
    auto lifetime = m_lifetime;
    process_locations_notify::ptr notify = process_locations_notify::create(
        [lifetime, targetGuid, insertIndex](metadb_handle_list_cref items) {
            metadb_handle_list copy = items;
            fb2k::inMainThread([lifetime, targetGuid, insertIndex, copy]() {
                if (!lifetime || lifetime->owner == nullptr) return;
                lifetime->owner->insert_dropped_items(targetGuid, insertIndex, copy);
            });
        });
    filter->process_dropped_files_async(obj, flags, m_hWnd, notify);
}

DWORD CLockedPlaylistElement::listDragDropSourceEffects(ctx_t) {
    if (has_playlist()) {
        auto pm = playlist_manager::get();
        if ((pm->playlist_lock_get_filter_mask(m_playlistIndex) & playlist_lock::filter_remove) != 0) {
            return DROPEFFECT_COPY;
        }
    }
    return DROPEFFECT_COPY | DROPEFFECT_MOVE;
}

void CLockedPlaylistElement::listDragDropSourceSucceeded(ctx_t, DWORD effect) {
    DragSourceInfo info = std::move(m_dragSource);
    m_dragSource = DragSourceInfo();
    if ((effect & DROPEFFECT_MOVE) == 0) return;
    remove_dragged_source_items(info);
}

// ================================================================================================
// Playlist callbacks
// ================================================================================================

void CLockedPlaylistElement::handle_items_added(size_t playlist, size_t start, size_t count) {
    if (playlist != m_playlistIndex || !is_ready()) return;
    auto pm = playlist_manager::get();
    const size_t newCount = pm->playlist_get_item_count(playlist);
    const size_t oldCount = newCount >= count ? newCount - count : 0;
    m_cache.on_items_added(start, count);
    m_list.OnItemsInsertedEx(pfc::bit_array_range(start, count, true), oldCount, newCount, false);
    sync_selection_from_playlist();
    update_header_label();
}

void CLockedPlaylistElement::handle_items_reordered(size_t playlist, const size_t* order, size_t count) {
    if (playlist != m_playlistIndex || !is_ready()) return;
    m_cache.on_items_reordered(order, count);
    if (m_internalReorder) {
        // CListControlOwnerData::RequestReorder calls m_list.OnItemsReordered() right after listReorderItems() returns.
        return;
    }
    m_list.OnItemsReordered(order, count);
    sync_selection_from_playlist();
}

void CLockedPlaylistElement::handle_items_removed(size_t playlist, const pfc::bit_array& mask, size_t oldCount, size_t newCount) {
    if (playlist != m_playlistIndex || !is_ready()) return;
    const IndexMask indexMask = to_index_mask(mask, oldCount);
    m_cache.on_items_removed(indexMask, oldCount, newCount);
    update_header_label();
    if (m_internalRemove) {
        // CListControlOwnerData::RequestRemoveSelection calls m_list.OnItemsRemoved() right after listRemoveItems() returns;
        // selection holder refresh is posted from schedule_deferred_refresh().
        return;
    }
    m_list.OnItemsRemoved(mask, oldCount);
    sync_selection_from_playlist();
}

void CLockedPlaylistElement::handle_selection_change(size_t playlist, const pfc::bit_array& affected, const pfc::bit_array& state) {
    if (playlist != m_playlistIndex || !is_ready() || m_syncingSelection) return;
    const bool prev = m_syncingSelection;
    m_syncingSelection = true;
    m_list.SetSelection(affected, state);
    m_syncingSelection = prev;
}

void CLockedPlaylistElement::handle_focus_change(size_t playlist, size_t to) {
    if (playlist != m_playlistIndex || !is_ready() || m_syncingFocus) return;
    const size_t target = to;
    if (m_list.GetFocusItem() == target) return;
    const bool prev = m_syncingFocus;
    m_syncingFocus = true;
    m_list.SetFocusItem(target);
    m_syncingFocus = prev;
    if (::GetFocus() == m_list.m_hWnd && target != SIZE_MAX && target < m_list.GetItemCount()) {
        m_list.EnsureItemVisible(target, false);
    }
}

void CLockedPlaylistElement::handle_items_modified(size_t playlist, const pfc::bit_array& mask) {
    if (playlist != m_playlistIndex || !is_ready()) return;
    const size_t count = m_list.GetItemCount();
    m_cache.invalidate_mask(to_index_mask(mask, count), count);
    m_list.UpdateItems(mask);
}

void CLockedPlaylistElement::handle_items_replaced(size_t playlist, const pfc::bit_array& mask) {
    handle_items_modified(playlist, mask);
}

void CLockedPlaylistElement::handle_item_ensure_visible(size_t playlist, size_t idx) {
    if (playlist != m_playlistIndex || !is_ready()) return;
    if (::GetFocus() == m_list.m_hWnd && idx < m_list.GetItemCount()) {
        m_list.EnsureItemVisible(idx, true);
    }
}

void CLockedPlaylistElement::handle_playlist_activate(size_t, size_t) {
    if (!is_ready()) return;
    if (!m_binding.follow_active()) return;
    reconcile_and_reload_if_changed();
}

void CLockedPlaylistElement::handle_playlist_created(size_t) {
    if (!is_ready()) return;
    reconcile_and_reload_if_changed();
}

void CLockedPlaylistElement::handle_playlists_reorder(const size_t*, size_t) {
    if (!is_ready()) return;
    reconcile_and_reload_if_changed();
}

void CLockedPlaylistElement::handle_playlists_removing(const pfc::bit_array& mask, size_t oldCount, size_t newCount) {
    if (!is_ready()) return;
    m_binding.on_playlists_removing(to_index_mask(mask, oldCount), oldCount, newCount);
    m_playlistIndex = m_binding.playlist_index();
}

void CLockedPlaylistElement::handle_playlists_removed() {
    if (!is_ready()) return;
    reconcile_and_reload_if_changed();
}

void CLockedPlaylistElement::handle_playlist_renamed(size_t index, const char* name, size_t len) {
    if (!is_ready()) return;
    if (index != m_playlistIndex) return;
    std::string newName;
    if (name != nullptr) newName.assign(name, strnlen(name, len));
    m_binding.on_playlist_renamed(index, newName);
    persist_binding_to_config();
    update_header_label();
}

void CLockedPlaylistElement::handle_default_format_changed() {
    m_cache.clear();
    if (is_ready()) m_list.Invalidate();
}

void CLockedPlaylistElement::handle_playback_changed() {
    refresh_playing_rows();
}

// Callback adapters

CLockedPlaylistElement::PlaylistCallbackImpl::PlaylistCallbackImpl(CLockedPlaylistElement* owner)
    : playlist_callback_impl_base(kPlaylistCallbackFlags), m_owner(owner) {}

void CLockedPlaylistElement::PlaylistCallbackImpl::on_items_added(t_size p_playlist, t_size p_start,
                                                                  metadb_handle_list_cref p_data, const bit_array&) {
    m_owner->handle_items_added(p_playlist, p_start, p_data.get_count());
}

void CLockedPlaylistElement::PlaylistCallbackImpl::on_items_reordered(t_size p_playlist, const t_size* p_order, t_size p_count) {
    m_owner->handle_items_reordered(p_playlist, p_order, p_count);
}

void CLockedPlaylistElement::PlaylistCallbackImpl::on_items_removed(t_size p_playlist, const bit_array& p_mask,
                                                                    t_size p_old_count, t_size p_new_count) {
    m_owner->handle_items_removed(p_playlist, p_mask, p_old_count, p_new_count);
}

void CLockedPlaylistElement::PlaylistCallbackImpl::on_items_selection_change(t_size p_playlist, const bit_array& p_affected,
                                                                             const bit_array& p_state) {
    m_owner->handle_selection_change(p_playlist, p_affected, p_state);
}

void CLockedPlaylistElement::PlaylistCallbackImpl::on_item_focus_change(t_size p_playlist, t_size, t_size p_to) {
    m_owner->handle_focus_change(p_playlist, p_to);
}

void CLockedPlaylistElement::PlaylistCallbackImpl::on_items_modified(t_size p_playlist, const bit_array& p_mask) {
    m_owner->handle_items_modified(p_playlist, p_mask);
}

void CLockedPlaylistElement::PlaylistCallbackImpl::on_items_modified_fromplayback(t_size p_playlist, const bit_array& p_mask,
                                                                                  play_control::t_display_level) {
    m_owner->handle_items_modified(p_playlist, p_mask);
}

void CLockedPlaylistElement::PlaylistCallbackImpl::on_items_replaced(
    t_size p_playlist, const bit_array& p_mask, const pfc::list_base_const_t<t_on_items_replaced_entry>&) {
    m_owner->handle_items_replaced(p_playlist, p_mask);
}

void CLockedPlaylistElement::PlaylistCallbackImpl::on_item_ensure_visible(t_size p_playlist, t_size p_idx) {
    m_owner->handle_item_ensure_visible(p_playlist, p_idx);
}

void CLockedPlaylistElement::PlaylistCallbackImpl::on_playlist_activate(t_size p_old, t_size p_new) {
    m_owner->handle_playlist_activate(p_old, p_new);
}

void CLockedPlaylistElement::PlaylistCallbackImpl::on_playlist_created(t_size p_index, const char*, t_size) {
    m_owner->handle_playlist_created(p_index);
}

void CLockedPlaylistElement::PlaylistCallbackImpl::on_playlists_reorder(const t_size* p_order, t_size p_count) {
    m_owner->handle_playlists_reorder(p_order, p_count);
}

void CLockedPlaylistElement::PlaylistCallbackImpl::on_playlists_removing(const bit_array& p_mask, t_size p_old_count,
                                                                         t_size p_new_count) {
    m_owner->handle_playlists_removing(p_mask, p_old_count, p_new_count);
}

void CLockedPlaylistElement::PlaylistCallbackImpl::on_playlists_removed(const bit_array&, t_size, t_size) {
    m_owner->handle_playlists_removed();
}

void CLockedPlaylistElement::PlaylistCallbackImpl::on_playlist_renamed(t_size p_index, const char* p_new_name,
                                                                      t_size p_new_name_len) {
    m_owner->handle_playlist_renamed(p_index, p_new_name, p_new_name_len);
}

void CLockedPlaylistElement::PlaylistCallbackImpl::on_default_format_changed() {
    m_owner->handle_default_format_changed();
}

CLockedPlaylistElement::PlaybackCallbackImpl::PlaybackCallbackImpl(CLockedPlaylistElement* owner)
    : play_callback_impl_base(kPlaybackCallbackFlags), m_owner(owner) {}

void CLockedPlaylistElement::PlaybackCallbackImpl::on_playback_starting(play_control::t_track_command, bool) {
    m_owner->handle_playback_changed();
}

void CLockedPlaylistElement::PlaybackCallbackImpl::on_playback_new_track(metadb_handle_ptr) {
    m_owner->handle_playback_changed();
}

void CLockedPlaylistElement::PlaybackCallbackImpl::on_playback_stop(play_control::t_stop_reason) {
    m_owner->handle_playback_changed();
}

void CLockedPlaylistElement::PlaybackCallbackImpl::on_playback_pause(bool) {
    m_owner->handle_playback_changed();
}

void CLockedPlaylistElement::PlaybackCallbackImpl::on_playback_edited(metadb_handle_ptr) {
    m_owner->handle_playback_changed();
}

void CLockedPlaylistElement::PlaybackCallbackImpl::on_playback_dynamic_info(const file_info&) {
    m_owner->handle_playback_changed();
}

void CLockedPlaylistElement::PlaybackCallbackImpl::on_playback_dynamic_info_track(const file_info&) {
    m_owner->handle_playback_changed();
}

// ================================================================================================
// Columns
// ================================================================================================

void CLockedPlaylistElement::compile_columns() {
    m_columns.clear();
    m_columns.reserve(m_cfg.columns.size());
    auto compiler = titleformat_compiler::get();
    pfc::string8 imported;
    for (const ColumnSpec& spec : m_cfg.columns) {
        CompiledColumn compiled;
        compiled.spec = spec;
        if (spec.kind == ColumnKind::TitleFormat && compiler.is_valid()) {
            PaintUtils::TextOutColors_ImportScript(imported, spec.format.c_str());
            if (!compiler->compile(compiled.script, imported.c_str())) {
                compiled.script.release();
            }
        }
        m_columns.push_back(std::move(compiled));
    }
}

void CLockedPlaylistElement::apply_columns_to_list() {
    if (!m_list.IsWindow()) return;
    m_suppressColumnSync = true;
    if (!m_list.IsHeaderEnabled()) m_list.InitializeHeaderCtrl(HDS_FULLDRAG | HDS_DRAGDROP);
    m_list.ResetColumns(false);
    m_visibleCols.clear();
    for (size_t i = 0; i < m_columns.size(); ++i) {
        const ColumnSpec& spec = m_columns[i].spec;
        if (!spec.visible) continue;
        DWORD align = HDF_LEFT;
        if (spec.alignment == ColumnAlignment::Right) align = HDF_RIGHT;
        else if (spec.alignment == ColumnAlignment::Center) align = HDF_CENTER;
        const uint32_t width = clamp_column_width(spec.width_dpi96);
        m_list.AddColumnEx(spec.title.c_str(), width, align, true);
        m_visibleCols.push_back(i);
    }
    if (m_visibleCols.empty()) {
        m_list.OnViewAreaChanged();
    }
    m_suppressColumnSync = false;
    m_cache.clear();
    m_list.Invalidate();
}

void CLockedPlaylistElement::on_column_order_dragged() {
    if (!is_ready() || m_columnOrderCommitPending) return;
    m_columnOrderCommitPending = true;
    if (!PostMessage(kMsgCommitColumnOrder)) m_columnOrderCommitPending = false;
}

void CLockedPlaylistElement::commit_pending_column_order() {
    if (!m_columnOrderCommitPending) return;
    m_columnOrderCommitPending = false;
    if (!is_ready() || !m_list.IsHeaderEnabled()) return;

    const size_t visibleCount = m_visibleCols.size();
    if (visibleCount == 0) return;
    std::vector<size_t> displayOrder(visibleCount, kInvalidIndex);
    for (size_t subItem = 0; subItem < visibleCount; ++subItem) {
        const size_t pos = m_list.GetSubItemOrder(subItem);
        if (pos >= visibleCount || displayOrder[pos] != kInvalidIndex) return;
        displayOrder[pos] = subItem;
    }
    if (!apply_visible_column_order(m_cfg.columns, displayOrder)) return;
    compile_columns();
    apply_columns_to_list();
}

void CLockedPlaylistElement::commit_columns(const std::vector<ColumnSpec>& columns) {
    m_cfg.columns = columns;
    if (m_cfg.columns.empty()) m_cfg.columns = make_default_columns();
    compile_columns();
    apply_columns_to_list();
}

void CLockedPlaylistElement::open_columns_dialog() {
    if (m_columnsDialog != NULL && ::IsWindow(m_columnsDialog)) {
        if (::IsIconic(m_columnsDialog)) ::ShowWindow(m_columnsDialog, SW_RESTORE);
        ::ShowWindow(m_columnsDialog, SW_SHOW);
        ::SetForegroundWindow(m_columnsDialog);
        return;
    }
    m_columnsDialog = NULL;

    ColumnLibrary library = load_column_library();
    std::vector<ColumnSpec> pending = m_cfg.columns;
    link_columns_to_library(library, pending);

    // Own the modeless dialog by the top-level foobar2000 window so it stays on top of the app.
    HWND owner = ::GetAncestor(m_hWnd, GA_ROOT);
    if (owner == NULL) owner = m_hWnd;

    std::weak_ptr<LifetimeState> lifetime = m_lifetime;
    CColumnsDialog* dialog = fb2k::newDialogEx<CColumnsDialog>(
        owner, pending, library,
        [lifetime](const std::vector<ColumnSpec>& columns, const ColumnLibrary& updated) {
            auto state = lifetime.lock();
            CLockedPlaylistElement* self = state ? state->owner : nullptr;
            if (self == nullptr) return;
            ColumnLibrary libraryCopy = updated;
            std::vector<ColumnSpec> columnsCopy = columns;
            sync_library_from_columns(libraryCopy, columnsCopy);
            save_column_library(libraryCopy);
            self->commit_columns(columnsCopy);
        },
        [lifetime](HWND hwnd) {
            auto state = lifetime.lock();
            CLockedPlaylistElement* self = state ? state->owner : nullptr;
            if (self == nullptr) return;
            if (self->m_columnsDialog == hwnd) self->m_columnsDialog = NULL;
            if (self->m_list.IsWindow()) self->m_list.SetFocus();
        });
    m_columnsDialog = dialog->m_hWnd;
}

// ================================================================================================
// Header bar painting
// ================================================================================================

std::string CLockedPlaylistElement::build_header_label() const {
    auto pm = playlist_manager_v5::get();
    const size_t count = pm->get_playlist_count();
    const bool bound = m_playlistIndex != kInvalidIndex && m_playlistIndex < count;

    if (m_binding.follow_active()) {
        std::string text = "Active: ";
        if (bound) {
            const std::string name = playlist_name_of(m_playlistIndex);
            text += name.empty() ? "(untitled)" : name;
            const size_t tracks = pm->playlist_get_item_count(m_playlistIndex);
            text += " (" + std::to_string(tracks) + (tracks == 1 ? " track)" : " tracks)");
        } else {
            text += "(none)";
        }
        return text;
    }

    if (bound) {
        const std::string name = playlist_name_of(m_playlistIndex);
        const size_t tracks = pm->playlist_get_item_count(m_playlistIndex);
        return (name.empty() ? std::string("(untitled)") : name) + " (" + std::to_string(tracks) +
               (tracks == 1 ? " track)" : " tracks)");
    }

    if (m_binding.is_missing()) {
        std::string text = m_binding.name_hint().empty() ? std::string("Locked playlist") : m_binding.name_hint();
        text += " (missing)";
        return text;
    }
    return "No playlist selected";
}

void CLockedPlaylistElement::invalidate_header() {
    if (m_hWnd == NULL) return;
    CRect rc = header_rect();
    rc.InflateRect(0, 0, 0, 1);
    InvalidateRect(&rc, FALSE);
}

void CLockedPlaylistElement::update_header_label() {
    const std::string label = build_header_label();
    if (label != m_lastElemLabel) {
        m_lastElemLabel = label;
        if (m_callback.is_valid()) m_callback->set_elem_label(this, label.c_str());
    }
    invalidate_header();
}

void CLockedPlaylistElement::paint(HDC hdc) {
    CRect rcClient;
    GetClientRect(&rcClient);
    if (rcClient.IsRectEmpty()) return;

    const COLORREF bg = m_callback->query_std_color(ui_color_background);
    const COLORREF fg = m_callback->query_std_color(ui_color_text);
    const bool dark = m_callback->is_dark_mode();

    // Whole-client background (the child list paints its own area, but this avoids flashes on resize).
    CRect rcAll = rcClient;
    HBRUSH bgBrush = ::CreateSolidBrush(bg);
    if (bgBrush != NULL) {
        ::FillRect(hdc, &rcAll, bgBrush);
        ::DeleteObject(bgBrush);
    }

    CRect rcHeader = header_rect();
    if (rcHeader.IsRectEmpty()) return;

    const COLORREF headerBg = dark ? blend_color(bg, RGB(255, 255, 255), 0.07) : blend_color(bg, RGB(0, 0, 0), 0.06);
    HBRUSH headerBrush = ::CreateSolidBrush(headerBg);
    if (headerBrush != NULL) {
        ::FillRect(hdc, &rcHeader, headerBrush);
        ::DeleteObject(headerBrush);
    }

    const SIZE dpi = m_list.IsWindow() ? m_list.GetDPI() : SIZE{96, 96};

    // Bottom divider line.
    CRect rcLine = rcHeader;
    rcLine.top = (std::max)(rcLine.bottom - 1, rcLine.top);
    const COLORREF lineColor = blend_color(headerBg, fg, 0.22);
    HBRUSH lineBrush = ::CreateSolidBrush(lineColor);
    if (lineBrush != NULL) {
        ::FillRect(hdc, &rcLine, lineBrush);
        ::DeleteObject(lineBrush);
    }

    // Picker button.
    CRect rcPicker = picker_rect();
    if (m_pickerHover && !rcPicker.IsRectEmpty()) {
        const COLORREF hoverColor = blend_color(headerBg, fg, 0.16);
        HBRUSH hoverBrush = ::CreateSolidBrush(hoverColor);
        if (hoverBrush != NULL) {
            ::FillRect(hdc, &rcPicker, hoverBrush);
            ::DeleteObject(hoverBrush);
        }
    }

    const HFONT font = m_callback->query_font_ex(ui_font_default);
    SelectObjectScope fontScope(hdc, font != NULL ? font : static_cast<HGDIOBJ>(::GetStockObject(DEFAULT_GUI_FONT)));
    const int prevMode = ::SetBkMode(hdc, TRANSPARENT);

    // Picker glyph: U+25BE (down-pointing small triangle).
    {
        const COLORREF prevColor = ::SetTextColor(hdc, fg);
        CRect rcGlyph = rcPicker;
        ::DrawTextW(hdc, L"\x25BE", 1, &rcGlyph, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
        ::SetTextColor(hdc, prevColor);
    }

    // Label: locked playlist name and track count, or missing/follow-active/unlocked state.
    {
        const std::string label = build_header_label();
        const bool muted = m_binding.is_missing() || (!m_binding.follow_active() && !has_playlist());
        const COLORREF textColor = muted ? blend_color(headerBg, fg, 0.6) : fg;
        const COLORREF prevColor = ::SetTextColor(hdc, textColor);

        CRect rcLabel = rcHeader;
        rcLabel.right = rcPicker.left;
        rcLabel.bottom = (std::max)(rcLabel.bottom - 1, rcLabel.top);
        const int pad = MulDiv(8, dpi.cx, 96);
        rcLabel.left += pad;
        rcLabel.right -= pad;
        if (rcLabel.right > rcLabel.left) {
            const std::wstring wide = utf8_to_wide(label);
            ::DrawTextW(hdc, wide.c_str(), static_cast<int>(wide.length()), &rcLabel,
                        DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
        }
        ::SetTextColor(hdc, prevColor);
    }

    ::SetBkMode(hdc, prevMode);
}

void CLockedPlaylistElement::render_placeholder(CDCHandle dc, const CRect&) const {
    CRect rcClient;
    GetClientRect(&rcClient);
    if (rcClient.IsRectEmpty()) return;

    std::string message;
    if (m_binding.follow_active()) {
        message = "No active playlist. Click the header to choose a playlist.";
    } else if (m_binding.is_missing()) {
        if (m_binding.name_hint().empty()) {
            message = "Locked playlist not found. Click the header to choose a playlist.";
        } else {
            message = "Locked playlist \"" + m_binding.name_hint() + "\" not found. Click the header to choose a playlist.";
        }
    } else {
        message = "No playlist selected. Click the header to choose a playlist.";
    }

    const COLORREF bg = m_callback->query_std_color(ui_color_background);
    const COLORREF fg = m_callback->query_std_color(ui_color_text);
    const COLORREF textColor = blend_color(bg, fg, 0.55);

    const SIZE dpi = m_list.IsWindow() ? m_list.GetDPI() : SIZE{96, 96};
    HDC hdc = dc;
    const HFONT font = m_callback->query_font_ex(ui_font_default);
    SelectObjectScope fontScope(hdc, font != NULL ? font : static_cast<HGDIOBJ>(::GetStockObject(DEFAULT_GUI_FONT)));
    const int prevMode = ::SetBkMode(hdc, TRANSPARENT);
    const COLORREF prevColor = ::SetTextColor(hdc, textColor);

    CRect rcText = rcClient;
    rcText.DeflateRect(MulDiv(16, dpi.cx, 96), MulDiv(12, dpi.cy, 96));
    const std::wstring wide = utf8_to_wide(message);
    ::DrawTextW(hdc, wide.c_str(), static_cast<int>(wide.length()), &rcText,
                DT_CENTER | DT_VCENTER | DT_WORDBREAK | DT_NOPREFIX);

    ::SetTextColor(hdc, prevColor);
    ::SetBkMode(hdc, prevMode);
}

// ================================================================================================
// Menus
// ================================================================================================

void CLockedPlaylistElement::append_playlist_entries(HMENU menu, unsigned baseId, size_t maxItems) {
    auto pm = playlist_manager_v5::get();
    const size_t count = pm->get_playlist_count();
    const size_t limit = (std::min)(count, maxItems);
    for (size_t i = 0; i < limit; ++i) {
        const std::string name = playlist_name_of(i);
        UINT flags = MF_STRING;
        if (!m_binding.follow_active() && i == m_playlistIndex) flags |= MF_CHECKED;
        uAppendMenu(menu, flags, static_cast<UINT_PTR>(baseId + static_cast<unsigned>(i)),
                    name.empty() ? "(untitled)" : name.c_str());
    }
    if (count == 0) {
        uAppendMenu(menu, MF_STRING | MF_GRAYED, 0, "(no playlists)");
    }
}

void CLockedPlaylistElement::append_lock_submenu(HMENU parentMenu, unsigned baseId) {
    HMENU lockMenu = ::CreatePopupMenu();
    if (lockMenu == NULL) return;
    append_playlist_entries(lockMenu, baseId, kIdPlaylistLockMax);
    uAppendMenu(parentMenu, MF_POPUP | MF_STRING, reinterpret_cast<UINT_PTR>(lockMenu), "Lock to Playlist");
}

void CLockedPlaylistElement::append_setop_entries(HMENU menu, size_t opOffset) {
    auto pm = playlist_manager_v5::get();
    const size_t count = (std::min)(pm->get_playlist_count(), static_cast<size_t>(kIdSetOpMaxPlaylists));
    for (size_t i = 0; i < count; ++i) {
        if (i == m_playlistIndex) continue; // a playlist cannot be combined with itself
        const std::string name = playlist_name_of(i);
        const unsigned id = kIdSetOpBase + static_cast<unsigned>(opOffset) * kIdSetOpStride + static_cast<unsigned>(i);
        uAppendMenu(menu, MF_STRING, id, name.empty() ? "(untitled)" : name.c_str());
    }
}

void CLockedPlaylistElement::append_setop_submenu(HMENU parentMenu) {
    if (!has_playlist()) return;
    auto pm = playlist_manager_v5::get();
    if (pm->get_playlist_count() < 2) return; // no other playlist to combine with

    HMENU setMenu = ::CreatePopupMenu();
    if (setMenu == NULL) return;
    const SetOperation ops[] = {SetOperation::Union, SetOperation::Intersection, SetOperation::Difference,
                                SetOperation::SymmetricDifference};
    for (size_t i = 0; i < static_cast<size_t>(std::size(ops)); ++i) {
        HMENU opMenu = ::CreatePopupMenu();
        if (opMenu == NULL) continue;
        append_setop_entries(opMenu, i);
        uAppendMenu(setMenu, MF_POPUP | MF_STRING, reinterpret_cast<UINT_PTR>(opMenu), setop_label(ops[i]));
    }
    uAppendMenu(parentMenu, MF_POPUP | MF_STRING, reinterpret_cast<UINT_PTR>(setMenu), "Set Operations");
}

void CLockedPlaylistElement::run_set_operation(SetOperation op, size_t otherPlaylist) {
    if (!has_playlist()) return;
    auto pm = playlist_manager_v5::get();
    const size_t count = pm->get_playlist_count();
    if (otherPlaylist >= count || otherPlaylist == m_playlistIndex) return;

    metadb_handle_list handlesA, handlesB;
    pm->playlist_get_all_items(m_playlistIndex, handlesA);
    pm->playlist_get_all_items(otherPlaylist, handlesB);

    std::vector<std::string> pathsA;
    std::vector<std::string> pathsB;
    pathsA.reserve(handlesA.get_count());
    for (size_t i = 0; i < handlesA.get_count(); ++i) pathsA.emplace_back(handlesA[i]->get_path());
    pathsB.reserve(handlesB.get_count());
    for (size_t i = 0; i < handlesB.get_count(); ++i) pathsB.emplace_back(handlesB[i]->get_path());

    const std::vector<SetOpPick> picks = compute_set_operation(op, pathsA, pathsB);
    metadb_handle_list result;
    for (const SetOpPick& pick : picks) {
        const metadb_handle_list& source = pick.from_b ? handlesB : handlesA;
        if (pick.index < source.get_count()) result.add_item(source[pick.index]);
    }

    const std::string baseName = build_setop_playlist_name(op, display_playlist_name(m_playlistIndex), display_playlist_name(otherPlaylist));
    const std::string uniqueName = make_unique_playlist_name(baseName);

    // Create the playlist first and then insert the items; create_playlist_ex() dereferences its sideInfo reader
    // in the core and crashes when passed null, so the plain create + insert pair is used instead.
    const size_t newIndex = pm->create_playlist(uniqueName.c_str(), SIZE_MAX, SIZE_MAX);
    if (newIndex == SIZE_MAX) {
        popup_message::g_show("Could not create the result playlist.", "Playlists");
        return;
    }
    if (result.get_count() > 0) {
        pm->playlist_insert_items(newIndex, 0, result, pfc::bit_array_val(false));
    }
    pm->set_active_playlist(newIndex);
    if (m_list.IsWindow()) m_list.SetFocus();
}

bool CLockedPlaylistElement::handle_own_menu_command(unsigned cmd) {
    if (cmd == kIdFollowActive) {
        set_follow_active(!m_binding.follow_active());
        return true;
    }
    if (cmd == kIdConfigureColumns) {
        open_columns_dialog();
        return true;
    }
    if (cmd >= kIdPlaylistLockBase && cmd < kIdPlaylistLockBase + kIdPlaylistLockMax) {
        lock_to_playlist(cmd - kIdPlaylistLockBase);
        return true;
    }
    if (cmd >= kIdSetOpBase && cmd < kIdSetOpBase + 4 * kIdSetOpStride) {
        const unsigned rel = cmd - kIdSetOpBase;
        const unsigned op = rel / kIdSetOpStride;
        const size_t other = rel % kIdSetOpStride;
        if (op <= static_cast<unsigned>(SetOperation::SymmetricDifference)) {
            run_set_operation(static_cast<SetOperation>(op), other);
        }
        return true;
    }
    return false;
}

void CLockedPlaylistElement::show_header_menu() {
    CMenu menu;
    if (!menu.CreatePopupMenu()) return;

    append_playlist_entries(menu.m_hMenu, kIdPlaylistLockBase, kIdPlaylistLockMax);
    menu.AppendMenu(MF_SEPARATOR);
    const UINT followFlags = MF_STRING | (m_binding.follow_active() ? MF_CHECKED : 0);
    uAppendMenu(menu.m_hMenu, followFlags, kIdFollowActive, "Follow Active Playlist");
    uAppendMenu(menu.m_hMenu, MF_STRING, kIdConfigureColumns, "Configure Columns\xE2\x80\xA6");

    const CRect picker = picker_rect();
    CPoint pt(picker.left, picker.bottom + 1);
    ClientToScreen(&pt);

    int cmd = 0;
    {
        CMenuDescriptionMap descriptions(m_hWnd);
        descriptions.Set(kIdFollowActive, "Make this view follow the active playlist.");
        descriptions.Set(kIdConfigureColumns, "Edit the columns shown by this view.");
        cmd = menu.TrackPopupMenuEx(TPM_LEFTALIGN | TPM_TOPALIGN | TPM_RIGHTBUTTON | TPM_NONOTIFY | TPM_RETURNCMD,
                                    pt.x, pt.y, descriptions, nullptr);
    }
    if (cmd != 0) {
        handle_own_menu_command(static_cast<unsigned>(cmd));
    }
}

void CLockedPlaylistElement::show_context_menu(CPoint screenPoint) {
    auto pm = playlist_manager::get();

    metadb_handle_list items;
    if (has_playlist()) {
        const size_t count = (std::min)(m_list.GetItemCount(), pm->playlist_get_item_count(m_playlistIndex));
        pfc::bit_array_bittable selection(count);
        size_t selectedCount = 0;
        for (size_t i = 0; i < count; ++i) {
            const bool selected = m_list.IsItemSelected(i);
            selection.set(i, selected);
            if (selected) ++selectedCount;
        }
        if (selectedCount > 0) {
            pm->playlist_get_items(m_playlistIndex, items, selection);
        }
    }

    contextmenu_manager::ptr manager;
    contextmenu_manager::g_create(manager);
    const unsigned viewFlags =
        ((::GetKeyState(VK_SHIFT) & 0x8000) != 0) ? contextmenu_manager::flag_view_full : contextmenu_manager::flag_view_reduced;
    const unsigned cmFlags = contextmenu_manager::flag_show_shortcuts | contextmenu_manager::flag_show_shortcuts_global | viewFlags;
    if (manager.is_valid() && items.get_count() > 0) {
        manager->init_context_ex(items, cmFlags, contextmenu_item::caller_active_playlist_selection);
    }
    const bool hasManagerMenu = manager.is_valid() && manager->get_root() != nullptr;

    CMenu menu;
    if (!menu.CreatePopupMenu()) return;

    if (hasManagerMenu) {
        contextmenu_manager::win32_build_menu(menu.m_hMenu, manager->get_root(), static_cast<int>(kContextMenuBase),
                                              static_cast<int>(kContextMenuMax));
        menu.AppendMenu(MF_SEPARATOR);
    }
    append_lock_submenu(menu.m_hMenu, kIdPlaylistLockBase);
    append_setop_submenu(menu.m_hMenu);
    const UINT followFlags = MF_STRING | (m_binding.follow_active() ? MF_CHECKED : 0);
    uAppendMenu(menu.m_hMenu, followFlags, kIdFollowActive, "Follow Active Playlist");
    uAppendMenu(menu.m_hMenu, MF_STRING, kIdConfigureColumns, "Configure Columns\xE2\x80\xA6");

    int cmd = 0;
    {
        CMenuDescriptionHybrid descriptions(m_hWnd);
        if (hasManagerMenu) {
            descriptions.SetCM(manager, kContextMenuBase, kContextMenuBase + kContextMenuMax);
        }
        descriptions.Set(kIdFollowActive, "Make this view follow the active playlist.");
        descriptions.Set(kIdConfigureColumns, "Edit the columns shown by this view.");
        cmd = menu.TrackPopupMenuEx(TPM_LEFTALIGN | TPM_TOPALIGN | TPM_RIGHTBUTTON | TPM_NONOTIFY | TPM_RETURNCMD,
                                    screenPoint.x, screenPoint.y, descriptions, nullptr);
    }
    if (cmd == 0) return;

    if (cmd >= static_cast<int>(kContextMenuBase) && cmd < static_cast<int>(kContextMenuBase + kContextMenuMax)) {
        if (hasManagerMenu) manager->execute_by_id(static_cast<unsigned>(cmd) - kContextMenuBase);
        return;
    }
    handle_own_menu_command(static_cast<unsigned>(cmd));
}

void CLockedPlaylistElement::on_list_context_menu(CPoint screenPoint) {
    show_context_menu(screenPoint);
}

} // namespace foo_playlists
