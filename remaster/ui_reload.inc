// ------------------------------------------------------------------------------------------------
// ui_reload.inc - the menus in another text language without a restart (settings page: TEXT
// LANGUAGE saved).
//
// Fonts: every Magma package loads its fonts once, as it loads, from "<package dir>\Fonts\" (the
// folder fonts.inc points at the text language's). Each font object's Load (its vtable slot 1)
// is seen here: the object, the package dir and the font's name are kept (until the object is
// destroyed, vtable slot 0), and on a language change the same objects load again from the new
// language's folder. The text elements keep pointing at them, so what they show changes at once.
// A font's glyph pages are textures named "<font> -<page>-": loaded again under the same names,
// the old texture objects would be reused, and the renderer would keep drawing their old (cached)
// images with the new glyph positions. So after a change the names get "~<n>" (n counting the
// changes) and every font loaded from then on makes new ones. (The old textures and HD variants
// are left, as their owners are not known: a few hundred KB per change.)
//
// Texts: the menus put their localized texts on their pages through setLocalized(page, element,
// section, key, package, upper), or by calling Localize and giving the result (as it is, in
// capitals, or put together with other text: "CURRENT PROFILE:", list items, a dropdown's button
// showing its list's item) to elements themselves; once, as a page is set up. Every setLocalized
// call is kept (until the page is destroyed, the page's vtable slot 0) with the text it put, and
// made again on a language change unless the menu has put another text there since (a title
// naming the page shown). For the rest, every text Localize returns is kept by its section and key; on a
// language change each kept text is asked for again (the new language's: dialog.inc), which gives
// old -> new pairs, and the texts on the elements of the pages loaded (text elements, buttons'
// labels, list items) have their old texts replaced: a whole text, or a part of at least 3
// characters between non-letters. (A text used by two keys that translate differently, or by one
// that does not change, is left: "SOLO" is both the SOLO button and, in Polish, "GLOWNE MENU".) A
// whole text the old language does not know is looked for among the same keys' texts in every
// other language (one left from a language before). The antialiasing list is made again from its
// modes' keys (UrRelabelAa). The pages are found through the packages loaded (their names seen as
// they load) and the areas inside them, so nothing gone with its package is touched.
//
// The vtable hooks go in as the DLL loads (before any package loads a font); the code hooks with
// the game's (InstallGameHooks), once Enhanced SCCT has looked for its patterns, one of which
// covers the same code.
// ------------------------------------------------------------------------------------------------
#include <map>
#include <set>
#include <vector>
#include <algorithm>

static const DWORD UR_FUNC_SET_LOCALIZED = 0x10B71F10;   // cdecl(page, id, section, key, package, upper)
static const BYTE  UR_SET_LOCALIZED_STOCK[7] = {0x8B, 0x4C, 0x24, 0x04, 0x83, 0xEC, 0x48};
static const DWORD UR_FUNC_SET_TEXT      = 0x10AD8C90;   // text element: thiscall(wchar*); its text: wstring +38h
static const DWORD UR_FUNC_SET_LABEL     = 0x10AD8CC0;   // button element: thiscall(wchar*); its label: wstring +28h
static const DWORD UR_FUNC_LIST_LAYOUT   = 0x10D298A0;   // list element: thiscall (its rows set out again)
static const DWORD UR_FUNC_WSTR_ASSIGN   = 0x10AD8220;   // std::wstring: thiscall(wchar*, length)
static const DWORD UR_FUNC_FIND_CHILD    = 0x10D30670;   // area: thiscall(element id) -> child (+8 its type)
static const int   UR_LIST_BEGIN = 0x6C, UR_LIST_END = 0x70, UR_LIST_ITEM = 0x3C;   // items: wstring first
static const DWORD UR_AREA_VTBLS[3]      = {0x1113A6EC, 0x1113A890, 0x1113B690};   // area, page, ...: children at +8
static const int   UR_TYPE_AREA          = 0x1C;         // area instance (type object): the area it shows
static const DWORD UR_FUNC_LOAD_PACKAGE  = 0x10ADCEA0;   // magma manager: thiscall(owner, dir, file) -> package
static const DWORD UR_SITE_LOAD_PACKAGE[2] = {0x10AD4730, 0x10AD6F9C};
static const DWORD UR_FONT_VTBL          = 0x110DE3A4;   // the game's Magma font
static const DWORD UR_FONT_DTOR          = 0x10B14480;   // slot 0: thiscall(flags)
static const DWORD UR_FONT_LOAD          = 0x10B14310;   // slot 1: thiscall(dir, name, arg) -> bool
static const DWORD UR_PAGE_VTBL          = 0x1113A890;   // Magma page
static const DWORD UR_PAGE_DTOR          = 0x10D32AB0;   // slot 0: thiscall(flags)
static const DWORD UR_SITE_TEX_NAME      = 0x10B14675;   // font glyph pages: push L"%s -%i-" (their names)
static const DWORD UR_TEX_NAME_STOCK     = 0x110DE460;
static const DWORD UR_FUNC_LOCALIZE      = 0x10CCC4B0;   // cdecl(section, key, package, lang, optional, path)
static const DWORD UR_FUNC_LIST_ADD      = 0x10D2FC80;   // list element: thiscall(wchar*, data) - an item
static const BYTE  UR_LIST_ADD_STOCK[7]  = {0x8B, 0x44, 0x24, 0x08, 0x83, 0xEC, 0x3C};
static const int   UR_PACKAGE_NAME       = 0x44;         // package: std::string (VC7.1)
// The advanced display page's antialiasing list: filled from the render device's keys of its modes
// (+4CB0h, TArray<FString>: "NONE", "AA 2X"...), each localized (MenuSettings of PreGame_PC) in a copy
// of them before the list is filled, so its items come from no Localize call of their own (and a
// translation shared by other keys, Russian "NO" and "NONE", says nothing): made again from the keys.
static const DWORD UR_SITE_AA_FILL[2]    = {0x10B61296, 0x10B6196A};   // calls: the list filled (the page made /
                                                         // filled again from its texts, "NONE" anew)
