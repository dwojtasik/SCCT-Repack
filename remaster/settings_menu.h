// ------------------------------------------------------------------------------------------------
// settings_menu.h - the Remastered settings page put into Enhanced SCCT's options_PC.mgm (Magma's
// XML menu source) as it is loaded (settings_page.inc). The file is one element per line:
// <TAG>value</TAG>, <TAG/>, <TAG> ... </TAG>; every element of a page is named by the CRC-32 of its
// name (ID). Changes:
//   - the settings pages with tabs (Display, Display advanced, Sounds, Enhanced, Controls keyboard
//     and joystick): ENHANCED moves to a second tab row (under DISPLAY), REMASTERED is added next
//     to it, both under lines as the first row; page content reaching up into the second row moves
//     down below it;
//   - P_RemasteredSettings, made from Enhanced's page (frame, title, tabs, SAVE / DEFAULT), the
//     REMASTERED tab pressed, with the rows of RsRows: checkboxes (Enhanced's), sliders (the Sounds
//     page's), dropdowns (the Display page's FPS limit: button, list, list scrollbar, catch-all).
// Plain C++ (no Windows): also built on its own to check the output.
// ------------------------------------------------------------------------------------------------
#include <string>
#include <vector>
#include <cstdio>
#include <cstdlib>
#include <cstring>

struct MgNode {
    std::string tag, val;
    bool leaf = false;        // <TAG>val</TAG> (or <TAG/>: leaf with selfClose)
    bool selfClose = false;
    std::vector<MgNode> kids;
};

static unsigned MgCrc(const char* s) {
    unsigned crc = 0xFFFFFFFFu;
    for (; *s; s++) {
        crc ^= (unsigned char)*s;
        for (int b = 0; b < 8; b++) crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1)));
    }
    return ~crc;
}

static bool MgParse(const std::string& text, MgNode& root) {
    root = MgNode();
    root.tag = "ROOT";
    std::vector<MgNode*> st{&root};
    size_t p = 0;
    while (p < text.size()) {
        size_t e = text.find('\n', p);
        if (e == std::string::npos) e = text.size();
        std::string l = text.substr(p, e - p);
        p = e + 1;
        while (!l.empty() && (l.back() == '\r' || l.back() == ' ' || l.back() == '\t')) l.pop_back();
        size_t b = 0;
        while (b < l.size() && (l[b] == ' ' || l[b] == '\t')) b++;
        l = l.substr(b);
        if (l.empty()) continue;
        if (l[0] != '<') return false;
        const size_t gt = l.find('>');
        if (gt == std::string::npos) return false;
        if (l[1] == '/') {                                   // </TAG>
            if (st.size() < 2 || st.back()->tag != l.substr(2, gt - 2)) return false;
            st.pop_back();
            continue;
        }
        if (l[gt - 1] == '/') {                              // <TAG/>
            MgNode n;
            n.tag = l.substr(1, gt - 2);
            n.leaf = n.selfClose = true;
            st.back()->kids.push_back(n);
            continue;
        }
        MgNode n;
        n.tag = l.substr(1, gt - 1);
        if (gt + 1 < l.size()) {                             // <TAG>val</TAG>
            const std::string close = "</" + n.tag + ">";
            if (l.size() < close.size() || l.compare(l.size() - close.size(), close.size(), close)) return false;
            n.leaf = true;
            n.val = l.substr(gt + 1, l.size() - close.size() - gt - 1);
            st.back()->kids.push_back(n);
            continue;
        }
        st.back()->kids.push_back(n);                        // <TAG>
        st.push_back(&st.back()->kids.back());
    }
    return st.size() == 1;
}

static void MgWrite(const MgNode& n, std::string& out) {
    for (const MgNode& k : n.kids) {
        if (k.leaf) {
            if (k.selfClose && k.val.empty()) out += "<" + k.tag + "/>\r\n";
            else out += "<" + k.tag + ">" + k.val + "</" + k.tag + ">\r\n";
            continue;
        }
        out += "<" + k.tag + ">\r\n";
        MgWrite(k, out);
        out += "</" + k.tag + ">\r\n";
    }
}

static MgNode* MgGet(MgNode& n, const char* tag) {
    for (MgNode& k : n.kids)
        if (k.tag == tag) return &k;
    return 0;
}

static std::string MgVal(const MgNode& n, const char* tag) {
    for (const MgNode& k : n.kids)
        if (k.tag == tag) return k.val;
    return "";
}

// A leaf child set (added after the NAME, or at the end, when missing).
static void MgSet(MgNode& n, const char* tag, const std::string& v) {
    if (MgNode* k = MgGet(n, tag)) { k->leaf = true; k->selfClose = false; k->val = v; return; }
    MgNode k;
    k.tag = tag;
    k.leaf = true;
    k.val = v;
    n.kids.push_back(k);
}

