#include "a11y.h"
#include <uiautomation.h>
#include <functional>
#include <map>

namespace gonhanh::a11y {

namespace {

class RootProvider;
std::map<HWND, RootProvider*> g_roots;  // One provider per window (holds a reference)

VARIANT BstrVariant(const std::wstring& s) {
    VARIANT v;
    VariantInit(&v);
    v.vt = VT_BSTR;
    v.bstrVal = SysAllocStringLen(s.data(), static_cast<UINT>(s.size()));
    return v;
}

VARIANT BoolVariant(bool b) {
    VARIANT v;
    VariantInit(&v);
    v.vt = VT_BOOL;
    v.boolVal = b ? VARIANT_TRUE : VARIANT_FALSE;
    return v;
}

VARIANT IntVariant(int i) {
    VARIANT v;
    VariantInit(&v);
    v.vt = VT_I4;
    v.lVal = i;
    return v;
}

// The window as a fragment root; its children are the source's items
class RootProvider : public IRawElementProviderSimple,
                     public IRawElementProviderFragment,
                     public IRawElementProviderFragmentRoot {
public:
    RootProvider(HWND hwnd, Source* source) : hwnd_(hwnd), source_(source) {}

    HWND hwnd_;
    Source* source_;  // nullptr once the window is gone

    IRawElementProviderFragment* ItemAt(int index);

    // IUnknown
    ULONG STDMETHODCALLTYPE AddRef() override { return InterlockedIncrement(&refs_); }
    ULONG STDMETHODCALLTYPE Release() override {
        ULONG n = InterlockedDecrement(&refs_);
        if (n == 0) delete this;
        return n;
    }
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** out) override {
        if (riid == __uuidof(IUnknown) || riid == __uuidof(IRawElementProviderSimple)) {
            *out = static_cast<IRawElementProviderSimple*>(this);
        } else if (riid == __uuidof(IRawElementProviderFragment)) {
            *out = static_cast<IRawElementProviderFragment*>(this);
        } else if (riid == __uuidof(IRawElementProviderFragmentRoot)) {
            *out = static_cast<IRawElementProviderFragmentRoot*>(this);
        } else {
            *out = nullptr;
            return E_NOINTERFACE;
        }
        AddRef();
        return S_OK;
    }