static const int   UR_AA_TEXTS           = 0x54;         // lists +54h: the page's texts (TArray<FString>)
static const DWORD UR_FUNC_FSTRING_SET   = 0x10907A00;   // FString: thiscall(wchar*)
static const DWORD UR_FUNC_LIST_FILL     = 0x10B60E60;   // thiscall(lists, TArray<FString>*): lists {list node,
                                                         // button node, list, button}
static const DWORD UR_AA_SECTION         = 0x111C24F4;   // wchar_t*: their keys' section
static const int   UR_RD_AA_NAMES        = 0x4CB0;
static const int   UR_CONTAINER_KIDS     = 0x08;         // package: areas; area / page: children (begin, end)

typedef void* (__attribute__((thiscall)) *UrDtorFn)(void*, int);
typedef char (__attribute__((thiscall)) *UrFontLoadFn)(void*, const char*, const char*, void*);
typedef void* (__attribute__((thiscall)) *UrLoadPackageFn)(void*, void*, const char*, const char*);
typedef const wchar_t* (__cdecl *UrLocalizeFn)(const wchar_t*, const wchar_t*, const wchar_t*, const wchar_t*, int, int);

struct UrFont { std::string base, name; void* arg; };
struct UrText { std::wstring sec, key, pkg; bool hasPkg; int upper; std::wstring shown; };
struct UrAsked { std::wstring sec, key, pkg, text; bool hasPkg; int optional, path; };
static std::map<BYTE*, UrFont> g_urFonts;
static std::map<std::pair<BYTE*, DWORD>, UrText> g_urTexts;
static std::map<std::wstring, UrAsked> g_urAsked;       // every Localize asked: section/key/package -> text
static std::set<std::string> g_urPackages;             // names of the packages seen loading
// The keys an element's text (a list's item: its index; a text or label: -1) was last made from, as
// it was put: the next change takes that text from them again, also when the same text stands for
// keys that translate differently (Russian "ДОПОЛНИТЕЛЬНО" for EXTRAS and another key).
struct UrOrigin { std::set<std::wstring> ids; std::wstring text; };
static std::map<std::pair<BYTE*, int>, UrOrigin> g_urOrigin;
static int  g_urFontDepth;
static bool g_urReplaying;
static bool g_urFontsReady, g_urCodeReady;
static wchar_t g_urTexName[32];   // the glyph pages' name format after a change
static int g_urChanges;

extern "C" {
    DWORD g_urSetLocCont, g_urListAddCont;
    char __cdecl UrSetLocalizedTramp(BYTE*, DWORD, const wchar_t*, const wchar_t*, const wchar_t*, int);
    void UrListAddTramp();
}
asm(
    ".text\n"
    ".globl _UrSetLocalizedTramp\n"
    "_UrSetLocalizedTramp:\n"            // the 7 bytes the hook replaced, then the rest
    "    movl 4(%esp), %ecx\n"
    "    subl $0x48, %esp\n"
    "    jmp *_g_urSetLocCont\n"
    ".globl _UrListAddTramp\n"
    "_UrListAddTramp:\n"                 // (list add: the same)
    "    movl 8(%esp), %eax\n"
    "    subl $0x3C, %esp\n"
    "    jmp *_g_urListAddCont\n"
);
typedef int (__attribute__((thiscall)) *UrListAddFn)(void*, const wchar_t*, int);   // -> the item's index

// The text Localize returned last (as it returned it), and what it was asked: a list item added
// with it is known to come from that key.
static const wchar_t* g_urLastText;
static std::wstring   g_urLastId;
typedef void (__attribute__((thiscall)) *UrSetTextFn)(void*, const wchar_t*);
typedef void (__attribute__((thiscall)) *UrAssignFn)(void*, const wchar_t*, size_t);