static void MgRename(MgNode& n, const std::string& name) {
    MgSet(n, "NAME", name);
    char id[16];
    snprintf(id, sizeof id, "%u", MgCrc(name.c_str()));
    MgSet(n, "ID", id);
}

static std::vector<MgNode*> MgChildren(MgNode& n) {
    std::vector<MgNode*> v;
    if (MgNode* c = MgGet(n, "CHILDREN"))
        for (MgNode& k : c->kids)
            if (k.tag != "COUNT") v.push_back(&k);
    return v;
}

static void MgRecount(MgNode& n) {
    if (MgNode* c = MgGet(n, "CHILDREN")) {
        int k = 0;
        for (MgNode& x : c->kids) k += x.tag != "COUNT";
        MgSet(*c, "COUNT", std::to_string(k));
    }
}

static MgNode* MgChild(MgNode& page, const char* name) {
    for (MgNode* k : MgChildren(page))
        if (MgVal(*k, "NAME") == name) return k;
    return 0;
}

static void MgAdd(MgNode& page, const MgNode& n) {
    if (MgNode* c = MgGet(page, "CHILDREN")) c->kids.push_back(n);
}

static std::vector<MgNode*> MgKeyframes(MgNode& n) {
    std::vector<MgNode*> v;
    if (MgNode* kf = MgGet(n, "KEYFRAMES"))
        for (MgNode& k : kf->kids)
            if (k.tag == "KEYFRAME") v.push_back(&k);
    return v;
}

static void MgAddTo(MgNode& k, const char* tag, int d) {
    if (MgNode* x = MgGet(k, tag)) x->val = std::to_string(atoi(x->val.c_str()) + d);
}

static void MgMove(MgNode& n, int dx, int dy) {
    for (MgNode* k : MgKeyframes(n)) {
        if (MgNode* p = MgGet(*k, "POSITION")) {
            int x = 0, y = 0;
            sscanf(p->val.c_str(), "%d %d", &x, &y);
            p->val = std::to_string(x + dx) + " " + std::to_string(y + dy);
        }
        MgAddTo(*k, "LEFT", dx);
        MgAddTo(*k, "RIGHT", dx);
        MgAddTo(*k, "TOP", dy);
        MgAddTo(*k, "BOTTOM", dy);
    }
}

// Top left of the first keyframe (POSITION, else LEFT / TOP); false: no keyframe.
static bool MgOrigin(MgNode& n, int& x, int& y) {
    std::vector<MgNode*> ks = MgKeyframes(n);
    if (ks.empty()) return false;
    if (MgNode* p = MgGet(*ks[0], "POSITION")) return sscanf(p->val.c_str(), "%d %d", &x, &y) == 2;
    if (!MgGet(*ks[0], "TOP")) return false;
    x = atoi(MgVal(*ks[0], "LEFT").c_str());
    y = atoi(MgVal(*ks[0], "TOP").c_str());
    return true;
}

// The highest point over all keyframes.
static bool MgTop(MgNode& n, int& top) {
    bool any = false;
    for (MgNode* k : MgKeyframes(n)) {
        int y;
        if (MgNode* p = MgGet(*k, "POSITION")) { int x; if (sscanf(p->val.c_str(), "%d %d", &x, &y) != 2) continue; }
        else if (MgGet(*k, "TOP")) y = atoi(MgVal(*k, "TOP").c_str());
        else continue;
        if (!any || y < top) top = y;
        any = true;
    }
    return any;
}

static void MgPlace(MgNode& n, int x, int y) {
    int ox, oy;
    if (MgOrigin(n, ox, oy)) MgMove(n, x - ox, y - oy);
}

// Every keyframe's rectangle set (LEFT / RIGHT / TOP / BOTTOM).
static void MgRect(MgNode& n, int l, int t, int r, int b) {
    for (MgNode* k : MgKeyframes(n)) {
        MgSet(*k, "LEFT", std::to_string(l));
        MgSet(*k, "RIGHT", std::to_string(r));
        MgSet(*k, "TOP", std::to_string(t));
        MgSet(*k, "BOTTOM", std::to_string(b));
    }
}

static void MgNeighbors(MgNode& n, unsigned up, unsigned down, unsigned left, unsigned right) {
    MgNode* nb = MgGet(n, "NEIGHBORS");
    if (!nb) { MgNode x; x.tag = "NEIGHBORS"; n.kids.push_back(x); nb = &n.kids.back(); }
    nb->leaf = nb->selfClose = false;
    nb->kids.clear();
    const char* tags[4] = {"UP", "DOWN", "LEFT", "RIGHT"};
    const unsigned ids[4] = {up, down, left, right};
    for (int i = 0; i < 4; i++)
        if (ids[i]) MgSet(*nb, tags[i], std::to_string(ids[i]));
    if (nb->kids.empty()) { nb->leaf = nb->selfClose = true; }
}

