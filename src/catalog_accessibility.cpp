#include "catalog_accessibility.hpp"

#include <oleauto.h>
#include <uiautomationcore.h>
#include <uiautomationclient.h>
#include <uiautomationcoreapi.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <mutex>
#include <new>
#include <utility>

namespace ds3 {

namespace {
constexpr double no_scroll = -1.0;
}

struct CatalogAccessibility::State {
    struct Page {
        std::wstring name;
        std::vector<CatalogAccessibleRow> rows;
    };

    struct Snapshot {
        HWND list{}, recipient{};
        UINT message{};
        unsigned revision{};
        std::shared_ptr<const Page> page;
        CatalogAccessibleView view;

        int count() const { return page ? static_cast<int>(page->rows.size()) : 0; }
        int last_top() const { return std::max(0, count() - std::max(1, view.page_rows)); }
        bool contains(int row) const { return row >= 0 && row < count(); }
        bool in_view(int row) const {
            return view.visible && (row < 0 || (row >= view.top &&
                   view.row_height > 0 && (row - view.top) * view.row_height < view.height));
        }
    };

    std::mutex mutex;
    Snapshot current;

    Snapshot snapshot() {
        const std::scoped_lock lock(mutex);
        return current;
    }
};

class CatalogAccessibility::Provider final : public IRawElementProviderSimple,
    public IRawElementProviderFragment, public IRawElementProviderFragmentRoot,
    public ISelectionProvider, public ISelectionItemProvider, public IScrollProvider, public IScrollItemProvider {
public:
    static Provider* create(const std::shared_ptr<State>& state, int row = -1, unsigned revision = 0, Provider* root = nullptr) {
        auto* provider = new (std::nothrow) Provider(state, row, revision, root);
        if (!provider) return nullptr;
        if (FAILED(CoCreateFreeThreadedMarshaler(static_cast<IRawElementProviderSimple*>(provider), &provider->marshal_))) {
            provider->Release();
            return nullptr;
        }
        return provider;
    }

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void** result) override {
        if (!result) return E_POINTER;
        *result = nullptr;
        if (iid == __uuidof(IUnknown) || iid == __uuidof(IRawElementProviderSimple))
            *result = static_cast<IRawElementProviderSimple*>(this);
        else if (iid == __uuidof(IRawElementProviderFragment))
            *result = static_cast<IRawElementProviderFragment*>(this);
        else if (row_ < 0 && iid == __uuidof(IRawElementProviderFragmentRoot))
            *result = static_cast<IRawElementProviderFragmentRoot*>(this);
        else if (row_ < 0 && iid == __uuidof(ISelectionProvider))
            *result = static_cast<ISelectionProvider*>(this);
        else if (row_ < 0 && iid == __uuidof(IScrollProvider))
            *result = static_cast<IScrollProvider*>(this);
        else if (row_ >= 0 && iid == __uuidof(ISelectionItemProvider))
            *result = static_cast<ISelectionItemProvider*>(this);
        else if (row_ >= 0 && iid == __uuidof(IScrollItemProvider))
            *result = static_cast<IScrollItemProvider*>(this);
        else if (iid == __uuidof(IMarshal) && marshal_)
            return marshal_->QueryInterface(iid, result);
        if (!*result) return E_NOINTERFACE;
        AddRef();
        return S_OK;
    }

    ULONG STDMETHODCALLTYPE AddRef() override { return ++references_; }
    ULONG STDMETHODCALLTYPE Release() override {
        const ULONG count = --references_;
        if (!count) delete this;
        return count;
    }