// dialog.inc's Localize hook: a text Localize returned.
static void UrNoteLocalized(const wchar_t* sec, const wchar_t* key, const wchar_t* pkg, int optional, int path,
                            const wchar_t* text) {
    if (!g_urCodeReady || g_urReplaying || !sec || !key || !text || !text[0] || g_urAsked.size() > 60000) return;
    std::wstring id(sec);
    id += L'\x1'; id += key; id += L'\x1'; if (pkg) id += pkg;
    id += L'\x1'; id += (wchar_t)(L'0' + (optional & 7)); id += (wchar_t)(L'0' + (path & 7));
    g_urLastText = text;
    g_urLastId = id;
    UrAsked& a = g_urAsked[id];
    if (a.text == text) return;
    if (a.key.empty()) { a.sec = sec; a.key = key; a.pkg = pkg ? pkg : L""; a.hasPkg = pkg != 0; a.optional = optional; a.path = path; }
    a.text = text;
}

// Readable memory, without touching it (IsBadReadPtr raises exceptions, which the crash log reports).
static bool UrReadable(const void* p, size_t n) {
    MEMORY_BASIC_INFORMATION mbi;
    const BYTE* b = (const BYTE*)p;
    while (n) {
        if (!b || !VirtualQuery(b, &mbi, sizeof mbi) || mbi.State != MEM_COMMIT ||
            (mbi.Protect & (PAGE_NOACCESS | PAGE_GUARD)) || !mbi.Protect)
            return false;
        const size_t left = (const BYTE*)mbi.BaseAddress + mbi.RegionSize - b;
        if (left >= n) return true;
        b += left;
        n -= left;
    }
    return true;
}

// A VC7.1 std::wstring's text (0: not one).
static const wchar_t* UrWstr(const BYTE* str) {
    if (!UrReadable(str, 0x1C)) return 0;
    const DWORD size = *(const DWORD*)(str + 0x14), cap = *(const DWORD*)(str + 0x18);
    if (cap < size || size > 4096) return 0;
    const wchar_t* t = cap < 8 ? (const wchar_t*)(str + 4) : *(const wchar_t* const*)(str + 4);
    return t && UrReadable(t, (size + 1) * 2) && !t[size] ? t : 0;
}

static bool UrLetter(wchar_t c) { return IsCharAlphaW(c) != 0; }

// The old -> new texts of a language change.
struct UrSwap {
    std::map<std::wstring, std::wstring> whole;          // a whole text
    std::vector<std::pair<std::wstring, std::wstring>> parts;   // longest first
};

// The text with its old texts made new: whole, else its parts between non-letters.
static bool UrTranslate(const UrSwap& sw, const std::wstring& in, std::wstring& out) {
    auto w = sw.whole.find(in);
    if (w != sw.whole.end()) { out = w->second; return true; }
    std::vector<bool> done(in.size(), false);
    std::vector<std::pair<size_t, size_t>> hits;          // (where, which part)
    for (size_t k = 0; k < sw.parts.size(); k++) {
        const std::wstring& old = sw.parts[k].first;
        for (size_t at = in.find(old); at != std::wstring::npos; at = in.find(old, at + 1)) {
            const size_t end = at + old.size();
            if ((at && UrLetter(in[at - 1])) || (end < in.size() && UrLetter(in[end]))) continue;
            bool free = true;
            for (size_t i = at; i < end && free; i++) free = !done[i];
            if (!free) continue;
            for (size_t i = at; i < end; i++) done[i] = true;
            hits.push_back({at, k});
        }
    }
    if (hits.empty()) return false;
    std::sort(hits.begin(), hits.end());
    out.clear();
    size_t pos = 0;
    for (auto& h : hits) {
        out += in.substr(pos, h.first - pos);
        out += sw.parts[h.second].second;
        pos = h.first + sw.parts[h.second].first.size();
    }
    out += in.substr(pos);
    return out != in;
}

// The fonts folder the package loaders add to a package's dir now ("\Fonts\" or fonts.inc's).
static const char* UrFontsDir() {
    return *(const char**)(VA(SITE_FONT_DIR1) + 1);
}

static bool UrEndsWith(const std::string& s, const char* tail) {
    const size_t n = strlen(tail);
    return s.size() >= n && !_stricmp(s.c_str() + s.size() - n, tail);
}

static char __fastcall H_UrFontLoad(BYTE* font, void*, const char* dir, const char* name, void* arg) {
    if (!g_urFontDepth && dir && name) {               // (not its HD variants, which it loads itself)
        std::string d(dir);
        const char* fonts = UrFontsDir();
        if (fonts && UrEndsWith(d, fonts)) g_urFonts[font] = {d.substr(0, d.size() - strlen(fonts)), name, arg};
    }
    g_urFontDepth++;
    const char ok = ((UrFontLoadFn)VA(UR_FONT_LOAD))(font, dir, name, arg);
    g_urFontDepth--;
    return ok;
}

static void* __fastcall H_UrFontDtor(BYTE* font, void*, int flags) {
    g_urFonts.erase(font);
    return ((UrDtorFn)VA(UR_FONT_DTOR))(font, flags);
}

static void* __fastcall H_UrPageDtor(BYTE* page, void*, int flags) {
    auto lo = g_urTexts.lower_bound({page, 0}), hi = g_urTexts.upper_bound({page, 0xFFFFFFFFu});
    g_urTexts.erase(lo, hi);
    return ((UrDtorFn)VA(UR_PAGE_DTOR))(page, flags);
}