static unsigned MgNeighbor(MgNode& n, const char* dir) {
    if (MgNode* nb = MgGet(n, "NEIGHBORS")) return (unsigned)strtoul(MgVal(*nb, dir).c_str(), 0, 10);
    return 0;
}

// A tab button's page (its Activate's PushPage).
static void MgTabTarget(MgNode& button, unsigned page) {
    MgNode* eh = MgGet(button, "EVENTHANDLERS");
    MgNode* aeh = eh ? MgGet(*eh, "ACTIONEVENTHANDLER") : 0;
    MgNode* act = aeh ? MgGet(*aeh, "Activate") : 0;
    MgNode* acts = act ? MgGet(*act, "ACTIONS") : 0;
    MgNode* push = acts ? MgGet(*acts, "PushPage") : 0;
    MgNode* link = push ? MgGet(*push, "PAGELINK") : 0;
    if (link) MgSet(*link, "AREA", std::to_string(page));
}

// Every keyframe's POSITION set.
static void MgPos(MgNode& n, int x, int y) {
    for (MgNode* k : MgKeyframes(n))
        if (MgNode* p = MgGet(*k, "POSITION")) p->val = std::to_string(x) + " " + std::to_string(y);
    if (MgNode* p = MgGet(n, "POSITION")) p->val = std::to_string(x) + " " + std::to_string(y);   // (no keyframes)
}

static void MgRemove(MgNode& page, const char* name) {
    if (MgNode* c = MgGet(page, "CHILDREN"))
        for (size_t i = 0; i < c->kids.size(); i++)
            if (c->kids[i].tag != "COUNT" && MgVal(c->kids[i], "NAME") == name) { c->kids.erase(c->kids.begin() + i); return; }
}

static unsigned MgLink(MgNode& n) {
    MgNode* l = MgGet(n, "LINK");
    return l ? (unsigned)strtoul(MgVal(*l, "AREA").c_str(), 0, 10) : 0;
}

static void MgSetLink(MgNode& n, unsigned area) {
    if (MgNode* l = MgGet(n, "LINK")) MgSet(*l, "AREA", std::to_string(area));
}

// ------------------------------------------------------------------------------------------------
// Layout (640 x 480 page units)
static const int RS_ROW2_Y      = 76;    // second tab row
static const int RS_ROW2_BOTTOM = 94;    // its line
static const int RS_CONTENT_Y   = 97;    // page content starts below it
static const int RS_CONTENT_END = 400;   // (content below is the bottom bar: left where it is)

// Tabs: three across the first row, two centred under them, all of one width.
static const int RS_TAB_W = 176;
static const int RS_TAB_STEP = RS_TAB_W + 3;                         // (a 1-unit line between)
static const int RS_TAB_X1[3] = {52, 52 + RS_TAB_STEP, 52 + 2 * RS_TAB_STEP};   // DISPLAY, CONTROLS, SOUNDS
static const int RS_TAB_X2[2] = {142, 142 + RS_TAB_STEP};            // ENHANCED, REMASTERED

// Our page's rows: one column, scrolled (settings_page.inc) inside the view.
static const int RS_VIEW_TOP    = 99;
static const int RS_VIEW_BOTTOM = 409;
static const int RS_SCROLL_X    = 572;   // scrollbar (the keyboard page's)
static const int RS_VALUE_X     = 534;   // checkbox values; checkboxes at RS_VALUE_X - 30
static const int RS_LIST_X      = 290;   // dropdown buttons (275 wide)

enum RsKind { RS_CHECK, RS_SLIDER, RS_LIST };
struct RsRowDef {
    const char* key;     // element names: L_<key>, L_<key>Value, B_<key> / S_<key> / B_<key> + Lst_<key> + Slider_<key>;
                         // without its "Rs": the label's key in Localization\Remastered.<lang>
    RsKind kind;
    const char* label;   // English label (the translations: settings_page.inc)
    int rangeMax;        // sliders: rangeMin..rangeMax; lists: items shown at once
    int rangeMin;
};

static const RsRowDef RS_ROWS[] = {
    {"RsTextLanguage",   RS_LIST,   "TEXT LANGUAGE", 6, 0},
    {"RsAudioLanguage",  RS_LIST,   "AUDIO LANGUAGE", 6, 0},
    {"RsDialogs",        RS_CHECK,  "SUBTITLES", 0, 0},
    {"RsDialogFont",     RS_SLIDER, "SUBTITLE SIZE", 80, 0},
    {"RsVideoDialogs",   RS_CHECK,  "VIDEO SUBTITLES", 0, 0},
    {"RsVideoFont",      RS_SLIDER, "VIDEO SUBTITLE SIZE", 80, 0},
    {"RsHideSpeaker",    RS_CHECK,  "HIDE SPEAKER NAME", 0, 0},
    {"RsPyramidSize",    RS_LIST,   "PYRAMID SIZE", 5, 0},
    {"RsFieldOfView",    RS_SLIDER, "FIELD OF VIEW", 120, 70},
    {"RsDofStrength",    RS_SLIDER, "DEPTH OF FIELD STRENGTH", 40, 1},
    {"RsDofFirstPerson", RS_CHECK,  "DOF IN FIRST PERSON", 0, 0},
    {"RsDofAiming",      RS_CHECK,  "DOF WHILE AIMING", 0, 0},
    {"RsDofCameras",     RS_CHECK,  "DOF IN CAMERA VIEWS", 0, 0},
    {"RsShoulderLight",  RS_CHECK,  "REACTIVE SHOULDER LIGHT", 0, 0},
    {"RsFishEye",        RS_CHECK,  "NO FISH-EYE VISION", 0, 0},
    {"RsCargoSway",      RS_CHECK,  "NO CARGO SHIP SWAY", 0, 0},
};
static const int RS_ROW_N = (int)(sizeof RS_ROWS / sizeof RS_ROWS[0]);