    HRESULT STDMETHODCALLTYPE get_ProviderOptions(ProviderOptions* value) override {
        *value = static_cast<ProviderOptions>(ProviderOptions_ServerSideProvider | ProviderOptions_UseComThreading);
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE get_HostRawElementProvider(IRawElementProviderSimple** value) override {
        *value = nullptr;
        const auto snapshot = state_->snapshot();
        if (!valid(snapshot)) return UIA_E_ELEMENTNOTAVAILABLE;
        return row_ < 0 ? UiaHostProviderFromHwnd(snapshot.list, value) : S_OK;
    }

    HRESULT STDMETHODCALLTYPE GetPatternProvider(PATTERNID id, IUnknown** value) override {
        *value = nullptr;
        if (!valid(state_->snapshot())) return UIA_E_ELEMENTNOTAVAILABLE;
        if (row_ < 0 && id == UIA_SelectionPatternId) *value = static_cast<ISelectionProvider*>(this);
        if (row_ < 0 && id == UIA_ScrollPatternId) *value = static_cast<IScrollProvider*>(this);
        if (row_ >= 0 && id == UIA_SelectionItemPatternId) *value = static_cast<ISelectionItemProvider*>(this);
        if (row_ >= 0 && id == UIA_ScrollItemPatternId) *value = static_cast<IScrollItemProvider*>(this);
        if (*value) AddRef();
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE GetPropertyValue(PROPERTYID id, VARIANT* value) override {
        VariantInit(value);
        const auto snapshot = state_->snapshot();
        if (!valid(snapshot)) return UIA_E_ELEMENTNOTAVAILABLE;
        const auto* item = row_ >= 0 ? &snapshot.page->rows[static_cast<std::size_t>(row_)] : nullptr;
        switch (id) {
        case UIA_ControlTypePropertyId:
            value->vt = VT_I4;
            value->lVal = item ? UIA_ListItemControlTypeId : UIA_ListControlTypeId;
            return S_OK;
        case UIA_NamePropertyId: return string_property(value, item ? item->name.c_str() : snapshot.page->name.c_str());
        case UIA_ItemTypePropertyId: if (item) return string_property(value, item->category.c_str()); break;
        case UIA_AutomationIdPropertyId: return string_property(value, item ? item->id.c_str() : L"113");
        case UIA_IsKeyboardFocusablePropertyId:
        case UIA_IsEnabledPropertyId: return bool_property(value, snapshot.view.enabled);
        case UIA_HasKeyboardFocusPropertyId:
            return bool_property(value, snapshot.view.has_focus && (item ? snapshot.view.focused == row_ : snapshot.view.focused < 0));
        case UIA_IsOffscreenPropertyId: return bool_property(value, !snapshot.in_view(row_));
        case UIA_IsControlElementPropertyId:
        case UIA_IsContentElementPropertyId: return bool_property(value, true);
        case UIA_ProviderDescriptionPropertyId: return string_property(value, L"Dark Souls III Trainer catalog");
        }
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE Navigate(NavigateDirection direction, IRawElementProviderFragment** value) override {
        *value = nullptr;
        const auto snapshot = state_->snapshot();
        if (!valid(snapshot)) return UIA_E_ELEMENTNOTAVAILABLE;
        switch (direction) {
        case NavigateDirection_Parent: if (row_ >= 0) return make(-1, snapshot, value); break;
        case NavigateDirection_FirstChild: if (row_ < 0 && snapshot.count()) return make(0, snapshot, value); break;
        case NavigateDirection_LastChild:
            if (row_ < 0 && snapshot.count()) return make(snapshot.count() - 1, snapshot, value);
            break;
        case NavigateDirection_NextSibling:
            if (row_ >= 0 && snapshot.contains(row_ + 1)) return make(row_ + 1, snapshot, value);
            break;
        case NavigateDirection_PreviousSibling: if (row_ > 0) return make(row_ - 1, snapshot, value); break;
        }
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE GetRuntimeId(SAFEARRAY** value) override {
        *value = nullptr;
        if (!valid(state_->snapshot())) return UIA_E_ELEMENTNOTAVAILABLE;
        if (row_ < 0) return S_OK;
        LONG ids[]{UiaAppendRuntimeId, static_cast<LONG>(revision_), row_};
        auto* array = SafeArrayCreateVector(VT_I4, 0, 3);
        if (!array) return E_OUTOFMEMORY;
        for (LONG i = 0; i < 3; ++i) SafeArrayPutElement(array, &i, &ids[i]);
        *value = array;
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE get_BoundingRectangle(UiaRect* value) override {
        const auto snapshot = state_->snapshot();
        *value = {};
        if (!valid(snapshot)) return UIA_E_ELEMENTNOTAVAILABLE;
        *value = rectangle(snapshot, row_);
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE GetEmbeddedFragmentRoots(SAFEARRAY** value) override {
        *value = nullptr;
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE SetFocus() override {
        return post(row_ < 0 ? CatalogAccessibleAction::focus_list : CatalogAccessibleAction::focus_row, row_);
    }

    HRESULT STDMETHODCALLTYPE get_FragmentRoot(IRawElementProviderFragmentRoot** value) override {
        *value = nullptr;
        const auto snapshot = state_->snapshot();
        if (!valid(snapshot)) return UIA_E_ELEMENTNOTAVAILABLE;
        return make(-1, snapshot, value);
    }

    HRESULT STDMETHODCALLTYPE ElementProviderFromPoint(double x, double y, IRawElementProviderFragment** value) override {
        *value = nullptr;
        const auto snapshot = state_->snapshot();
        if (!valid(snapshot)) return UIA_E_ELEMENTNOTAVAILABLE;
        const auto area = rectangle(snapshot, -1);
        if (x < area.left || x >= area.left + area.width || y < area.top || y >= area.top + area.height) return S_OK;
        const int row = snapshot.view.row_height ? snapshot.view.top + static_cast<int>(y - area.top) / snapshot.view.row_height : -1;
        return make(snapshot.contains(row) ? row : -1, snapshot, value);
    }

    HRESULT STDMETHODCALLTYPE GetFocus(IRawElementProviderFragment** value) override {
        *value = nullptr;
        const auto snapshot = state_->snapshot();
        if (!valid(snapshot)) return UIA_E_ELEMENTNOTAVAILABLE;
        if (!snapshot.view.has_focus) return S_OK;
        return make(snapshot.contains(snapshot.view.focused) ? snapshot.view.focused : -1, snapshot, value);
    }

    HRESULT STDMETHODCALLTYPE GetSelection(SAFEARRAY** value) override {
        *value = nullptr;
        const auto snapshot = state_->snapshot();
        if (!valid(snapshot)) return UIA_E_ELEMENTNOTAVAILABLE;
        const bool has_item = snapshot.contains(snapshot.view.selected);
        auto* array = SafeArrayCreateVector(VT_UNKNOWN, 0, has_item ? 1 : 0);
        if (!array) return E_OUTOFMEMORY;
        if (has_item) {
            IRawElementProviderSimple* item{};
            const HRESULT created = make(snapshot.view.selected, snapshot, &item);
            LONG i = 0;
            const HRESULT stored = SUCCEEDED(created) ? SafeArrayPutElement(array, &i, item) : created;
            if (item) item->Release();
            if (FAILED(stored)) {
                SafeArrayDestroy(array);
                return stored;
            }
        }
        *value = array;
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE get_CanSelectMultiple(BOOL* value) override { *value = FALSE; return S_OK; }
    HRESULT STDMETHODCALLTYPE get_IsSelectionRequired(BOOL* value) override { *value = FALSE; return S_OK; }

    HRESULT STDMETHODCALLTYPE Select() override { return post(CatalogAccessibleAction::select_row, row_); }
    HRESULT STDMETHODCALLTYPE AddToSelection() override {
        const auto snapshot = state_->snapshot();
        if (!valid(snapshot)) return UIA_E_ELEMENTNOTAVAILABLE;
        if (snapshot.view.selected >= 0 && snapshot.view.selected != row_) return UIA_E_INVALIDOPERATION;
        return Select();
    }
    HRESULT STDMETHODCALLTYPE RemoveFromSelection() override { return post(CatalogAccessibleAction::clear_selection, row_); }
    HRESULT STDMETHODCALLTYPE get_IsSelected(BOOL* value) override {
        *value = FALSE;
        const auto snapshot = state_->snapshot();
        if (!valid(snapshot)) return UIA_E_ELEMENTNOTAVAILABLE;
        *value = snapshot.view.selected == row_;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE get_SelectionContainer(IRawElementProviderSimple** value) override {
        *value = nullptr;
        const auto snapshot = state_->snapshot();
        if (!valid(snapshot)) return UIA_E_ELEMENTNOTAVAILABLE;
        return make(-1, snapshot, value);
    }

    HRESULT STDMETHODCALLTYPE ScrollIntoView() override { return post(CatalogAccessibleAction::reveal_row, row_); }
    HRESULT STDMETHODCALLTYPE Scroll(ScrollAmount horizontal, ScrollAmount vertical) override {
        if (horizontal != ScrollAmount_NoAmount) return UIA_E_INVALIDOPERATION;
        const auto snapshot = state_->snapshot();
        if (!valid(snapshot)) return UIA_E_ELEMENTNOTAVAILABLE;
        const int page = std::max(1, snapshot.view.page_rows);
        int delta{};
        switch (vertical) {
        case ScrollAmount_NoAmount: return S_OK;
        case ScrollAmount_LargeDecrement: delta = -page; break;
        case ScrollAmount_SmallDecrement: delta = -1; break;
        case ScrollAmount_LargeIncrement: delta = page; break;
        case ScrollAmount_SmallIncrement: delta = 1; break;
        default: return E_INVALIDARG;
        }
        if (!snapshot.last_top()) return UIA_E_INVALIDOPERATION;
        return post(CatalogAccessibleAction::scroll_to, std::clamp(snapshot.view.top + delta, 0, snapshot.last_top()), snapshot);
    }

    HRESULT STDMETHODCALLTYPE SetScrollPercent(double horizontal, double vertical) override {
        if (horizontal != no_scroll) return UIA_E_INVALIDOPERATION;
        if (vertical == no_scroll) return S_OK;
        if (!std::isfinite(vertical) || vertical < 0 || vertical > 100) return E_INVALIDARG;
        const auto snapshot = state_->snapshot();
        if (!valid(snapshot)) return UIA_E_ELEMENTNOTAVAILABLE;
        if (!snapshot.last_top()) return UIA_E_INVALIDOPERATION;
        const auto top = static_cast<int>(std::lround(vertical * snapshot.last_top() / 100.0));
        return post(CatalogAccessibleAction::scroll_to, top, snapshot);
    }

    HRESULT STDMETHODCALLTYPE get_HorizontallyScrollable(BOOL* value) override { *value = FALSE; return S_OK; }
    HRESULT STDMETHODCALLTYPE get_HorizontalScrollPercent(double* value) override { *value = no_scroll; return S_OK; }
    HRESULT STDMETHODCALLTYPE get_HorizontalViewSize(double* value) override { *value = 100; return S_OK; }
    HRESULT STDMETHODCALLTYPE get_VerticallyScrollable(BOOL* value) override {
        *value = FALSE;
        const auto snapshot = state_->snapshot();
        if (!valid(snapshot)) return UIA_E_ELEMENTNOTAVAILABLE;
        *value = snapshot.last_top() > 0;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE get_VerticalScrollPercent(double* value) override {
        *value = no_scroll;
        const auto snapshot = state_->snapshot();
        if (!valid(snapshot)) return UIA_E_ELEMENTNOTAVAILABLE;
        if (snapshot.last_top()) *value = std::clamp(100.0 * snapshot.view.top / snapshot.last_top(), 0.0, 100.0);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE get_VerticalViewSize(double* value) override {
        *value = 100;
        const auto snapshot = state_->snapshot();
        if (!valid(snapshot)) return UIA_E_ELEMENTNOTAVAILABLE;
        if (snapshot.last_top()) *value = 100.0 * snapshot.view.page_rows / snapshot.count();
        return S_OK;
    }

private:
    Provider(const std::shared_ptr<State>& state, int row, unsigned revision, Provider* root)
        : state_(state), row_(row), revision_(revision), root_(root) {
        if (root_) root_->AddRef();
    }

    ~Provider() {
        if (marshal_) marshal_->Release();
        if (root_) root_->Release();
    }

    bool valid(const State::Snapshot& snapshot) const {
        return snapshot.list && snapshot.page &&
               (row_ < 0 || (revision_ == snapshot.revision && snapshot.contains(row_)));
    }

    template<class Interface>
    HRESULT make(int row, const State::Snapshot& snapshot, Interface** value) {
        auto* root = root_ ? root_ : this;
        auto* provider = row < 0 ? root : create(state_, row, snapshot.revision, root);
        if (!provider) return E_OUTOFMEMORY;
        if (row < 0) provider->AddRef();
        *value = static_cast<Interface*>(provider);
        return S_OK;
    }

    HRESULT post(CatalogAccessibleAction action, int row) const { return post(action, row, state_->snapshot()); }

    HRESULT post(CatalogAccessibleAction action, int row, const State::Snapshot& snapshot) const {
        if (!valid(snapshot)) return UIA_E_ELEMENTNOTAVAILABLE;
        if (!snapshot.view.enabled || !snapshot.view.visible) return UIA_E_ELEMENTNOTENABLED;
        const LPARAM command = MAKELPARAM(static_cast<WORD>(row), static_cast<WORD>(action));
        return PostMessageW(snapshot.recipient, snapshot.message, snapshot.revision, command) ? S_OK : UIA_E_ELEMENTNOTAVAILABLE;
    }

    static HRESULT bool_property(VARIANT* value, bool truth) {
        value->vt = VT_BOOL;
        value->boolVal = truth ? VARIANT_TRUE : VARIANT_FALSE;
        return S_OK;
    }

    static HRESULT string_property(VARIANT* value, const wchar_t* text) {
        value->bstrVal = SysAllocString(text);
        if (!value->bstrVal) return E_OUTOFMEMORY;
        value->vt = VT_BSTR;
        return S_OK;
    }

    static UiaRect rectangle(const State::Snapshot& snapshot, int row) {
        POINT corner{};
        if (!snapshot.in_view(row) || !ClientToScreen(snapshot.list, &corner)) return {};
        const auto& view = snapshot.view;
        const int y = row < 0 ? 0 : (row - view.top) * view.row_height;
        const int height = row < 0 ? view.height : std::min(view.row_height, view.height - y);
        return {static_cast<double>(corner.x), static_cast<double>(corner.y + y),
                static_cast<double>(view.width), static_cast<double>(height)};
    }

    std::atomic<ULONG> references_{1};
    std::shared_ptr<State> state_;
    int row_;
    unsigned revision_;
    Provider* root_;
    IUnknown* marshal_{};
};

CatalogAccessibility::~CatalogAccessibility() { detach(); }

bool CatalogAccessibility::attach(HWND list, HWND recipient, UINT message) {
    if (root_) return true;
    auto state = std::make_shared<State>();
    state->current.list = list;
    state->current.recipient = recipient;
    state->current.message = message;
    root_ = Provider::create(state);
    if (root_) state_ = std::move(state);
    return root_ != nullptr;
}

LRESULT CatalogAccessibility::object(WPARAM wparam, LPARAM lparam) const {
    return UiaReturnRawElementProvider(state_->snapshot().list, wparam, lparam, root_);
}

void CatalogAccessibility::publish_rows(std::wstring name, std::vector<CatalogAccessibleRow> rows,
                                        CatalogAccessibleView view) {
    if (!root_) return;
    auto data = std::make_shared<const State::Page>(State::Page{std::move(name), std::move(rows)});
    unsigned previous{};
    {
        const std::scoped_lock lock(state_->mutex);
        auto& snapshot = state_->current;
        previous = snapshot.revision++;
        snapshot.page = std::move(data);
        snapshot.view = view;
    }
    if (previous && UiaClientsAreListening())
        UiaRaiseStructureChangedEvent(root_, StructureChangeType_ChildrenInvalidated, nullptr, 0);
}

void CatalogAccessibility::publish_view(CatalogAccessibleView view) {
    if (!root_) return;
    const auto before = state_->snapshot();
    {
        const std::scoped_lock lock(state_->mutex);
        state_->current.view = view;
    }
    const bool selection_changed = before.view.selected != view.selected && before.contains(view.selected);
    const bool focus_changed = view.has_focus && (!before.view.has_focus || before.view.focused != view.focused);
    if ((selection_changed || focus_changed) && UiaClientsAreListening()) {
        if (selection_changed) {
            if (auto* item = Provider::create(state_, view.selected, before.revision, root_)) {
                UiaRaiseAutomationEvent(item, UIA_SelectionItem_ElementSelectedEventId);
                item->Release();
            }
        }
        if (focus_changed) {
            if (before.contains(view.focused)) {
                auto* item = Provider::create(state_, view.focused, before.revision, root_);
                if (!item) return;
                UiaRaiseAutomationEvent(item, UIA_AutomationFocusChangedEventId);
                item->Release();
            } else {
                UiaRaiseAutomationEvent(root_, UIA_AutomationFocusChangedEventId);
            }
        }
    }
}

bool CatalogAccessibility::matches(WPARAM revision) const {
    return root_ && state_->snapshot().revision == revision;
}

void CatalogAccessibility::detach() {
    auto* root = std::exchange(root_, nullptr);
    if (!root) return;
    HWND list{};
    {
        const std::scoped_lock lock(state_->mutex);
        list = state_->current.list;
        state_->current = {};
    }
    UiaReturnRawElementProvider(list, 0, 0, nullptr);
    root->Release();
    state_.reset();
}

}