// The text an element of a page shows now, as setLocalized puts it (0: none, or not one it sets):
// its kind 8 the text (setText), kinds 0, 2, 3, 4 the label (setLabel).
static const wchar_t* UrElementText(BYTE* page, DWORD id) {
    typedef BYTE* (__attribute__((thiscall)) *FindFn)(void*, DWORD);
    typedef int (__attribute__((thiscall)) *KindFn)(void*);
    if (!UrReadable(page, 0x10)) return 0;
    BYTE* child = ((FindFn)VA(UR_FUNC_FIND_CHILD))(page, id);
    if (!child || !UrReadable(child, 0xC)) return 0;
    BYTE* type = *(BYTE**)(child + 8);
    if (!type || !UrReadable(type, 0x54)) return 0;
    const int kind = ((KindFn)(*(DWORD**)type)[0xC / 4])(type);
    if (kind == 8) return UrWstr(type + 0x38);
    if (kind == 0 || kind == 2 || kind == 3 || kind == 4) return UrWstr(type + 0x28);
    return 0;
}

extern "C" char __cdecl H_UrSetLocalized(BYTE* page, DWORD id, const wchar_t* sec, const wchar_t* key,
                                         const wchar_t* pkg, int upper) {
    const char r = UrSetLocalizedTramp(page, id, sec, key, pkg, upper);
    if (!g_urReplaying && page && sec && key && *(DWORD*)page == VA(UR_PAGE_VTBL)) {
        const wchar_t* shown = UrElementText(page, id);
        g_urTexts[{page, id}] = {sec, key, pkg ? pkg : L"", pkg != 0, upper, shown ? shown : L""};
    }
    return r;
}

// A list's item added: from the text Localize just returned, its key kept as the item's origin.
// (What it returns goes back as it is: the callers set the item's other columns by it.)
static int __fastcall H_UrListAdd(BYTE* list, void*, const wchar_t* text, int data) {
    const int idx = (int)((RsField<BYTE*>(list, UR_LIST_END) - RsField<BYTE*>(list, UR_LIST_BEGIN)) / UR_LIST_ITEM);
    const int r = ((UrListAddFn)(void*)UrListAddTramp)(list, text, data);
    if (text && !g_urReplaying) {
        if (text == g_urLastText && !g_urLastId.empty()) g_urOrigin[{list, idx}] = {{g_urLastId}, text};
        else g_urOrigin.erase({list, idx});
        g_urLastText = 0;
    }
    return r;
}

static std::string UrPackageName(const BYTE* package) {
    const BYTE* base = package + UR_PACKAGE_NAME;
    const DWORD size = *(const DWORD*)(base + 0x10), cap = *(const DWORD*)(base + 0x14);
    if (size > 255) return "";
    const char* text = cap < 0x10 ? (const char*)base : *(const char* const*)base;
    return text ? std::string(text, size) : "";
}

static void* __fastcall H_UrLoadPackage(void* mgr, void*, void* owner, const char* dir, const char* file) {
    BYTE* pkg = (BYTE*)((UrLoadPackageFn)VA(UR_FUNC_LOAD_PACKAGE))(mgr, owner, dir, file);
    if (pkg) {
        const std::string name = UrPackageName(pkg);
        if (!name.empty()) g_urPackages.insert(name);
    }
    return pkg;
}

typedef void (__attribute__((thiscall)) *UrListFillFn)(void*, void*);
static std::set<BYTE*> g_urAaLists;                      // the antialiasing lists' lists filled (each menu's)

static void __fastcall H_UrAaFill(BYTE* lists, void*, void* names) {
    g_urAaLists.insert(lists);
    ((UrListFillFn)VA(UR_FUNC_LIST_FILL))(lists, names);
}

static BYTE* UrRenderDevice() {
    BYTE* engine = *(BYTE**)VA(RS_GENGINE);
    BYTE* client = engine && UrReadable(engine + 0x44, 4) ? *(BYTE**)(engine + 0x44) : 0;
    if (!client || !UrReadable(client + 0x2C, 8) || *(int*)(client + 0x30) <= 0) return 0;
    BYTE** vps = *(BYTE***)(client + 0x2C);
    BYTE* vp = vps && UrReadable(vps, 4) ? vps[0] : 0;
    return vp && UrReadable(vp + 0x60, 4) ? *(BYTE**)(vp + 0x60) : 0;
}