static int RsRowHeight(int row) { return RS_ROWS[row].kind == RS_SLIDER ? 40 : 28; }

// The row's top with the view scrolled to its start.
static int RsRowTop(int row) {
    int y = RS_VIEW_TOP;
    for (int i = 0; i < row; i++) y += RsRowHeight(i);
    return y;
}

// The last first row there is: from it on, every row fits the view.
static int RsMaxFirst() {
    int h = 0, f = RS_ROW_N;
    while (f > 0 && h + RsRowHeight(f - 1) <= RS_VIEW_BOTTOM - RS_VIEW_TOP) h += RsRowHeight(--f);
    return f;
}

static std::string RsName(const char* prefix, const char* key, const char* suffix = "") {
    return std::string(prefix) + key + suffix;
}

// A row's elements where they are with the view scrolled to its start: TEXT (rect: left, top,
// right, bottom) or placed (x, y); popups: the dropdown's list and its scrollbar.
enum RsElemRole { RS_E_LABEL, RS_E_VALUE, RS_E_CONTROL, RS_E_POPUP };
struct RsElem { std::string name; RsElemRole role; bool rect; int v[4]; };

static void RsRowElems(int row, std::vector<RsElem>& out) {
    const RsRowDef& r = RS_ROWS[row];
    const int t = RsRowTop(row);
    if (r.kind == RS_CHECK) {
        out.push_back({RsName("L_", r.key), RS_E_LABEL, true, {56, t + 4, RS_VALUE_X - 44, t + 24}});
        out.push_back({RsName("L_", r.key, "Value"), RS_E_VALUE, true, {RS_VALUE_X, t + 7, RS_VALUE_X + 26, t + 28}});
        out.push_back({RsName("B_", r.key), RS_E_CONTROL, false, {RS_VALUE_X - 30, t + 11, 0, 0}});
    } else if (r.kind == RS_SLIDER) {
        out.push_back({RsName("L_", r.key), RS_E_LABEL, true, {56, t + 3, 500, t + 23}});
        out.push_back({RsName("L_", r.key, "Value"), RS_E_VALUE, true, {530, t + 5, 566, t + 25}});
        out.push_back({RsName("S_", r.key), RS_E_CONTROL, false, {54, t + 24, 0, 0}});
    } else {
        out.push_back({RsName("L_", r.key), RS_E_LABEL, true, {56, t + 4, RS_LIST_X - 10, t + 24}});
        out.push_back({RsName("B_", r.key), RS_E_CONTROL, false, {RS_LIST_X, t + 5, 0, 0}});
        out.push_back({RsName("Lst_", r.key), RS_E_POPUP, false, {RS_LIST_X, t + 23, 0, 0}});
        out.push_back({RsName("Slider_", r.key), RS_E_POPUP, false, {RS_LIST_X + 260, t + 24, 0, 0}});
    }
}

// The settings pages carrying the tab rows.
static const char* const RS_TAB_PAGES[] = {"P_DisplaySettings", "P_DisplayAdvanced", "P_SoundSettings",
                                           "P_EnhancedSettings", "P_Controls_keyboard", "P_Controls_joystick"};

// A stroke (1 px line) like the page's own lines under the tabs.
static MgNode RsStroke(const MgNode& tmpl, const char* name, int l, int t, int r, int b) {
    MgNode n = tmpl;
    MgRename(n, name);
    MgRect(n, l, t, r, b);
    return n;
}