    // IRawElementProviderSimple: the host window supplies name, type and bounds
    HRESULT STDMETHODCALLTYPE get_ProviderOptions(ProviderOptions* ret) override {
        *ret = static_cast<ProviderOptions>(ProviderOptions_ServerSideProvider | ProviderOptions_UseComThreading);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetPatternProvider(PATTERNID, IUnknown** ret) override {
        *ret = nullptr;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetPropertyValue(PROPERTYID, VARIANT* ret) override {
        VariantInit(ret);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE get_HostRawElementProvider(IRawElementProviderSimple** ret) override {
        return UiaHostProviderFromHwnd(hwnd_, ret);
    }

    // IRawElementProviderFragment
    HRESULT STDMETHODCALLTYPE Navigate(NavigateDirection direction, IRawElementProviderFragment** ret) override {
        *ret = nullptr;
        if (!source_) return UIA_E_ELEMENTNOTAVAILABLE;
        int n = source_->ItemCount();
        if (n == 0) return S_OK;
        if (direction == NavigateDirection_FirstChild) *ret = ItemAt(0);
        if (direction == NavigateDirection_LastChild) *ret = ItemAt(n - 1);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetRuntimeId(SAFEARRAY** ret) override {
        *ret = nullptr;  // The host window provides it
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE get_BoundingRectangle(UiaRect* ret) override {
        *ret = {};  // The host window provides it
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetEmbeddedFragmentRoots(SAFEARRAY** ret) override {
        *ret = nullptr;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE SetFocus() override {
        ::SetFocus(hwnd_);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE get_FragmentRoot(IRawElementProviderFragmentRoot** ret) override {
        *ret = this;
        AddRef();
        return S_OK;
    }

    // IRawElementProviderFragmentRoot
    HRESULT STDMETHODCALLTYPE ElementProviderFromPoint(double x, double y, IRawElementProviderFragment** ret) override {
        *ret = nullptr;
        if (!source_) return UIA_E_ELEMENTNOTAVAILABLE;
        POINT pt = { static_cast<LONG>(x), static_cast<LONG>(y) };
        ScreenToClient(hwnd_, &pt);
        for (int i = 0, n = source_->ItemCount(); i < n; i++) {
            RECT r = source_->GetItem(i).rect;
            if (PtInRect(&r, pt)) {
                *ret = ItemAt(i);
                break;
            }
        }
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetFocus(IRawElementProviderFragment** ret) override {
        *ret = nullptr;
        if (!source_) return UIA_E_ELEMENTNOTAVAILABLE;
        int focused = source_->FocusedItem();
        if (focused >= 0 && focused < source_->ItemCount()) *ret = ItemAt(focused);
        return S_OK;
    }

private:
    ~RootProvider() = default;
    LONG refs_ = 1;
};

// One item of the source. It keeps the item's key, not its position: a screen reader may hold
// on to it while items are inserted or removed before it (editing a shortcut adds "Hủy sửa").
class ItemProvider : public IRawElementProviderSimple,
                     public IRawElementProviderFragment,
                     public IInvokeProvider,
                     public IToggleProvider {
public:
    ItemProvider(RootProvider* root, int index) : root_(root), key_(root->source_->ItemKey(index)), index_(index) {
        root_->AddRef();
    }

    // IUnknown
    ULONG STDMETHODCALLTYPE AddRef() override { return InterlockedIncrement(&refs_); }
    ULONG STDMETHODCALLTYPE Release() override {
        ULONG n = InterlockedDecrement(&refs_);
        if (n == 0) delete this;
        return n;
    }
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** out) override {
        if (riid == __uuidof(IUnknown) || riid == __uuidof(IRawElementProviderSimple)) {
            *out = static_cast<IRawElementProviderSimple*>(this);
        } else if (riid == __uuidof(IRawElementProviderFragment)) {
            *out = static_cast<IRawElementProviderFragment*>(this);
        } else if (riid == __uuidof(IInvokeProvider)) {
            *out = static_cast<IInvokeProvider*>(this);
        } else if (riid == __uuidof(IToggleProvider)) {
            *out = static_cast<IToggleProvider*>(this);
        } else {
            *out = nullptr;
            return E_NOINTERFACE;
        }
        AddRef();
        return S_OK;
    }

    // IRawElementProviderSimple
    HRESULT STDMETHODCALLTYPE get_ProviderOptions(ProviderOptions* ret) override {
        *ret = static_cast<ProviderOptions>(ProviderOptions_ServerSideProvider | ProviderOptions_UseComThreading);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetPatternProvider(PATTERNID pattern, IUnknown** ret) override {
        *ret = nullptr;
        Item item;
        if (!Get(&item)) return UIA_E_ELEMENTNOTAVAILABLE;
        if (pattern == UIA_TogglePatternId && item.role == Role::CheckBox) {
            *ret = static_cast<IToggleProvider*>(this);
        } else if (pattern == UIA_InvokePatternId && item.role != Role::CheckBox) {
            *ret = static_cast<IInvokeProvider*>(this);
        }
        if (*ret) AddRef();
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetPropertyValue(PROPERTYID property, VARIANT* ret) override {
        VariantInit(ret);
        Item item;
        if (!Get(&item)) return UIA_E_ELEMENTNOTAVAILABLE;
        switch (property) {
            case UIA_NamePropertyId: *ret = BstrVariant(item.name); break;
            case UIA_HelpTextPropertyId:
                if (!item.help.empty()) *ret = BstrVariant(item.help);
                break;
            case UIA_ControlTypePropertyId:
                *ret = IntVariant(item.role == Role::CheckBox ? UIA_CheckBoxControlTypeId
                                  : item.role == Role::Link   ? UIA_HyperlinkControlTypeId
                                                              : UIA_ButtonControlTypeId);
                break;
            case UIA_AutomationIdPropertyId: *ret = BstrVariant(L"item" + std::to_wstring(key_)); break;
            case UIA_IsKeyboardFocusablePropertyId:
            case UIA_IsEnabledPropertyId: *ret = BoolVariant(true); break;
            case UIA_HasKeyboardFocusPropertyId:
                *ret = BoolVariant(::GetFocus() == root_->hwnd_ && root_->source_->FocusedItem() == index_);
                break;
            default: break;
        }
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE get_HostRawElementProvider(IRawElementProviderSimple** ret) override {
        *ret = nullptr;
        return S_OK;
    }

    // IRawElementProviderFragment
    HRESULT STDMETHODCALLTYPE Navigate(NavigateDirection direction, IRawElementProviderFragment** ret) override {
        *ret = nullptr;
        if (!Valid()) return UIA_E_ELEMENTNOTAVAILABLE;
        int n = root_->source_->ItemCount();
        switch (direction) {
            case NavigateDirection_Parent:
                *ret = static_cast<IRawElementProviderFragment*>(root_);
                root_->AddRef();
                break;
            case NavigateDirection_NextSibling:
                if (index_ + 1 < n) *ret = root_->ItemAt(index_ + 1);
                break;
            case NavigateDirection_PreviousSibling:
                if (index_ > 0 && index_ - 1 < n) *ret = root_->ItemAt(index_ - 1);
                break;
            default: break;
        }
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetRuntimeId(SAFEARRAY** ret) override {
        int id[] = { UiaAppendRuntimeId, static_cast<int>(key_ >> 32), static_cast<int>(key_ & 0xFFFFFFFF) };
        *ret = SafeArrayCreateVector(VT_I4, 0, 3);
        if (!*ret) return E_OUTOFMEMORY;
        for (LONG i = 0; i < 3; i++) SafeArrayPutElement(*ret, &i, &id[i]);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE get_BoundingRectangle(UiaRect* ret) override {
        *ret = {};
        Item item;
        if (!Get(&item)) return UIA_E_ELEMENTNOTAVAILABLE;
        POINT tl = { item.rect.left, item.rect.top };
        ClientToScreen(root_->hwnd_, &tl);
        ret->left = tl.x;
        ret->top = tl.y;
        ret->width = item.rect.right - item.rect.left;
        ret->height = item.rect.bottom - item.rect.top;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetEmbeddedFragmentRoots(SAFEARRAY** ret) override {
        *ret = nullptr;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE SetFocus() override {
        if (!Valid()) return UIA_E_ELEMENTNOTAVAILABLE;
        ::SetFocus(root_->hwnd_);
        root_->source_->FocusItem(index_);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE get_FragmentRoot(IRawElementProviderFragmentRoot** ret) override {
        *ret = root_;
        root_->AddRef();
        return S_OK;
    }

    // IInvokeProvider / IToggleProvider: the same action as a click
    HRESULT STDMETHODCALLTYPE Invoke() override {
        if (!Valid()) return UIA_E_ELEMENTNOTAVAILABLE;
        root_->source_->InvokeItem(index_);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE Toggle() override { return Invoke(); }
    HRESULT STDMETHODCALLTYPE get_ToggleState(ToggleState* ret) override {
        Item item;
        if (!Get(&item)) return UIA_E_ELEMENTNOTAVAILABLE;
        *ret = item.checked ? ToggleState_On : ToggleState_Off;
        return S_OK;
    }

private:
    ~ItemProvider() { root_->Release(); }
    // Finds the item again by its key (index_ is where it was last seen); false once it is gone
    bool Valid() {
        Source* source = root_->source_;
        if (!source) return false;
        int n = source->ItemCount();
        if (index_ >= 0 && index_ < n && source->ItemKey(index_) == key_) return true;
        for (int i = 0; i < n; i++) {
            if (source->ItemKey(i) == key_) {
                index_ = i;
                return true;
            }
        }
        index_ = -1;
        return false;
    }
    bool Get(Item* item) {
        if (!Valid()) return false;
        *item = root_->source_->GetItem(index_);
        return true;
    }

    RootProvider* root_;
    uint64_t key_;
    int index_;
    LONG refs_ = 1;
};

IRawElementProviderFragment* RootProvider::ItemAt(int index) {
    return static_cast<IRawElementProviderFragment*>(new ItemProvider(this, index));
}

}  // namespace

LRESULT OnGetObject(HWND hwnd, WPARAM wParam, LPARAM lParam, Source* source) {
    if (static_cast<long>(lParam) != static_cast<long>(UiaRootObjectId)) {
        return DefWindowProcW(hwnd, WM_GETOBJECT, wParam, lParam);
    }
    RootProvider*& root = g_roots[hwnd];
    if (!root) root = new RootProvider(hwnd, source);
    root->source_ = source;
    return UiaReturnRawElementProvider(hwnd, wParam, lParam, root);
}

void NotifyFocus(HWND hwnd, int index) {
    auto it = g_roots.find(hwnd);
    if (it == g_roots.end() || !it->second->source_ || index < 0 || !UiaClientsAreListening()) return;
    IRawElementProviderFragment* item = it->second->ItemAt(index);
    IRawElementProviderSimple* simple = nullptr;
    if (SUCCEEDED(item->QueryInterface(IID_PPV_ARGS(&simple)))) {
        UiaRaiseAutomationEvent(simple, UIA_AutomationFocusChangedEventId);
        simple->Release();
    }
    item->Release();
}

void NotifyToggled(HWND hwnd, int index, bool checked) {
    auto it = g_roots.find(hwnd);
    if (it == g_roots.end() || !it->second->source_ || index < 0 || !UiaClientsAreListening()) return;
    IRawElementProviderFragment* item = it->second->ItemAt(index);
    IRawElementProviderSimple* simple = nullptr;
    if (SUCCEEDED(item->QueryInterface(IID_PPV_ARGS(&simple)))) {
        VARIANT before = IntVariant(checked ? ToggleState_Off : ToggleState_On);
        VARIANT after = IntVariant(checked ? ToggleState_On : ToggleState_Off);
        UiaRaiseAutomationPropertyChangedEvent(simple, UIA_ToggleToggleStatePropertyId, before, after);
        simple->Release();
    }
    item->Release();
}

uint64_t KeyOf(int kind, int index) {
    return (static_cast<uint64_t>(kind + 1) << 32) | static_cast<uint32_t>(index);
}

uint64_t KeyOf(int kind, const std::wstring& name) {
    return (static_cast<uint64_t>(kind + 1) << 32) | static_cast<uint32_t>(std::hash<std::wstring>{}(name));
}

void Disconnect(HWND hwnd) {
    auto it = g_roots.find(hwnd);
    if (it == g_roots.end()) return;
    RootProvider* root = it->second;
    g_roots.erase(it);
    root->source_ = nullptr;
    UiaReturnRawElementProvider(hwnd, 0, 0, nullptr);
    UiaDisconnectProvider(static_cast<IRawElementProviderSimple*>(root));
    root->Release();
}

bool HandleKey(Source* source, WPARAM key) {
    int n = source->ItemCount();
    if (n == 0) return false;
    int focused = source->FocusedItem();
    bool back = GetKeyState(VK_SHIFT) < 0;
    int target;
    switch (key) {
        case VK_TAB: target = back ? focused - 1 : focused + 1; break;
        case VK_DOWN:
        case VK_RIGHT: target = focused + 1; break;
        case VK_UP:
        case VK_LEFT: target = focused < 0 ? n - 1 : focused - 1; break;
        case VK_HOME: target = 0; break;
        case VK_END: target = n - 1; break;
        case VK_SPACE:
        case VK_RETURN:
            if (focused < 0 || focused >= n) return false;
            source->InvokeItem(focused);
            return true;
        default: return false;
    }
    if (target < 0) target = n - 1;  // Wrap around
    if (target >= n) target = 0;
    source->FocusItem(target);
    return true;
}

}  // namespace gonhanh::a11y