// An antialiasing list's items (and its button's text, the item chosen) in the language now.
static int UrRelabelAaList(BYTE* h, const std::set<BYTE*>& live, DWORD buttonVt, const BYTE* names, int n,
                           const wchar_t* sec) {
    BYTE* list = *(BYTE**)(h + 8);
    BYTE* button = *(BYTE**)(h + 0xC);
    if (!list || !live.count(list)) return -1;
    const bool hasLabel = button && UrReadable(button, 0x40) && *(DWORD*)button == buttonVt;
    const wchar_t* l = hasLabel ? UrWstr(button + 0x28) : 0;
    const std::wstring label = l ? l : L"";
    std::wstring newLabel;
    // the page's own copy of the texts (+54h: TArray<FString>), which its later fills use again
    // (0x10B6196A: "NONE" alone localized anew)
    BYTE* const texts = UrReadable(h + UR_AA_TEXTS, 8) ? *(BYTE**)(h + UR_AA_TEXTS) : 0;
    const int nTexts = texts ? *(const int*)(h + UR_AA_TEXTS + 4) : 0;
    BYTE* item = RsField<BYTE*>(list, UR_LIST_BEGIN);
    BYTE* end = RsField<BYTE*>(list, UR_LIST_END);
    int done = 0;
    for (int i = 0; i < n; i++) {
        const wchar_t* key = *(const wchar_t* const*)(names + i * 12);
        if (!key || !key[0]) continue;
        const wchar_t* t = ((UrLocalizeFn)VA(UR_FUNC_LOCALIZE))(sec, key, L"Localization\\PreGame_PC", 0, 0, 1);
        if (!t || !t[0]) continue;
        const std::wstring now(t);
        if (i < nTexts && nTexts <= 64 && UrReadable(texts + i * 12, 12))
            ((UrSetTextFn)VA(UR_FUNC_FSTRING_SET))(texts + i * 12, now.c_str());
        if (!item || item >= end) continue;
        BYTE* const it = item;
        item += UR_LIST_ITEM;
        const wchar_t* cur = UrWstr(it);
        if (cur && !label.empty() && label == cur) newLabel = now;
        g_urOrigin.erase({list, i});
        if (cur && now == cur) continue;
        ((UrAssignFn)VA(UR_FUNC_WSTR_ASSIGN))(it, now.c_str(), now.size());
        done++;
    }
    if (done) ((RsCtrlVoidFn)VA(UR_FUNC_LIST_LAYOUT))(list);
    if (hasLabel && !newLabel.empty() && newLabel != label) {
        ((UrSetTextFn)VA(UR_FUNC_SET_LABEL))(button, newLabel.c_str());
        g_urOrigin.erase({button, -1});
    }
    return done;
}

// Every antialiasing list of the menus loaded (those gone forgotten).
static int UrRelabelAa(const std::set<BYTE*>& live, DWORD buttonVt) {
    if (g_urAaLists.empty()) return 0;
    BYTE* rd = UrRenderDevice();
    const BYTE* names = rd && UrReadable(rd + UR_RD_AA_NAMES, 8) ? *(const BYTE**)(rd + UR_RD_AA_NAMES) : 0;
    const int n = names ? *(const int*)(rd + UR_RD_AA_NAMES + 4) : 0;
    const wchar_t* sec = *(const wchar_t**)VA(UR_AA_SECTION);
    if (!names || n <= 0 || n > 64 || !UrReadable(names, (size_t)n * 12) || !sec) {
        RLog("ui reload: the antialiasing modes not found, their list left");
        return 0;
    }
    int done = 0;
    for (auto it = g_urAaLists.begin(); it != g_urAaLists.end();) {
        const int r = UrReadable(*it, 0x10) ? UrRelabelAaList(*it, live, buttonVt, names, n, sec) : -1;
        if (r < 0) { it = g_urAaLists.erase(it); continue; }
        done += r;
        ++it;
    }
    return done;
}

static bool UrIsArea(const BYTE* p) {
    if (!UrReadable(p, 0x10)) return false;
    const DWORD vt = *(const DWORD*)p;
    for (DWORD a : UR_AREA_VTBLS)
        if (vt == VA(a)) return true;
    return false;
}

// An area's (page's) elements, and those of the areas its area instances show.
static void UrAreaElements(BYTE* area, std::set<BYTE*>& out, std::set<BYTE*>& seen, int depth) {
    if (depth > 6 || !seen.insert(area).second) return;
    BYTE** c = *(BYTE***)(area + UR_CONTAINER_KIDS);
    BYTE** cEnd = *(BYTE***)(area + UR_CONTAINER_KIDS + 4);
    for (; c && c < cEnd; c++) {
        BYTE* type = *c ? *(BYTE**)(*c + 8) : 0;
        if (!type) continue;
        out.insert(type);
        if (UrReadable(type + UR_TYPE_AREA, 4)) {
            BYTE* inner = *(BYTE**)(type + UR_TYPE_AREA);
            if (UrIsArea(inner)) UrAreaElements(inner, out, seen, depth + 1);
        }
    }
}

// The elements on the pages of the packages loaded now.
static void UrLiveElements(void* menus, std::set<BYTE*>& out) {
    typedef BYTE* (__attribute__((thiscall)) *GetPackageFn)(void*, const char*);
    std::set<BYTE*> seen;
    for (const std::string& name : g_urPackages) {
        BYTE* pkg = menus ? ((GetPackageFn)(*(DWORD**)menus)[0x34 / 4])(menus, name.c_str()) : 0;
        if (!pkg) continue;
        BYTE** a = *(BYTE***)(pkg + UR_CONTAINER_KIDS);
        BYTE** aEnd = *(BYTE***)(pkg + UR_CONTAINER_KIDS + 4);
        for (; a && a < aEnd; a++)
            if (*a) UrAreaElements(*a, out, seen, 0);
    }
}