// Second tab row on a settings page: ENHANCED there (a button, or the pressed tab), REMASTERED
// after it (a button, or the pressed tab on our own page), lines; content below moved down.
static bool RsSecondRow(MgNode& page, MgNode* remasteredButton, const char* pressedLabel) {
    std::vector<MgNode*> kids = MgChildren(page);
    // content reaching into the second row moves down below it
    int minTop = 10000;
    for (MgNode* k : kids) {
        const std::string name = MgVal(*k, "NAME");
        int top;
        if (!MgTop(*k, top) || top <= RS_ROW2_Y - 1 || top >= RS_CONTENT_END) continue;
        if (name == "black" || name == "Green" || name.compare(0, 6, "stroke") == 0) continue;
        if (top < minTop) minTop = top;
    }
    const int dy = minTop < RS_CONTENT_Y ? RS_CONTENT_Y - minTop : 0;
    if (dy)
        for (MgNode* k : kids) {
            const std::string name = MgVal(*k, "NAME");
            int top;
            if (!MgTop(*k, top) || top <= RS_ROW2_Y - 1 || top >= RS_CONTENT_END) continue;
            if (name == "Green" || name == "stroke2" || name == "stroke3" || name == "stroke4" ||
                name == "stroke_tab3" || name == "A_back" || name == "PH_Video")
                continue;
            MgMove(*k, 0, dy);
        }
    MgNode* stroke = MgChild(page, "stroke2");               // line under the first row
    if (!stroke) return false;
    const MgNode line = *stroke;
    if (MgNode* enh = MgChild(page, "B_Enhanced")) MgPlace(*enh, RS_TAB_X2[0], RS_ROW2_Y);
    if (MgNode* pressed = MgChild(page, "A_PressBouton")) {
        int x, y;
        if (pressedLabel && MgOrigin(*pressed, x, y) && y < RS_ROW2_Y) {   // (the joystick page's is its Advanced)
            MgPlace(*pressed, pressedLabel[0] == 'E' ? RS_TAB_X2[0] : RS_TAB_X2[1], RS_ROW2_Y);
            MgSet(*pressed, "LABEL", pressedLabel);
        }
    }
    if (remasteredButton) MgAdd(page, *remasteredButton);
    const int l = RS_TAB_X2[0] - 2, m = RS_TAB_X2[1] - 2, r = RS_TAB_X2[1] + RS_TAB_W + 1;
    MgAdd(page, RsStroke(line, "stroke_row2", 52, RS_ROW2_BOTTOM, 587, RS_ROW2_BOTTOM + 1));
    MgAdd(page, RsStroke(line, "stroke_row2a", l, RS_ROW2_Y, l + 1, RS_ROW2_BOTTOM));
    MgAdd(page, RsStroke(line, "stroke_row2b", m, RS_ROW2_Y, m + 1, RS_ROW2_BOTTOM));
    MgAdd(page, RsStroke(line, "stroke_row2c", r, RS_ROW2_Y, r + 1, RS_ROW2_BOTTOM));
    MgRecount(page);
    return true;
}

// The tab buttons and the pressed tab made wide (wideTab / widePress, copies of B_TabItem /
// A_TabPress), the first row's three spread over the page, its lines between them moved.
static void RsWideTabs(MgNode& page, unsigned tab, unsigned press, unsigned wideTab, unsigned widePress) {
    for (MgNode* k : MgChildren(page)) {
        const std::string name = MgVal(*k, "NAME");
        int x, y;
        if (k->tag == "BUTTONINST" && MgLink(*k) == tab) {
            MgSetLink(*k, wideTab);
            if (name == "B_Display") MgPlace(*k, RS_TAB_X1[0], 57);
            else if (name == "B_Controls") MgPlace(*k, RS_TAB_X1[1], 57);
            else if (name == "B_Sounds") MgPlace(*k, RS_TAB_X1[2], 57);
            else if (name == "B_Enhanced") MgPlace(*k, RS_TAB_X2[0], RS_ROW2_Y);
            else if (name == "B_Remastered") MgPlace(*k, RS_TAB_X2[1], RS_ROW2_Y);
        } else if (k->tag == "AREAINST" && MgLink(*k) == press && MgOrigin(*k, x, y)) {
            MgSetLink(*k, widePress);
            const int i = x == 52 ? 0 : x == 186 ? 1 : x == 320 ? 2 : -1;
            if (y == 57 && i >= 0) MgPlace(*k, RS_TAB_X1[i], 57);
            else if (y == RS_ROW2_Y && i >= 0 && i < 2) MgPlace(*k, RS_TAB_X2[i], RS_ROW2_Y);
        } else if (k->tag == "IMAGE" && (name == "stroke3" || name == "stroke4") && MgOrigin(*k, x, y) && y == 57) {
            const int at = RS_TAB_X1[name == "stroke3" ? 1 : 2] - 2;
            MgRect(*k, at, 57, at + 1, 75);
        }
    }
    MgRemove(page, "stroke_tab3");                          // (Enhanced's fourth tab's line)
    MgRecount(page);
}

// A copy of a Button / Area made wider: what sits on its right half moves right with its edge.
static MgNode RsWiden(const MgNode& n, const char* name, int extra) {
    MgNode w = n;
    MgRename(w, name);
    if (MgNode* c = MgGet(w, "CHILDREN"))
        for (MgNode& k : c->kids)
            for (MgNode* f : MgKeyframes(k))
                for (const char* side : {"LEFT", "RIGHT"})
                    if (MgNode* v = MgGet(*f, side)) {
                        const int x = atoi(v->val.c_str());
                        if (x > 64) v->val = std::to_string(x + extra);
                    }
    return w;
}

// A copy of an Area with its images' bottoms at height (the scrollbar's track).
static MgNode RsTall(const MgNode& n, const char* name, int height) {
    MgNode w = n;
    MgRename(w, name);
    if (MgNode* c = MgGet(w, "CHILDREN"))
        for (MgNode& k : c->kids)
            for (MgNode* f : MgKeyframes(k))
                if (MgNode* v = MgGet(*f, "BOTTOM")) v->val = std::to_string(height);
    return w;
}

static MgNode* RsFindPage(MgNode& pkg, const char* name) {
    for (MgNode* k : MgChildren(pkg))
        if (k->tag == "Page" && MgVal(*k, "NAME") == name) return k;
    return 0;
}

static MgNode* RsFindTop(MgNode& pkg, const char* tag, const char* name) {
    for (MgNode* k : MgChildren(pkg))
        if (k->tag == tag && MgVal(*k, "NAME") == name) return k;
    return 0;
}

// The row's elements made from the templates.
struct RsTemplates {
    MgNode checkLabel, checkValue, check;               // Enhanced page: L_SkipIntro, L_SkipIntroValue, B_SkipIntro
    MgNode sliderLabel, slider, sliderValue;            // Sounds page: L_Music, S_Music, L_MusicValue
    MgNode listLabel, listButton, list, listSlider;     // Display page: L_FPSLimit, B_FPSLimit, Lst_FPSLimit, Slider_FPSLimit
    MgNode catchAll;                                    // Display page: B_EmptyCatchAllButton
};

static void RsAddRow(MgNode& page, const RsTemplates& t, int row, std::vector<MgNode>& popups) {
    const RsRowDef& r = RS_ROWS[row];
    std::vector<RsElem> els;
    RsRowElems(row, els);
    for (const RsElem& e : els) {
        const MgNode* tmpl = 0;
        if (r.kind == RS_CHECK) tmpl = e.role == RS_E_LABEL ? &t.checkLabel : e.role == RS_E_VALUE ? &t.checkValue : &t.check;
        else if (r.kind == RS_SLIDER) tmpl = e.role == RS_E_LABEL ? &t.sliderLabel : e.role == RS_E_VALUE ? &t.sliderValue : &t.slider;
        else tmpl = e.role == RS_E_LABEL ? &t.listLabel : e.role == RS_E_CONTROL ? &t.listButton
                    : e.name[1] == 's' ? &t.list : &t.listSlider;
        MgNode n = *tmpl;
        MgRename(n, e.name);
        if (e.rect) MgRect(n, e.v[0], e.v[1], e.v[2], e.v[3]);
        else MgPos(n, e.v[0], e.v[1]);
        if (e.role == RS_E_LABEL) MgSet(n, "STRING", r.label);
        if (r.kind == RS_SLIDER && e.role == RS_E_CONTROL) {
            MgSet(n, "RANGEMIN", std::to_string(r.rangeMin));
            MgSet(n, "RANGEMAX", std::to_string(r.rangeMax));
        }
        if (e.role == RS_E_POPUP && e.name[1] == 's') {           // the list: its rows, its scrollbar
            MgSet(n, "BUTTONCOUNT", std::to_string(r.rangeMax));
            MgSet(n, "SLIDERLINK", std::to_string(MgCrc(RsName("Slider_", r.key).c_str())));
        }
        if (e.role == RS_E_POPUP) popups.push_back(n);            // (drawn over the rows: added last)
        else MgAdd(page, n);
    }
}

// Keyboard / pad order: the rows top to bottom; above the first the tabs, below the last SAVE.
static void RsLinkRows(MgNode& page, unsigned tabUp) {
    std::vector<std::pair<unsigned, MgNode*>> items;
    for (const RsRowDef& r : RS_ROWS) {
        const std::string name = RsName(r.kind == RS_SLIDER ? "S_" : "B_", r.key);
        if (MgNode* n = MgChild(page, name.c_str())) items.push_back({MgCrc(name.c_str()), n});
    }
    MgNode* save = MgChild(page, "B_Save");
    const unsigned saveId = save ? (unsigned)strtoul(MgVal(*save, "ID").c_str(), 0, 10) : 0;
    for (size_t i = 0; i < items.size(); i++)
        MgNeighbors(*items[i].second, i ? items[i - 1].first : tabUp, i + 1 < items.size() ? items[i + 1].first : saveId, 0, 0);
    if (save && !items.empty()) {
        if (MgNode* nb = MgGet(*save, "NEIGHBORS")) MgSet(*nb, "UP", std::to_string(items.back().first));
        if (MgNode* reset = MgChild(page, "B_Reset"))
            if (MgNode* nb = MgGet(*reset, "NEIGHBORS")) MgSet(*nb, "UP", std::to_string(items.back().first));
    }
}