// The text language changed: the fonts and texts seen so far, again.
static void UiReloadLanguage(void* menus, const char* oldLang) {
    if (!g_urFontsReady) { RLog("ui reload: not hooked, the menus change on the next start"); return; }
    const char* fonts = UrFontsDir();
    const BYTE push = 0x68;
    const DWORD at = *(DWORD*)(VA(UR_SITE_TEX_NAME) + 1);
    const bool names = Check(UR_SITE_TEX_NAME, &push, 1) && (at == VA(UR_TEX_NAME_STOCK) || at == (DWORD)g_urTexName);
    if (names) {                                         // new glyph page textures from now on
        _snwprintf(g_urTexName, 31, L"%%s -%%i-~%d", ++g_urChanges);
        const DWORD p = (DWORD)g_urTexName;
        WriteMem(VA(UR_SITE_TEX_NAME) + 1, &p, 4);
    } else {
        RLog("ui reload: glyph page names changed by another mod, fonts may show their old glyphs");
    }
    int fontsDone = 0, fontsFailed = 0;
    for (auto& f : g_urFonts) {                          // (nothing is added meanwhile: depth > 0)
        const std::string dir = f.second.base + (fonts ? fonts : "\\Fonts\\");
        const std::string name = f.second.name;
        void* arg = f.second.arg;
        g_urFontDepth++;
        char ok = ((UrFontLoadFn)VA(UR_FONT_LOAD))(f.first, dir.c_str(), name.c_str(), arg);
        if (!ok && fonts && strcmp(fonts, "\\Fonts\\"))      // (not in the language's folder: the game's own)
            ok = ((UrFontLoadFn)VA(UR_FONT_LOAD))(f.first, (f.second.base + "\\Fonts\\").c_str(), name.c_str(), arg);
        g_urFontDepth--;
        ok ? fontsDone++ : fontsFailed++;
    }
    int texts = 0, sets = 0, items = 0, lists = 0, ambiguous = 0, stale = 0;
    if (g_urCodeReady) {
        // old -> new: every text asked so far, asked again. One old text can stand for several keys
        // ("SOLO": the SOLO button, and Polish "GLOWNE MENU" for the solo page's title): one that
        // becomes different texts, or stays itself for any key, is not swapped.
        UrSwap sw;
        std::map<std::wstring, std::set<std::wstring>> cand;
        struct UrCand { std::wstring id, now; };
        std::map<std::wstring, std::vector<UrCand>> byWas;   // a whole old text: its keys' new texts
        // ... and as the same keys read in every other language: a text left from a language before
        // (a page that put it again in the old language, or one not seen at a change) is made new
        // too, when the old language's texts do not know it
        std::map<std::wstring, std::vector<UrCand>> byAny;
        auto note = [&cand, &byWas](const std::wstring& id, const std::wstring& was, const std::wstring& now) {
            bool letter = false;
            for (wchar_t c : was) letter = letter || UrLetter(c);
            if (!letter) return;
            std::wstring oldUp = was, nowUp = now;
            CharUpperBuffW(&oldUp[0], (DWORD)oldUp.size());
            CharUpperBuffW(&nowUp[0], (DWORD)nowUp.size());
            cand[was].insert(now);
            byWas[was].push_back({id, now});
            if (oldUp != was || nowUp != now) { cand[oldUp].insert(nowUp); byWas[oldUp].push_back({id, nowUp}); }
        };
        char curLang[16] = {};
        EffectiveTextLanguage(curLang, sizeof curLang);
        g_urReplaying = true;                                // (Localize below: not noted as asked)
        for (auto& a : g_urAsked) {
            UrAsked& r = a.second;
            const wchar_t* pkg = r.hasPkg ? r.pkg.c_str() : 0;
            const wchar_t* s = ((UrLocalizeFn)VA(UR_FUNC_LOCALIZE))(r.sec.c_str(), r.key.c_str(), pkg, 0, r.optional, r.path);
            if (!s || !s[0]) continue;
            const std::wstring now(s);
            const std::wstring was = r.text;
            r.text = now;                                    // (the next change starts from this language)
            note(a.first, was, now);
            if (!o_Localize) continue;
            for (const char* code : RS_LANG_CODES) {         // (dialog.inc's own: its language as asked)
                if (!code[0] || !_stricmp(code, curLang)) continue;
                wchar_t lang[8];
                ToWide(code, lang, 8);
                const wchar_t* t = o_Localize(r.sec.c_str(), r.key.c_str(), pkg, lang, r.optional, r.path);
                if (!t || !t[0] || t[0] == L'<' || now == t) continue;
                const std::wstring other(t);
                bool letter = false;
                for (wchar_t c : other) letter = letter || UrLetter(c);
                if (!letter || other == was) continue;
                byAny[other].push_back({a.first, now});
                std::wstring up = other, nowUp = now;
                CharUpperBuffW(&up[0], (DWORD)up.size());
                CharUpperBuffW(&nowUp[0], (DWORD)nowUp.size());
                if (up != other) byAny[up].push_back({a.first, nowUp});
            }
        }
        // the remaster's own texts (Remastered.<lang>), in capitals in the menu font's cells
        char newLang[8] = {};
        EffectiveTextLanguage(newLang, sizeof newLang);
        std::set<std::string> names;
        for (int i = 0; i < g_loKeyN; i++) {
            const char* dot = strrchr(g_loKeys[i].key, '.');
            if (dot) names.insert(std::string(g_loKeys[i].key, dot - g_loKeys[i].key));
        }
        for (const std::string& n : names) {
            const wchar_t* o = LoKeyTextIn(n.c_str(), oldLang);
            const wchar_t* w = LoKeyTextIn(n.c_str(), newLang);
            if (!o || !w) continue;
            wchar_t ob[128], wb[128];
            wcsncpy(ob, o, 127); ob[127] = 0;
            wcsncpy(wb, w, 127); wb[127] = 0;
            CharUpperBuffW(ob, (DWORD)wcslen(ob));
            CharUpperBuffW(wb, (DWORD)wcslen(wb));
            LoToMagmaCellsIn(ob, 128, oldLang);
            LoToMagmaCellsIn(wb, 128, newLang);
            note(L"R\x1" + std::wstring(n.begin(), n.end()), ob, wb);
        }
        std::map<std::wstring, std::wstring> parts;
        for (auto& c : cand) {
            if (c.second.size() != 1) { ambiguous++; continue; }
            const std::wstring& now = *c.second.begin();
            if (now == c.first) continue;
            sw.whole.insert({c.first, now});
            if (c.first.size() >= 3 && c.first.size() <= 200) parts.insert({c.first, now});
        }
        for (auto& p : parts) sw.parts.push_back(p);
        std::sort(sw.parts.begin(), sw.parts.end(), [](const std::pair<std::wstring, std::wstring>& x,
                                                       const std::pair<std::wstring, std::wstring>& y) {
            return x.first.size() > y.first.size();
        });
        for (auto& t : g_urTexts) {                          // the texts setLocalized put
            // ... unless the menu has put another text there since (setText / setLabel: a title
            // that names the page shown, "SOLO" over the "MAIN MENU" it started with): that one is
            // left to the old -> new texts below.
            const wchar_t* cur = UrElementText(t.first.first, t.first.second);
            if (cur && !t.second.shown.empty() && t.second.shown != cur) { stale++; continue; }
            UrSetLocalizedTramp(t.first.first, t.first.second, t.second.sec.c_str(), t.second.key.c_str(),
                                t.second.hasPkg ? t.second.pkg.c_str() : 0, t.second.upper);
            const wchar_t* now = UrElementText(t.first.first, t.first.second);
            t.second.shown = now ? now : L"";
            texts++;
        }
        // the elements of the pages loaded, by kind: as the settings page's own (settings_page.inc)
        DWORD textVt, buttonVt, listVt;
        RsElementKinds(textVt, buttonVt, listVt);
        std::set<BYTE*> live;
        UrLiveElements(menus, live);
        // An element's whole text: the new text of the keys it was made from (as far as known);
        // else its parts.
        auto translate = [&](BYTE* el, int idx, const wchar_t* t, std::wstring& out) -> bool {
            const std::wstring in(t);
            const std::vector<UrCand>* found = 0;
            auto w = byWas.find(in);
            if (w != byWas.end()) found = &w->second;
            else {                                           // (not the old language's: another's)
                auto a = byAny.find(in);
                if (a != byAny.end()) found = &a->second;
            }
            if (found) {
                std::vector<UrCand> c = *found;
                auto o = g_urOrigin.find({el, idx});
                if (o != g_urOrigin.end() && o->second.text == in) {
                    std::vector<UrCand> mine;
                    for (const UrCand& x : c)
                        if (o->second.ids.count(x.id)) mine.push_back(x);
                    if (!mine.empty()) c = mine;
                }
                std::set<std::wstring> nows;
                for (const UrCand& x : c) nows.insert(x.now);
                if (nows.size() == 1) {
                    UrOrigin& r = g_urOrigin[{el, idx}];
                    r.ids.clear();
                    for (const UrCand& x : c) r.ids.insert(x.id);
                    r.text = *nows.begin();
                    if (r.text == in) return false;
                    out = r.text;
                    return true;
                }
            }
            if (!UrTranslate(sw, in, out)) return false;
            g_urOrigin.erase({el, idx});
            return true;
        };
        for (auto o = g_urOrigin.begin(); o != g_urOrigin.end();)   // (elements gone with their pages)
            o = live.count(o->first.first) ? std::next(o) : g_urOrigin.erase(o);
        std::wstring now;
        for (BYTE* el : live) {
            if (!UrReadable(el, 4)) continue;
            const DWORD vt = *(DWORD*)el;
            if (vt && vt == listVt) {                        // list items, then the list set out again
                BYTE* item = RsField<BYTE*>(el, UR_LIST_BEGIN);
                BYTE* end = RsField<BYTE*>(el, UR_LIST_END);
                int done = 0;
                for (int idx = 0; item && item < end; item += UR_LIST_ITEM, idx++) {
                    const wchar_t* t = UrWstr(item);
                    if (t && translate(el, idx, t, now)) { ((UrAssignFn)VA(UR_FUNC_WSTR_ASSIGN))(item, now.c_str(), now.size()); done++; }
                }
                if (done) { ((RsCtrlVoidFn)VA(UR_FUNC_LIST_LAYOUT))(el); items += done; lists++; }
            } else if (vt && (vt == textVt || vt == buttonVt)) {
                const bool label = vt == buttonVt;
                const wchar_t* t = UrWstr(el + (label ? 0x28 : 0x38));
                if (t && translate(el, -1, t, now)) {
                    ((UrSetTextFn)VA(label ? UR_FUNC_SET_LABEL : UR_FUNC_SET_TEXT))(el, now.c_str());
                    sets++;
                }
            }
        }
        items += UrRelabelAa(live, buttonVt);
        g_urReplaying = false;
        if (!textVt || !buttonVt || !listVt) RLog("ui reload: element kinds not known, only setLocalized texts done");
    }
    RLog("ui reload: %d fonts loaded again from %s (%d failed), %d + %d texts and %d items of %d lists "
         "localized again (%d left as changed by their menus, %d texts with several translations; %d packages, "
         "%d texts known)", fontsDone, fonts ? fonts : "?", fontsFailed, texts, sets, items, lists, stale, ambiguous,
         (int)g_urPackages.size(), (int)g_urAsked.size());
}