// in: Enhanced's options_PC.mgm; out: with the second tab row and P_RemasteredSettings. false:
// not the expected menu (out untouched).
static bool RsBuildOptionsMenu(const std::string& in, std::string& out, std::string& why) {
    MgNode root;
    if (!MgParse(in, root)) { why = "not readable"; return false; }
    MgNode* pkg = MgGet(root, "PACKAGE");
    if (!pkg) { why = "no PACKAGE"; return false; }
    MgNode* enhanced = RsFindPage(*pkg, "P_EnhancedSettings");
    MgNode* display = RsFindPage(*pkg, "P_DisplaySettings");
    MgNode* sounds = RsFindPage(*pkg, "P_SoundSettings");
    if (!enhanced || !display || !sounds) { why = "settings pages missing"; return false; }
    if (RsFindPage(*pkg, "P_RemasteredSettings")) { why = "already there"; return false; }
    RsTemplates t;
    const char* need[] = {"L_SkipIntro", "L_SkipIntroValue", "B_SkipIntro"};
    MgNode* keyboard = RsFindPage(*pkg, "P_Controls_keyboard");
    MgNode* src[17] = {MgChild(*enhanced, need[0]), MgChild(*enhanced, need[1]), MgChild(*enhanced, need[2]),
                       MgChild(*sounds, "L_Music"), MgChild(*sounds, "S_Music"), MgChild(*sounds, "L_MusicValue"),
                       MgChild(*display, "L_FPSLimit"), MgChild(*display, "B_FPSLimit"),
                       MgChild(*display, "Lst_FPSLimit"), MgChild(*display, "Slider_FPSLimit"),
                       MgChild(*display, "B_EmptyCatchAllButton"), MgChild(*sounds, "B_Enhanced"),
                       MgChild(*enhanced, "A_PressBouton"), keyboard ? MgChild(*keyboard, "Slider_control") : 0,
                       RsFindTop(*pkg, "Area", "A_scrollbar_keyboard"), RsFindTop(*pkg, "Button", "B_TabItem"),
                       RsFindTop(*pkg, "Area", "A_TabPress")};
    for (int i = 0; i < 17; i++)
        if (!src[i]) { why = "template " + std::to_string(i) + " missing"; return false; }
    t.checkLabel = *src[0]; t.checkValue = *src[1]; t.check = *src[2];
    t.sliderLabel = *src[3]; t.slider = *src[4]; t.sliderValue = *src[5];
    t.listLabel = *src[6]; t.listButton = *src[7]; t.list = *src[8]; t.listSlider = *src[9];
    t.catchAll = *src[10];
    MgNode enhancedTab = *src[11];                         // a page's ENHANCED tab button (before it moves)
    MgNode ours = *enhanced;                               // our page, before Enhanced's changes
    const unsigned oursId = MgCrc("P_RemasteredSettings");

    // REMASTERED tab button: the ENHANCED one, to our page
    MgNode remTab = enhancedTab;
    MgRename(remTab, "B_Remastered");
    MgSet(remTab, "LABEL", "REMASTERED");
    MgTabTarget(remTab, oursId);
    MgPlace(remTab, RS_TAB_X2[1], RS_ROW2_Y);
    const unsigned enhId = MgCrc("B_Enhanced"), remId = MgCrc("B_Remastered");
    int pages = 0;
    for (const char* name : RS_TAB_PAGES) {
        MgNode* page = RsFindPage(*pkg, name);
        if (!page) continue;
        MgNode tab = remTab;
        if (MgNode* enh = MgChild(*page, "B_Enhanced")) {     // REMASTERED goes where ENHANCED leads
            MgNeighbors(tab, MgNeighbor(*enh, "UP"), MgNeighbor(*enh, "DOWN"), enhId, 0);
            MgNeighbors(*enh, MgNeighbor(*enh, "UP"), MgNeighbor(*enh, "DOWN"), MgNeighbor(*enh, "LEFT"), remId);
        } else {
            MgNeighbors(tab, MgCrc("B_Display"), 0, 0, 0);
        }
        if (!RsSecondRow(*page, &tab, page == enhanced ? "ENHANCED" : 0)) { why = std::string("no tab line on ") + name; return false; }
        pages++;
    }

    // our page: Enhanced's frame without its rows
    MgRename(ours, "P_RemasteredSettings");
    if (MgNode* c = MgGet(ours, "CHILDREN")) {
        std::vector<MgNode> keep;
        for (MgNode& k : c->kids) {
            const std::string name = MgVal(k, "NAME");
            if (k.tag != "COUNT" && (k.tag == "CHECKBOXINST" || (k.tag == "TEXT" && name != "L_Title"))) continue;
            keep.push_back(k);
        }
        c->kids = keep;
    }
    MgNode enhOnOurs = enhancedTab;                       // ENHANCED as a button on our page
    MgNeighbors(enhOnOurs, MgCrc("B_Display"), 0, 0, 0);
    MgAdd(ours, enhOnOurs);
    if (!RsSecondRow(ours, 0, "REMASTERED")) { why = "no tab line on our page"; return false; }
    // its darker panel and lines around the rows: the whole content area
    if (MgNode* black = MgChild(ours, "black")) {
        std::vector<MgNode*> ks = MgKeyframes(*black);
        if (!ks.empty()) {
            MgSet(*ks.back(), "TOP", std::to_string(RS_CONTENT_Y));
            MgSet(*ks.back(), "BOTTOM", std::to_string(RS_CONTENT_END + 12));
        }
    }
    if (MgNode* s = MgChild(ours, "stroke10")) {
        std::vector<MgNode*> ks = MgKeyframes(*s);
        if (!ks.empty()) { MgSet(*ks.back(), "TOP", std::to_string(RS_CONTENT_Y - 1)); MgSet(*ks.back(), "BOTTOM", std::to_string(RS_CONTENT_Y)); }
    }
    if (MgNode* s = MgChild(ours, "stroke1")) {
        std::vector<MgNode*> ks = MgKeyframes(*s);
        if (!ks.empty()) { MgSet(*ks.back(), "TOP", std::to_string(RS_CONTENT_END + 12)); MgSet(*ks.back(), "BOTTOM", std::to_string(RS_CONTENT_END + 13)); }
    }
    std::vector<MgNode> popups;
    for (int row = 0; row < RS_ROW_N; row++) RsAddRow(ours, t, row, popups);
    // the view's scrollbar: the keyboard page's, its track as tall as the view
    const int trackH = RS_VIEW_BOTTOM - RS_VIEW_TOP - 24;               // (12-unit arrows above and below)
    MgNode track = RsTall(*src[14], "A_scrollbar_remastered", trackH);
    MgNode bar = *src[13];
    MgRename(bar, "S_RsScroll");
    MgPos(bar, RS_SCROLL_X, RS_VIEW_TOP);
    MgSet(bar, "RANGEMIN", "0");
    MgSet(bar, "RANGEMAX", std::to_string(RsMaxFirst()));
    MgSet(bar, "ORIENTATION", "Vertical");
    MgSet(bar, "ORDER", "Descending");                                  // (0 at the top)
    if (MgNode* tl = MgGet(bar, "TRACKLINK")) MgSet(*tl, "AREA", MgVal(track, "ID"));
    MgAdd(ours, bar);
    MgNode catchAll = t.catchAll;
    MgAdd(ours, catchAll);
    for (const MgNode& p : popups) MgAdd(ours, p);
    RsLinkRows(ours, MgCrc("B_Enhanced"));
    // the tabs lead into the rows
    const unsigned first = MgCrc((std::string(RS_ROWS[0].kind == RS_SLIDER ? "S_" : "B_") + RS_ROWS[0].key).c_str());
    for (const char* tab : {"B_Display", "B_Controls", "B_Sounds", "B_Enhanced"})
        if (MgNode* n = MgChild(ours, tab))
            if (MgNode* nb = MgGet(*n, "NEIGHBORS")) MgSet(*nb, "DOWN", std::to_string(first));
    MgRecount(ours);

    // wide tabs everywhere
    MgNode wideTab = RsWiden(*src[15], "B_TabItemWide", RS_TAB_W - 131);
    MgNode widePress = RsWiden(*src[16], "A_TabPressWide", RS_TAB_W - 131);
    const unsigned tabId = MgCrc("B_TabItem"), pressId = MgCrc("A_TabPress");
    const unsigned wideTabId = MgCrc("B_TabItemWide"), widePressId = MgCrc("A_TabPressWide");
    for (const char* name : RS_TAB_PAGES)
        if (MgNode* page = RsFindPage(*pkg, name)) RsWideTabs(*page, tabId, pressId, wideTabId, widePressId);
    RsWideTabs(ours, tabId, pressId, wideTabId, widePressId);

    // after Enhanced's page
    MgNode* children = MgGet(*pkg, "CHILDREN");
    size_t at = 0;
    for (size_t i = 0; i < children->kids.size(); i++)
        if (&children->kids[i] == enhanced) at = i + 1;
    children->kids.insert(children->kids.begin() + at, ours);
    for (const MgNode* add : {&wideTab, &widePress, &track}) {      // the new templates after the ones they copy
        const std::string of = add == &wideTab ? "B_TabItem" : add == &widePress ? "A_TabPress" : "A_scrollbar_keyboard";
        for (size_t i = 0; i < children->kids.size(); i++)
            if (children->kids[i].tag != "Page" && MgVal(children->kids[i], "NAME") == of) {
                children->kids.insert(children->kids.begin() + i + 1, *add);
                break;
            }
    }
    MgRecount(*pkg);
    out.clear();
    MgWrite(root, out);
    why = std::to_string(pages) + " tab pages";
    return true;
}