// As the DLL loads: the fonts and pages (vtables only: no code changed yet).
static void ApplyUiReloadHooks() {
    if (g_urFontsReady) return;
    DWORD* fontVt = (DWORD*)VA(UR_FONT_VTBL);
    DWORD* pageVt = (DWORD*)VA(UR_PAGE_VTBL);
    if (fontVt[0] != VA(UR_FONT_DTOR) || fontVt[1] != VA(UR_FONT_LOAD) || pageVt[0] != VA(UR_PAGE_DTOR)) {
        RLog("ui reload: menu fonts not as expected, the menus change language on the next start");
        return;
    }
    const DWORD fontLoad = (DWORD)(void*)H_UrFontLoad, fontDtor = (DWORD)(void*)H_UrFontDtor,
                pageDtor = (DWORD)(void*)H_UrPageDtor;
    WriteMem((DWORD)&fontVt[1], &fontLoad, 4);
    WriteMem((DWORD)&fontVt[0], &fontDtor, 4);
    WriteMem((DWORD)&pageVt[0], &pageDtor, 4);
    g_urFontsReady = true;
}

static void UrJump(DWORD va, void* to, int len) {
    BYTE b[16];
    memset(b, 0x90, sizeof b);
    b[0] = 0xE9;
    *(DWORD*)(b + 1) = (DWORD)to - (VA(va) + 5);
    WriteMem(VA(va), b, len);
}

// With the game's hooks: setLocalized, and the packages loading.
static void ApplyUiReloadCodeHooks() {
    if (g_urCodeReady || !g_urFontsReady) return;
    const BYTE call = 0xE8;
    bool sites = true;
    for (DWORD s : UR_SITE_LOAD_PACKAGE)               // (the game's loader, or settings_page.inc's in stock)
        sites = sites && Check(s, &call, 1) &&
                (Rel32Target(s) == VA(UR_FUNC_LOAD_PACKAGE) || Rel32Target(s) == (DWORD)(void*)H_RsLoadPackage);
    if (!Check(UR_FUNC_SET_LOCALIZED, UR_SET_LOCALIZED_STOCK, 7) || !sites) {
        RLog("ui reload: menu text code not as expected (changed by another mod?), menu texts change on the next start");
        return;
    }
    g_urSetLocCont = VA(UR_FUNC_SET_LOCALIZED + 7);
    UrJump(UR_FUNC_SET_LOCALIZED, (void*)H_UrSetLocalized, 7);
    if (Check(UR_FUNC_LIST_ADD, UR_LIST_ADD_STOCK, 7)) {   // (else the lists' items: by their texts only)
        g_urListAddCont = VA(UR_FUNC_LIST_ADD + 7);
        UrJump(UR_FUNC_LIST_ADD, (void*)H_UrListAdd, 7);
    } else {
        RLog("ui reload: list add changed by another mod, items with a text of several keys may stay");
    }
    for (DWORD s : UR_SITE_AA_FILL)
        if (Check(s, &call, 1) && Rel32Target(s) == VA(UR_FUNC_LIST_FILL))
            PatchRel32(s, 0xE8, (void*)H_UrAaFill);
        else
            RLog("ui reload: antialiasing list fill changed by another mod, its items may stay in the old language");
    for (DWORD s : UR_SITE_LOAD_PACKAGE)               // (settings_page.inc's: ours after it)
        if (Rel32Target(s) == (DWORD)(void*)H_RsLoadPackage) g_rsLoadNext = H_UrLoadPackage;
        else PatchRel32(s, 0xE8, (void*)H_UrLoadPackage);
    g_urCodeReady = true;
}
